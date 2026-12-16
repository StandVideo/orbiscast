#define _POSIX_C_SOURCE 200809L

#include "rtmp_bridge.h"
#include "rtmp_client.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RTMP_RING_SLOTS 16

typedef struct {
  uint8_t *data;
  size_t len;
  size_t cap;
  uint32_t ts_ms;
  int is_key;
} rtmp_slot_t;

static struct {
  pthread_mutex_t lock;
  pthread_cond_t cond;
  pthread_t thread;
  int active;
  int stopping;
  int connected;
  int width;
  int height;
  int fps;
  char url[512];
  rtmp_slot_t ring[RTMP_RING_SLOTS];
  size_t head;
  size_t tail;
  size_t count;
  uint64_t frames_sent;
  uint64_t frames_dropped;
  uint64_t bytes_sent;
  int last_error;
  int wait_keyframe;
  int has_base_pts;
  uint32_t base_pts90k;
  uint8_t sps[PS4_MAX_SPS_LEN];
  size_t sps_len;
  uint8_t pps[PS4_MAX_PPS_LEN];
  size_t pps_len;
} bridge = {
    .lock = PTHREAD_MUTEX_INITIALIZER,
    .cond = PTHREAD_COND_INITIALIZER,
};

static size_t strip_start_code(const uint8_t *src, size_t len, uint8_t *dst, size_t cap) {
  if (!src || len == 0) {
    return 0;
  }
  size_t off = 0;
  if (len >= 4 && src[0] == 0 && src[1] == 0 && src[2] == 0 && src[3] == 1) {
    off = 4;
  } else if (len >= 3 && src[0] == 0 && src[1] == 0 && src[2] == 1) {
    off = 3;
  }
  size_t n = len - off;
  if (n == 0 || n > cap) {
    return 0;
  }
  memcpy(dst, src + off, n);
  return n;
}

void ps4_rtmp_bridge_set_sps_pps(const uint8_t *sps, size_t sps_len, const uint8_t *pps, size_t pps_len) {
  pthread_mutex_lock(&bridge.lock);
  bridge.sps_len = strip_start_code(sps, sps_len, bridge.sps, sizeof(bridge.sps));
  bridge.pps_len = strip_start_code(pps, pps_len, bridge.pps, sizeof(bridge.pps));
  pthread_mutex_unlock(&bridge.lock);
}

static void *rtmp_worker_main(void *arg) {
  (void)arg;
  char url[512];
  int width, height, fps;
  pthread_mutex_lock(&bridge.lock);
  memcpy(url, bridge.url, sizeof(url));
  width = bridge.width;
  height = bridge.height;
  fps = bridge.fps;
  pthread_mutex_unlock(&bridge.lock);

  ps4_rtmp_t client;
  if (ps4_rtmp_connect(&client, url, width, height, fps, 0, 0) != 0) {
    pthread_mutex_lock(&bridge.lock);
    bridge.last_error = -1;
    bridge.active = 0;
    pthread_mutex_unlock(&bridge.lock);
    return NULL;
  }

  pthread_mutex_lock(&bridge.lock);
  if (bridge.sps_len >= 4 && bridge.pps_len > 0) {
    memcpy(client.h264.sps, bridge.sps, bridge.sps_len);
    client.h264.sps_len = bridge.sps_len;
    memcpy(client.h264.pps, bridge.pps, bridge.pps_len);
    client.h264.pps_len = bridge.pps_len;
    client.h264.config_dirty = 1;
  }
  bridge.connected = 1;
  bridge.last_error = 0;
  pthread_mutex_unlock(&bridge.lock);

  uint8_t *local_buf = NULL;
  size_t local_cap = 0;

  for (;;) {
    pthread_mutex_lock(&bridge.lock);
    while (bridge.count == 0 && !bridge.stopping) {
      pthread_cond_wait(&bridge.cond, &bridge.lock);
    }
    if (bridge.stopping) {
      pthread_mutex_unlock(&bridge.lock);
      break;
    }
    rtmp_slot_t *slot = &bridge.ring[bridge.tail];
    size_t len = slot->len;
    uint32_t ts_ms = slot->ts_ms;
    if (len > local_cap) {
      uint8_t *nb = (uint8_t *)realloc(local_buf, len);
      if (!nb) {
        bridge.tail = (bridge.tail + 1) % RTMP_RING_SLOTS;
        bridge.count--;
        bridge.frames_dropped++;
        pthread_mutex_unlock(&bridge.lock);
        continue;
      }
      local_buf = nb;
      local_cap = len;
    }
    memcpy(local_buf, slot->data, len);
    bridge.tail = (bridge.tail + 1) % RTMP_RING_SLOTS;
    bridge.count--;
    pthread_mutex_unlock(&bridge.lock);

    if (ps4_rtmp_send_h264_annexb(&client, local_buf, len, ts_ms) != 0) {
      pthread_mutex_lock(&bridge.lock);
      bridge.last_error = -2;
      pthread_mutex_unlock(&bridge.lock);
      break;
    }

    pthread_mutex_lock(&bridge.lock);
    bridge.frames_sent++;
    bridge.bytes_sent += len;
    pthread_mutex_unlock(&bridge.lock);
  }

  free(local_buf);
  ps4_rtmp_close(&client);

  pthread_mutex_lock(&bridge.lock);
  bridge.connected = 0;
  bridge.active = 0;
  pthread_mutex_unlock(&bridge.lock);
  return NULL;
}

int ps4_rtmp_bridge_start(const char *url, int width, int height, int fps) {
  ps4_rtmp_url_t parsed;
  if (!url || ps4_rtmp_parse_url(url, &parsed) != 0) {
    return -1;
  }
  ps4_rtmp_bridge_stop();

  pthread_mutex_lock(&bridge.lock);
  snprintf(bridge.url, sizeof(bridge.url), "%s", url);
  bridge.width = width > 0 ? width : 1280;
  bridge.height = height > 0 ? height : 720;
  bridge.fps = fps > 0 ? fps : 60;
  bridge.head = 0;
  bridge.tail = 0;
  bridge.count = 0;
  bridge.frames_sent = 0;
  bridge.frames_dropped = 0;
  bridge.bytes_sent = 0;
  bridge.last_error = 0;
  bridge.stopping = 0;
  bridge.connected = 0;
  bridge.wait_keyframe = 1;
  bridge.has_base_pts = 0;
  bridge.active = 1;
  int rc = pthread_create(&bridge.thread, NULL, rtmp_worker_main, NULL);
  if (rc != 0) {
    bridge.active = 0;
    pthread_mutex_unlock(&bridge.lock);
    return -1;
  }
  pthread_mutex_unlock(&bridge.lock);
  return 0;
}

void ps4_rtmp_bridge_stop(void) {
  pthread_mutex_lock(&bridge.lock);
  if (!bridge.active) {
    pthread_mutex_unlock(&bridge.lock);
    return;
  }
  bridge.stopping = 1;
  pthread_cond_broadcast(&bridge.cond);
  pthread_t th = bridge.thread;
  pthread_mutex_unlock(&bridge.lock);
  pthread_join(th, NULL);
}

void ps4_rtmp_bridge_feed_video(const uint8_t *annexb, size_t len, uint32_t pts90k, int is_key) {
  if (!annexb || len == 0) {
    return;
  }
  pthread_mutex_lock(&bridge.lock);
  if (!bridge.active || bridge.stopping) {
    pthread_mutex_unlock(&bridge.lock);
    return;
  }
  if (bridge.wait_keyframe) {
    if (!is_key) {
      bridge.frames_dropped++;
      pthread_mutex_unlock(&bridge.lock);
      return;
    }
    bridge.wait_keyframe = 0;
  }
  if (bridge.count >= RTMP_RING_SLOTS) {
    bridge.frames_dropped++;
    bridge.wait_keyframe = 1;
    pthread_mutex_unlock(&bridge.lock);
    return;
  }
  if (!bridge.has_base_pts) {
    bridge.base_pts90k = pts90k;
    bridge.has_base_pts = 1;
  }
  uint32_t ts_ms = (uint32_t)((pts90k - bridge.base_pts90k) / 90u);
  rtmp_slot_t *slot = &bridge.ring[bridge.head];
  if (len > slot->cap) {
    uint8_t *nb = (uint8_t *)realloc(slot->data, len);
    if (!nb) {
      bridge.frames_dropped++;
      pthread_mutex_unlock(&bridge.lock);
      return;
    }
    slot->data = nb;
    slot->cap = len;
  }
  memcpy(slot->data, annexb, len);
  slot->len = len;
  slot->ts_ms = ts_ms;
  slot->is_key = is_key;
  bridge.head = (bridge.head + 1) % RTMP_RING_SLOTS;
  bridge.count++;
  pthread_cond_signal(&bridge.cond);
  pthread_mutex_unlock(&bridge.lock);
}

size_t ps4_rtmp_bridge_status_json(char *out, size_t cap) {
  pthread_mutex_lock(&bridge.lock);
  int n = snprintf(out,
                   cap,
                   "{\"active\":%s,\"connected\":%s,\"frames_sent\":%llu,"
                   "\"frames_dropped\":%llu,\"bytes_sent\":%llu,\"last_error\":%d}",
                   bridge.active ? "true" : "false",
                   bridge.connected ? "true" : "false",
                   (unsigned long long)bridge.frames_sent,
                   (unsigned long long)bridge.frames_dropped,
                   (unsigned long long)bridge.bytes_sent,
                   bridge.last_error);
  pthread_mutex_unlock(&bridge.lock);
  if (n < 0) {
    return 0;
  }
  return (size_t)n >= cap ? cap - 1 : (size_t)n;
}
