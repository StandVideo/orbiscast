#define _POSIX_C_SOURCE 200809L

#include "aac_udp.h"
#include "../rtmp/rtmp_bridge.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifdef ORBISCAST_HAS_VO_AACENC
#include <voAAC.h>
#include <cmnMemory.h>
#endif

#define AAC_FRAME_SAMPLES 1024
#define AAC_FRAME_BYTES (AAC_FRAME_SAMPLES * ORBISCAST_AUDIO_CHANNELS * 2)

static struct {
  int fd;
  int running;
  pthread_t thread;
} audio_srv = {.fd = -1};

static uint64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000u);
}

static void *audio_udp_loop(void *arg) {
  (void)arg;
#ifdef ORBISCAST_HAS_VO_AACENC
  VO_AUDIO_CODECAPI api;
  VO_HANDLE handle = NULL;
  VO_MEM_OPERATOR memop;
  VO_CODEC_INIT_USERDATA user_data;
  memset(&api, 0, sizeof(api));
  memset(&memop, 0, sizeof(memop));
  memset(&user_data, 0, sizeof(user_data));

  voGetAACEncAPI(&api);
  memop.Alloc = cmnMemAlloc;
  memop.Copy = cmnMemCopy;
  memop.Free = cmnMemFree;
  memop.Set = cmnMemSet;
  memop.Check = cmnMemCheck;
  user_data.memflag = VO_IMF_USERMEMOPERATOR;
  user_data.memData = &memop;

  if (api.Init(&handle, VO_AUDIO_CodingAAC, &user_data) != VO_ERR_NONE) {
    return NULL;
  }
  AACENC_PARAM params;
  memset(&params, 0, sizeof(params));
  params.sampleRate = ORBISCAST_AUDIO_RATE;
  params.bitRate = 128000;
  params.nChannels = ORBISCAST_AUDIO_CHANNELS;
  params.adtsUsed = 0;
  api.SetParam(handle, VO_PID_AAC_ENCPARAM, &params);
#endif

  uint8_t pkt[4096];
  uint8_t pcm_accum[AAC_FRAME_BYTES];
  size_t accum_len = 0;
  uint64_t base_ms = 0;

  while (audio_srv.running) {
    ssize_t n = recv(audio_srv.fd, pkt, sizeof(pkt), 0);
    if (n <= 0) {
      continue;
    }
    if (!ps4_rtmp_bridge_is_active()) {
      accum_len = 0;
      base_ms = 0;
      continue;
    }
    if (base_ms == 0) {
      base_ms = now_ms();
    }
    size_t off = 0;
    while (off < (size_t)n) {
      size_t take = AAC_FRAME_BYTES - accum_len;
      if (take > (size_t)n - off) {
        take = (size_t)n - off;
      }
      memcpy(pcm_accum + accum_len, pkt + off, take);
      accum_len += take;
      off += take;
      if (accum_len == AAC_FRAME_BYTES) {
        accum_len = 0;
#ifdef ORBISCAST_HAS_VO_AACENC
        uint8_t aac_out[2048];
        VO_CODECBUFFER in_buf = {.Buffer = pcm_accum, .Length = AAC_FRAME_BYTES, .Time = 0};
        VO_CODECBUFFER out_buf = {.Buffer = aac_out, .Length = sizeof(aac_out), .Time = 0};
        VO_AUDIO_OUTPUTINFO out_info;
        memset(&out_info, 0, sizeof(out_info));
        api.SetInputData(handle, &in_buf);
        if (api.GetOutputData(handle, &out_buf, &out_info) == VO_ERR_NONE && out_buf.Length > 0) {
          uint32_t ts = (uint32_t)(now_ms() - base_ms);
          ps4_rtmp_bridge_feed_aac(aac_out, (size_t)out_buf.Length, ts);
        }
#endif
      }
    }
  }

#ifdef ORBISCAST_HAS_VO_AACENC
  api.Uninit(handle);
#endif
  return NULL;
}

int orbiscast_audio_udp_start(uint16_t port) {
  if (audio_srv.running) {
    return 0;
  }
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) {
    return -1;
  }
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  struct timeval tv = {.tv_sec = 0, .tv_usec = 250000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    return -1;
  }
  audio_srv.fd = fd;
  audio_srv.running = 1;
  if (pthread_create(&audio_srv.thread, NULL, audio_udp_loop, NULL) != 0) {
    audio_srv.running = 0;
    close(fd);
    audio_srv.fd = -1;
    return -1;
  }
  return 0;
}

void orbiscast_audio_udp_stop(void) {
  if (!audio_srv.running) {
    return;
  }
  audio_srv.running = 0;
  pthread_join(audio_srv.thread, NULL);
  if (audio_srv.fd >= 0) {
    close(audio_srv.fd);
    audio_srv.fd = -1;
  }
}
