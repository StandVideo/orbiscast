#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>

#include <Common.h>
#include <orbis/libkernel.h>

#define ORBISCAST_STATE_PATH "/data/orbiscast/streaming"
#define ORBISCAST_UDP_PORT 7521
#define RING_SLOTS 64
#define MAX_PCM_BYTES 4096

#define ATTR_PUBLIC __attribute__((visibility("default")))
#define ATTR_HIDDEN __attribute__((visibility("hidden")))

ATTR_PUBLIC const char *g_pluginName = "orbiscast_audio_tap";
ATTR_PUBLIC const char *g_pluginDesc = "OrbisCast game audio tap to local RTMP daemon";
ATTR_PUBLIC const char *g_pluginAuth = "OrbisCast";
ATTR_PUBLIC uint32_t g_pluginVersion = 0x00000100;

typedef int32_t (*audio_open_fn)(int32_t user_id, int32_t type, int32_t index, uint32_t len, uint32_t freq, uint32_t param);
typedef int32_t (*audio_out_fn)(int32_t handle, const void *ptr);

static Detour d_open;
static Detour d_output;

typedef struct {
  int32_t handle;
  uint32_t grain;
  int is_float;
  int active;
} port_info_t;

static port_info_t g_ports[16];
static volatile int g_streaming = 0;
static volatile int g_running = 0;
static pthread_t g_worker;

typedef struct {
  uint8_t buf[MAX_PCM_BYTES];
  uint32_t len;
} pcm_slot_t;

static pcm_slot_t g_ring[RING_SLOTS];
static volatile uint32_t g_head = 0;
static volatile uint32_t g_tail = 0;

static void *udp_worker(void *arg) {
  (void)arg;
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in dst;
  memset(&dst, 0, sizeof(dst));
  dst.sin_family = AF_INET;
  dst.sin_port = htons(ORBISCAST_UDP_PORT);
  inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);

  int tick = 0;
  while (g_running) {
    if ((tick++ & 63) == 0) {
      g_streaming = (access(ORBISCAST_STATE_PATH, F_OK) == 0) ? 1 : 0;
    }
    int sent_any = 0;
    while (g_tail != g_head) {
      uint32_t idx = g_tail % RING_SLOTS;
      if (g_streaming && fd >= 0 && g_ring[idx].len > 0) {
        sendto(fd, g_ring[idx].buf, g_ring[idx].len, 0, (struct sockaddr *)&dst, sizeof(dst));
      }
      g_tail++;
      sent_any = 1;
    }
    if (!sent_any) {
      usleep(5000);
    }
  }
  if (fd >= 0) {
    close(fd);
  }
  return NULL;
}

static int32_t hook_audio_open(int32_t user_id, int32_t type, int32_t index, uint32_t len, uint32_t freq, uint32_t param) {
  int32_t h = Detour_Stub(&d_open, audio_open_fn, user_id, type, index, len, freq, param);
  if (h > 0 && (type == 0 || type == 1)) {
    for (int i = 0; i < 16; i++) {
      if (!g_ports[i].active || g_ports[i].handle == h) {
        g_ports[i].handle = h;
        g_ports[i].grain = len & 0xffff;
        g_ports[i].is_float = ((param & 0xff) >= 2) ? 1 : 0;
        g_ports[i].active = 1;
        break;
      }
    }
  }
  return h;
}

static int32_t hook_audio_output(int32_t handle, const void *ptr) {
  int32_t rc = Detour_Stub(&d_output, audio_out_fn, handle, ptr);
  if (rc < 0 || !ptr || !g_streaming) {
    return rc;
  }
  uint32_t grain = 256;
  int is_float = 0;
  int matched = 0;
  for (int i = 0; i < 16; i++) {
    if (g_ports[i].active && g_ports[i].handle == handle) {
      grain = g_ports[i].grain ? g_ports[i].grain : 256;
      is_float = g_ports[i].is_float;
      matched = 1;
      break;
    }
  }
  if (!matched || (g_head - g_tail) >= RING_SLOTS) {
    return rc;
  }
  uint32_t samples = grain * 2;
  uint32_t bytes = samples * 2;
  if (bytes > MAX_PCM_BYTES) {
    bytes = MAX_PCM_BYTES;
    samples = bytes / 2;
  }
  uint32_t idx = g_head % RING_SLOTS;
  if (is_float) {
    const float *src = (const float *)ptr;
    int16_t *dst = (int16_t *)g_ring[idx].buf;
    for (uint32_t i = 0; i < samples; i++) {
      float v = src[i];
      if (v > 1.0f) v = 1.0f;
      if (v < -1.0f) v = -1.0f;
      dst[i] = (int16_t)(v * 32767.0f);
    }
  } else {
    memcpy(g_ring[idx].buf, ptr, bytes);
  }
  g_ring[idx].len = bytes;
  g_head++;
  return rc;
}

int32_t ATTR_PUBLIC plugin_load(int32_t argc, const char *argv[]) {
  (void)argc;
  (void)argv;
  int32_t mod = sceKernelLoadStartModule("libSceAudioOut.sprx", 0, NULL, 0, NULL, NULL);
  if (mod < 0) {
    return 0;
  }
  void *fn_open = NULL;
  void *fn_out = NULL;
  sceKernelDlsym(mod, "sceAudioOutOpen", &fn_open);
  sceKernelDlsym(mod, "sceAudioOutOutput", &fn_out);
  if (fn_open && fn_out) {
    Detour_Construct(&d_open, DetourMode_x64);
    Detour_DetourFunction(&d_open, (uint64_t)fn_open, (void *)hook_audio_open);
    Detour_Construct(&d_output, DetourMode_x64);
    Detour_DetourFunction(&d_output, (uint64_t)fn_out, (void *)hook_audio_output);
    g_running = 1;
    pthread_create(&g_worker, NULL, udp_worker, NULL);
  }
  return 0;
}

int32_t ATTR_PUBLIC plugin_unload(int32_t argc, const char *argv[]) {
  (void)argc;
  (void)argv;
  if (g_running) {
    g_running = 0;
    pthread_join(g_worker, NULL);
    Detour_Destroy(&d_output);
    Detour_Destroy(&d_open);
  }
  return 0;
}

int32_t ATTR_HIDDEN module_start(int64_t argc, const void *args) {
  (void)argc;
  (void)args;
  return 0;
}

int32_t ATTR_HIDDEN module_stop(int64_t argc, const void *args) {
  (void)argc;
  (void)args;
  return 0;
}
