#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <Common.h>
#include <orbis/Sysmodule.h>
#include <orbis/_types/audio_out.h>
#include <orbis/_types/net.h>
#include <orbis/libkernel.h>

#define ORBISCAST_STATE_PATH "/data/orbiscast/streaming"
#define ORBISCAST_UDP_PORT 7521
#define RING_SLOTS 64
#define MAX_PCM_FRAMES 1024
#define MAX_PCM_BYTES (MAX_PCM_FRAMES * 4)

#define SCE_NET_SOL_SOCKET_ORBIS 0xffff
#define SCE_NET_SO_NBIO_ORBIS 0x1200

#define ATTR_PUBLIC __attribute__((visibility("default")))
#define ATTR_HIDDEN __attribute__((weak)) __attribute__((visibility("hidden")))

ATTR_PUBLIC const char *g_pluginName = "orbiscast_audio_tap";
ATTR_PUBLIC const char *g_pluginDesc = "OrbisCast game audio tap to local RTMP daemon";
ATTR_PUBLIC const char *g_pluginAuth = "OrbisCast";
ATTR_PUBLIC uint32_t g_pluginVersion = 0x00000300;

typedef int32_t (*audio_open_fn)(int32_t, int32_t, int32_t, uint32_t, uint32_t, uint32_t);
typedef int32_t (*audio_close_fn)(int32_t);
typedef int32_t (*audio_out_fn)(int32_t, const void *);
typedef int32_t (*audio_outs_fn)(OrbisAudioOutOutputParam *, uint32_t);

typedef int (*net_socket_fn)(const char *, int, int, int);
typedef int (*net_setsockopt_fn)(int, int, int, const void *, uint32_t);
typedef int (*net_sendto_fn)(int, const void *, size_t, int, const void *, uint32_t);
typedef int (*net_close_fn)(int);

struct sockaddr_in_orbis {
  uint8_t sin_len;
  uint8_t sin_family;
  uint16_t sin_port;
  OrbisNetInAddr sin_addr;
  char sin_zero[8];
};

static Detour d_open;
static Detour d_close;
static Detour d_output;
static Detour d_outputs;
static int g_hooked_open = 0;
static int g_hooked_close = 0;
static int g_hooked_output = 0;
static int g_hooked_outputs = 0;

typedef struct {
  int32_t handle;
  uint32_t grain;
  uint32_t fmt;
  int active;
} port_info_t;

static port_info_t g_ports[16];
static volatile int g_streaming = 0;
static volatile int g_running = 0;
static int g_worker_started = 0;
static OrbisPthread g_worker;

static net_socket_fn p_net_socket = NULL;
static net_setsockopt_fn p_net_setsockopt = NULL;
static net_sendto_fn p_net_sendto = NULL;
static net_close_fn p_net_close = NULL;

typedef struct {
  uint8_t buf[MAX_PCM_BYTES];
  uint32_t len;
} pcm_slot_t;

static pcm_slot_t g_ring[RING_SLOTS];
static volatile uint32_t g_head = 0;
static volatile uint32_t g_tail = 0;

static int title_is_retail_game(void) {
  static union {
    struct proc_info pi;
    uint8_t pad[4096];
  } u;
  memset(&u, 0, sizeof(u));
  if (sys_sdk_proc_info(&u.pi) != 0) {
    return 0;
  }
  const char *t = u.pi.titleid;
  static const char *const k_prefixes[] = {
      "CUSA", "PCAS", "PCJS", "PLJS", "PLJM", "PLAS", "PCKS", "PLKS",
  };
  for (size_t i = 0; i < sizeof(k_prefixes) / sizeof(k_prefixes[0]); i++) {
    if (strncmp(t, k_prefixes[i], 4) == 0) {
      return 1;
    }
  }
  return 0;
}

static int resolve_net_api(void) {
  if (p_net_sendto) {
    return 1;
  }
  (void)sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
  int32_t mod = sceKernelLoadStartModule("libSceNet.sprx", 0, NULL, 0, NULL, NULL);
  if (mod < 0) {
    mod = sceKernelLoadStartModule("/system/common/lib/libSceNet.sprx", 0, NULL, 0, NULL, NULL);
  }
  if (mod < 0) {
    return 0;
  }
  if (sceKernelDlsym(mod, "sceNetSocket", (void **)&p_net_socket) != 0 ||
      sceKernelDlsym(mod, "sceNetSetsockopt", (void **)&p_net_setsockopt) != 0 ||
      sceKernelDlsym(mod, "sceNetSendto", (void **)&p_net_sendto) != 0 ||
      sceKernelDlsym(mod, "sceNetSocketClose", (void **)&p_net_close) != 0 ||
      !p_net_socket || !p_net_setsockopt || !p_net_sendto || !p_net_close) {
    p_net_sendto = NULL;
    return 0;
  }
  return 1;
}

static int check_daemon_streaming(void) {
  int fd = sceKernelOpen(ORBISCAST_STATE_PATH, 0, 0);
  if (fd >= 0) {
    sceKernelClose(fd);
    return 1;
  }
  return 0;
}

static void *udp_worker(void *arg) {
  (void)arg;
  int sock = -1;
  struct sockaddr_in_orbis dst;
  memset(&dst, 0, sizeof(dst));
  dst.sin_len = (uint8_t)sizeof(dst);
  dst.sin_family = ORBIS_NET_AF_INET;
  dst.sin_port = __builtin_bswap16((uint16_t)ORBISCAST_UDP_PORT);
  dst.sin_addr.s_addr = __builtin_bswap32(0x7f000001u);

  uint32_t tick = 0;
  while (g_running) {
    if ((tick++ & 255u) == 0) {
      g_streaming = check_daemon_streaming();
      if (sock < 0 && resolve_net_api()) {
        int s = p_net_socket("oc_audio_tap", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_DGRAM, 0);
        if (s >= 0) {
          int nbio = 1;
          (void)p_net_setsockopt(s, SCE_NET_SOL_SOCKET_ORBIS, SCE_NET_SO_NBIO_ORBIS, &nbio, sizeof(nbio));
          sock = s;
        }
      }
    }
    int sent_any = 0;
    while (g_tail != g_head) {
      uint32_t idx = g_tail % RING_SLOTS;
      if (g_streaming && sock >= 0 && p_net_sendto && g_ring[idx].len > 0) {
        (void)p_net_sendto(sock, g_ring[idx].buf, g_ring[idx].len, 0, &dst, sizeof(dst));
      }
      g_tail++;
      sent_any = 1;
    }
    if (!sent_any) {
      sceKernelUsleep(5000);
    }
  }
  if (sock >= 0 && p_net_close) {
    p_net_close(sock);
  }
  return NULL;
}

static void ensure_worker_started(void) {
  int expected = 0;
  if (!__atomic_compare_exchange_n(&g_worker_started, &expected, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
    return;
  }
  g_running = 1;
  if (scePthreadCreate(&g_worker, NULL, udp_worker, NULL, "oc_audio_tap") != 0) {
    g_running = 0;
    __atomic_store_n(&g_worker_started, 0, __ATOMIC_RELEASE);
  }
}

static inline int16_t clamp_s16(int32_t v) {
  if (v > 32767) return 32767;
  if (v < -32768) return -32768;
  return (int16_t)v;
}

static inline int16_t clamp_f32_to_s16(float v) {
  if (v > 1.0f) v = 1.0f;
  if (v < -1.0f) v = -1.0f;
  return (int16_t)(v * 32767.0f);
}

static void tap_buffer(int32_t handle, const void *ptr) {
  if (!ptr || !g_streaming) {
    return;
  }
  uint32_t grain = 256;
  uint32_t fmt = 0;
  int matched = 0;
  for (int i = 0; i < 16; i++) {
    if (g_ports[i].active && g_ports[i].handle == handle) {
      grain = g_ports[i].grain ? g_ports[i].grain : 256;
      fmt = g_ports[i].fmt;
      matched = 1;
      break;
    }
  }
  if (!matched) {
    return;
  }
  uint32_t frames = grain;
  if (frames > MAX_PCM_FRAMES) {
    frames = MAX_PCM_FRAMES;
  }
  if ((g_head - g_tail) >= RING_SLOTS) {
    return;
  }
  uint32_t idx = g_head % RING_SLOTS;
  int16_t *dst = (int16_t *)g_ring[idx].buf;

  if (fmt == 0) {
    memcpy(dst, ptr, frames * 4u);
  } else if (fmt == 2) {
    const float *src = (const float *)ptr;
    for (uint32_t i = 0; i < frames * 2u; i++) {
      dst[i] = clamp_f32_to_s16(src[i]);
    }
  } else if (fmt == 1) {
    const int16_t *src = (const int16_t *)ptr;
    for (uint32_t i = 0; i < frames; i++) {
      const int16_t *f = src + i * 8u;
      int32_t l = (int32_t)f[0] + ((int32_t)f[2] * 7) / 10 + (int32_t)f[4] / 2 + (int32_t)f[6] / 2;
      int32_t r = (int32_t)f[1] + ((int32_t)f[2] * 7) / 10 + (int32_t)f[5] / 2 + (int32_t)f[7] / 2;
      dst[i * 2u] = clamp_s16(l);
      dst[i * 2u + 1u] = clamp_s16(r);
    }
  } else if (fmt == 3) {
    const float *src = (const float *)ptr;
    for (uint32_t i = 0; i < frames; i++) {
      const float *f = src + i * 8u;
      float l = f[0] + 0.707f * f[2] + 0.5f * f[4] + 0.5f * f[6];
      float r = f[1] + 0.707f * f[2] + 0.5f * f[5] + 0.5f * f[7];
      dst[i * 2u] = clamp_f32_to_s16(l);
      dst[i * 2u + 1u] = clamp_f32_to_s16(r);
    }
  } else {
    return;
  }

  g_ring[idx].len = frames * 4u;
  g_head++;
}

static int32_t hook_audio_open(int32_t user_id, int32_t type, int32_t index, uint32_t len, uint32_t freq, uint32_t param) {
  int32_t h = Detour_Stub(&d_open, audio_open_fn, user_id, type, index, len, freq, param);
  if (h > 0 && (type == 0 || type == 1) && freq == 48000) {
    uint32_t fmt = param & 0xffu;
    if (fmt <= 3u) {
      for (int i = 0; i < 16; i++) {
        if (!g_ports[i].active || g_ports[i].handle == h) {
          g_ports[i].handle = h;
          g_ports[i].grain = len & 0xffffu;
          g_ports[i].fmt = fmt;
          g_ports[i].active = 1;
          break;
        }
      }
      ensure_worker_started();
    }
  }
  return h;
}

static int32_t hook_audio_close(int32_t handle) {
  int32_t rc = Detour_Stub(&d_close, audio_close_fn, handle);
  for (int i = 0; i < 16; i++) {
    if (g_ports[i].active && g_ports[i].handle == handle) {
      g_ports[i].active = 0;
      break;
    }
  }
  return rc;
}

static int32_t hook_audio_output(int32_t handle, const void *ptr) {
  int32_t rc = Detour_Stub(&d_output, audio_out_fn, handle, ptr);
  if (rc >= 0) {
    tap_buffer(handle, ptr);
  }
  return rc;
}

static int32_t hook_audio_outputs(OrbisAudioOutOutputParam *param, uint32_t num) {
  int32_t rc = Detour_Stub(&d_outputs, audio_outs_fn, param, num);
  if (rc >= 0 && param && num > 0) {
    for (uint32_t i = 0; i < num; i++) {
      tap_buffer(param[i].handle, param[i].pointer);
    }
  }
  return rc;
}

static int install_detour(Detour *d, void *target, void *hook) {
  if (!target) {
    return 0;
  }
  Detour_Construct(d, DetourMode_x32);
  if (Detour_DetourFunction(d, (uint64_t)target, hook)) {
    return 1;
  }
  Detour_Construct(d, DetourMode_x64);
  return Detour_DetourFunction(d, (uint64_t)target, hook) != NULL;
}

int32_t ATTR_PUBLIC plugin_load(int32_t argc, const char *argv[]) {
  (void)argc;
  (void)argv;
  static int s_loaded = 0;
  if (s_loaded) {
    return 0;
  }
  s_loaded = 1;
  if (!title_is_retail_game()) {
    return 0;
  }
  (void)sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_AUDIOOUT);
  int32_t mod = sceKernelLoadStartModule("libSceAudioOut.sprx", 0, NULL, 0, NULL, NULL);
  if (mod < 0) {
    mod = sceKernelLoadStartModule("/system/common/lib/libSceAudioOut.sprx", 0, NULL, 0, NULL, NULL);
  }
  if (mod < 0) {
    return 0;
  }
  void *fn_open = NULL;
  void *fn_close = NULL;
  void *fn_out = NULL;
  void *fn_outs = NULL;
  sceKernelDlsym(mod, "sceAudioOutOpen", &fn_open);
  sceKernelDlsym(mod, "sceAudioOutClose", &fn_close);
  sceKernelDlsym(mod, "sceAudioOutOutput", &fn_out);
  sceKernelDlsym(mod, "sceAudioOutOutputs", &fn_outs);

  g_hooked_open = install_detour(&d_open, fn_open, (void *)hook_audio_open);
  g_hooked_close = install_detour(&d_close, fn_close, (void *)hook_audio_close);
  g_hooked_output = install_detour(&d_output, fn_out, (void *)hook_audio_output);
  g_hooked_outputs = install_detour(&d_outputs, fn_outs, (void *)hook_audio_outputs);
  return 0;
}

int32_t ATTR_PUBLIC plugin_unload(int32_t argc, const char *argv[]) {
  (void)argc;
  (void)argv;
  if (g_running) {
    g_running = 0;
    if (__atomic_load_n(&g_worker_started, __ATOMIC_ACQUIRE) == 1) {
      scePthreadJoin(g_worker, NULL);
      __atomic_store_n(&g_worker_started, 0, __ATOMIC_RELEASE);
    }
  }
  if (g_hooked_outputs) Detour_Destroy(&d_outputs);
  if (g_hooked_output) Detour_Destroy(&d_output);
  if (g_hooked_close) Detour_Destroy(&d_close);
  if (g_hooked_open) Detour_Destroy(&d_open);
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
