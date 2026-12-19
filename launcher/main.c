#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <orbis/CommonDialog.h>
#include <orbis/MsgDialog.h>
#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include "xmb_gfx.h"

#define OC_VIDEO_WIDTH 1920
#define OC_VIDEO_HEIGHT 1080
#define OC_VIDEO_BYTES (OC_VIDEO_WIDTH * OC_VIDEO_HEIGHT * 4)
#define OC_VIDEO_ALIGN 0x200000
#define OC_HTTP_PORT_BASE 7520
#define OC_HTTP_PORT_SCAN 10
#define OC_ENTER_PATH "/data/GoldHEN/orbiscast_enter"

#ifndef ORBISCAST_VERSION
#define ORBISCAST_VERSION "dev"
#endif

typedef struct {
  int handle;
  int frame;
  void *memory;
  off_t memory_off;
  size_t memory_size;
} oc_video_t;

static oc_video_t g_video = {.handle = -1};

static uint64_t oc_now_ms(void) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)(tv.tv_usec / 1000);
}

static int video_init(void) {
  g_video.handle = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
  if (g_video.handle < 0) return -1;
  g_video.memory_size = (OC_VIDEO_BYTES * 2 + OC_VIDEO_ALIGN - 1) / OC_VIDEO_ALIGN * OC_VIDEO_ALIGN;
  if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), g_video.memory_size, OC_VIDEO_ALIGN, 3, &g_video.memory_off) < 0) return -1;
  if (sceKernelMapDirectMemory(&g_video.memory, g_video.memory_size, 0x33, 0, g_video.memory_off, OC_VIDEO_ALIGN) < 0) return -1;
  uint32_t *px = (uint32_t *)g_video.memory;
  for (size_t i = 0; i < OC_VIDEO_BYTES * 2 / 4; i++) px[i] = 0xFF08090Au;
  OrbisVideoOutBufferAttribute attr;
  sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, OC_VIDEO_WIDTH, OC_VIDEO_HEIGHT, OC_VIDEO_WIDTH);
  void *buffers[] = {g_video.memory, (char *)g_video.memory + OC_VIDEO_BYTES};
  if (sceVideoOutRegisterBuffers(g_video.handle, 0, buffers, 2, &attr) < 0) return -1;
  sceVideoOutSetFlipRate(g_video.handle, ORBIS_VIDEO_OUT_FLIP_60HZ);
  return 0;
}

static uint32_t *video_backbuffer(void) {
  return (uint32_t *)((char *)g_video.memory + (g_video.frame % 2) * OC_VIDEO_BYTES);
}

static void video_present(void) {
  sceVideoOutSubmitFlip(g_video.handle, g_video.frame % 2, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_video.frame);
  g_video.frame++;
}

static int copy_file(const char *src, const char *dst) {
  int in = open(src, O_RDONLY);
  if (in < 0) return -1;
  char tmp[512];
  if (snprintf(tmp, sizeof(tmp), "%s.tmp", dst) >= (int)sizeof(tmp)) {
    close(in);
    return -1;
  }
  int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0755);
  if (out < 0) {
    close(in);
    return -1;
  }
  char buf[32768];
  ssize_t n;
  while ((n = read(in, buf, sizeof(buf))) > 0) {
    ssize_t off = 0;
    while (off < n) {
      ssize_t w = write(out, buf + off, (size_t)(n - off));
      if (w <= 0) {
        close(in);
        close(out);
        unlink(tmp);
        return -1;
      }
      off += w;
    }
  }
  close(in);
  close(out);
  if (n < 0 || rename(tmp, dst) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

static void write_enter_assign_file(int enter_cross) {
  int fd = open(OC_ENTER_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) {
    const char *v = enter_cross ? "cross" : "circle";
    (void)write(fd, v, strlen(v));
    close(fd);
    (void)chmod(OC_ENTER_PATH, 0644);
  }
}

static void register_goldhen_plugin(void) {
  const char *ini = "/data/GoldHEN/plugins.ini";
  const char *entry = "/data/GoldHEN/plugins/orbiscast_audio_tap.prx";
  FILE *f = fopen(ini, "r");
  if (f) {
    char line[512];
    while (fgets(line, sizeof(line), f)) {
      if (strstr(line, "orbiscast_audio_tap.prx")) {
        fclose(f);
        return;
      }
    }
    fclose(f);
  }
  f = fopen(ini, "a");
  if (f) {
    fprintf(f, "\n[default]\n%s\n", entry);
    fclose(f);
  }
}

static int http_request(uint16_t port, const char *method, const char *path, char *body, size_t body_cap) {
  if (body && body_cap > 0) body[0] = '\0';
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  struct timeval tv = {.tv_sec = 1, .tv_usec = 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  struct sockaddr_in a;
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
  if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
    close(fd);
    return -1;
  }
  char req[256];
  int rn = snprintf(req, sizeof(req),
                    "%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n",
                    method, path);
  if (rn > 0) (void)send(fd, req, (size_t)rn, 0);
  char resp[4096];
  size_t got = 0;
  while (got + 1 < sizeof(resp)) {
    ssize_t n = recv(fd, resp + got, sizeof(resp) - 1 - got, 0);
    if (n <= 0) break;
    got += (size_t)n;
  }
  resp[got] = '\0';
  close(fd);
  if (got == 0) return -1;
  const char *sep = strstr(resp, "\r\n\r\n");
  if (body && body_cap > 0) {
    const char *src = sep ? sep + 4 : resp;
    snprintf(body, body_cap, "%s", src);
  }
  return strstr(resp, " 200 ") != NULL ? 0 : -1;
}

static int probe_daemon_port(uint16_t port, int *version_match) {
  if (version_match) *version_match = 1;
  char resp[1024];
  if (http_request(port, "GET", "/rtmp/status", resp, sizeof(resp)) != 0) return 0;
  if (strstr(resp, "\"active\":") == NULL) return 0;
  if (version_match) {
    char needle[64];
    snprintf(needle, sizeof(needle), "\"version\":\"%s\"", ORBISCAST_VERSION);
    *version_match = (strstr(resp, needle) != NULL);
  }
  return 1;
}

static uint16_t find_daemon_port(int *version_match) {
  for (uint16_t p = OC_HTTP_PORT_BASE; p < OC_HTTP_PORT_BASE + OC_HTTP_PORT_SCAN; p++) {
    if (probe_daemon_port(p, version_match)) return p;
  }
  return 0;
}

static int launch_daemon_via_binloader(const char *elf_path, int *binloader_ok, int *version_match) {
  *binloader_ok = 1;
  *version_match = 1;
  uint16_t existing = find_daemon_port(version_match);
  if (existing) return (int)existing;
  int in = open(elf_path, O_RDONLY);
  if (in < 0) return 0;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    close(in);
    return 0;
  }
  struct sockaddr_in a;
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_port = htons(9090);
  inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
  if (connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0) {
    char buf[32768];
    ssize_t n;
    while ((n = read(in, buf, sizeof(buf))) > 0) {
      ssize_t off = 0;
      while (off < n) {
        ssize_t w = send(fd, buf + off, (size_t)(n - off), 0);
        if (w <= 0) break;
        off += w;
      }
    }
  } else {
    *binloader_ok = 0;
  }
  close(fd);
  close(in);
  if (!*binloader_ok) return 0;
  for (int i = 0; i < 20; i++) {
    uint16_t port = find_daemon_port(version_match);
    if (port) return (int)port;
    usleep(250000);
  }
  return 0;
}

static int read_problem_summary(int had_before, time_t mtime_before, char *out, size_t cap) {
  if (!out || cap == 0) return 0;
  out[0] = '\0';
  struct stat st;
  if (stat("/data/pbs/ps4/problems.txt", &st) != 0) return 0;
  if (had_before && st.st_mtime == mtime_before) return 0;
  FILE *f = fopen("/data/pbs/ps4/problems.txt", "r");
  if (!f) return 0;
  char line[256], last[256];
  last[0] = '\0';
  while (fgets(line, sizeof(line), f)) {
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
    if (strncmp(line, "FATAL ", 6) == 0 || strncmp(line, "SUMMARY ", 8) == 0) {
      snprintf(last, sizeof(last), "%s", line);
    }
  }
  fclose(f);
  if (!last[0]) return 0;
  snprintf(out, cap, "%s", last);
  return 1;
}

static void send_launcher_notify(const char *text) {
  OrbisNotificationRequest req;
  memset(&req, 0, sizeof(req));
  req.type = NotificationRequest;
  req.useIconImageUri = 1;
  req.targetId = -1;
  snprintf(req.message, sizeof(req.message), "%s", text);
  snprintf(req.iconUri, sizeof(req.iconUri), "cxml://psnotification/tex_icon_system");
  (void)sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static void show_notice(int32_t user_id, const char *text) {
  sceSysmoduleLoadModule(ORBIS_SYSMODULE_MESSAGE_DIALOG);
  if (sceMsgDialogInitialize() < 0) return;
  OrbisMsgDialogUserMessageParam umsg;
  memset(&umsg, 0, sizeof(umsg));
  umsg.buttonType = ORBIS_MSG_DIALOG_BUTTON_TYPE_OK;
  umsg.msg = text;

  OrbisMsgDialogParam param;
  memset(&param, 0, sizeof(param));
  param.baseParam.size = (uint32_t)sizeof(param.baseParam);
  param.baseParam.magic = (uint32_t)(ORBIS_COMMON_DIALOG_MAGIC_NUMBER + (uint64_t)(uintptr_t)&param.baseParam);
  param.size = sizeof(param);
  param.mode = ORBIS_MSG_DIALOG_MODE_USER_MSG;
  param.userMsgParam = &umsg;
  param.userId = user_id;

  if (sceMsgDialogOpen(&param) >= 0) {
    while (sceMsgDialogUpdateStatus() == ORBIS_COMMON_DIALOG_STATUS_RUNNING) {
      video_present();
      usleep(16667);
    }
    sceMsgDialogClose();
  }
  sceMsgDialogTerminate();
}

/* Minimal JSON extractors for daemon status payloads */
static int json_get_bool(const char *j, const char *key, int def) {
  char pat[64];
  snprintf(pat, sizeof(pat), "\"%s\":", key);
  const char *p = strstr(j, pat);
  if (!p) return def;
  p += strlen(pat);
  while (*p == ' ') p++;
  if (strncmp(p, "true", 4) == 0) return 1;
  if (strncmp(p, "false", 5) == 0) return 0;
  return def;
}

static uint64_t json_get_u64(const char *j, const char *key, uint64_t def) {
  char pat[64];
  snprintf(pat, sizeof(pat), "\"%s\":", key);
  const char *p = strstr(j, pat);
  if (!p) return def;
  p += strlen(pat);
  while (*p == ' ') p++;
  if (*p < '0' || *p > '9') return def;
  return strtoull(p, NULL, 10);
}

static void json_get_str(const char *j, const char *key, char *out, size_t cap) {
  if (!out || cap == 0) return;
  out[0] = '\0';
  char pat[64];
  snprintf(pat, sizeof(pat), "\"%s\":\"", key);
  const char *p = strstr(j, pat);
  if (!p) return;
  p += strlen(pat);
  size_t i = 0;
  while (*p && *p != '"' && i + 1 < cap) {
    if (*p == '\\' && p[1]) p++;
    out[i++] = *p++;
  }
  out[i] = '\0';
}

typedef struct {
  int active;
  int connected;
  int configured;
  int standby;
  uint64_t uptime_s;
  uint64_t kbps;
  uint64_t frames_sent;
  uint64_t audio_sent;
  uint64_t frames_dropped;
  uint64_t reconnects;
  char lan_ip[64];
  char live_service[64];
  char live_host[64];
  char dest[64];
  int recording;
  uint64_t rec_seconds;
  int height;
  int fps;
  int profile_changing;
} oc_state_t;

static void format_clock(uint64_t s, char *out, size_t cap) {
  snprintf(out, cap, "%llu:%02llu:%02llu",
           (unsigned long long)(s / 3600ULL),
           (unsigned long long)((s / 60ULL) % 60ULL),
           (unsigned long long)(s % 60ULL));
}

static void poll_daemon(uint16_t port, oc_state_t *st) {
  char buf[2048];
  if (http_request(port, "GET", "/rtmp/status", buf, sizeof(buf)) == 0) {
    st->active = json_get_bool(buf, "active", 0);
    st->connected = json_get_bool(buf, "connected", 0);
    st->configured = json_get_bool(buf, "configured", 0);
    st->standby = json_get_bool(buf, "standby", 0);
    st->uptime_s = json_get_u64(buf, "uptime_s", 0);
    st->kbps = json_get_u64(buf, "kbps", 0);
    st->frames_sent = json_get_u64(buf, "frames_sent", 0);
    st->audio_sent = json_get_u64(buf, "audio_sent", 0);
    st->frames_dropped = json_get_u64(buf, "frames_dropped", 0);
    st->reconnects = json_get_u64(buf, "reconnects", 0);
    json_get_str(buf, "lan_ip", st->lan_ip, sizeof(st->lan_ip));
    json_get_str(buf, "live_service", st->live_service, sizeof(st->live_service));
    json_get_str(buf, "live_host", st->live_host, sizeof(st->live_host));
  }
  if (http_request(port, "GET", "/status.json", buf, sizeof(buf)) == 0) {
    st->recording = json_get_bool(buf, "recording", 0);
    st->rec_seconds = json_get_u64(buf, "recording_seconds", 0);
  }
  if (http_request(port, "GET", "/config.json", buf, sizeof(buf)) == 0) {
    st->height = (int)json_get_u64(buf, "height", 720);
    st->fps = (int)json_get_u64(buf, "fps", 60);
    st->profile_changing = json_get_bool(buf, "profile_changing", 0);
  }
  if (http_request(port, "GET", "/oc/settings", buf, sizeof(buf)) == 0) {
    json_get_str(buf, "dest", st->dest, sizeof(st->dest));
  }
}

typedef struct {
  char title[96];
  char sub[128];
  char val[64];
  int primary;
  int disabled;
  int action_id;
} oc_row_t;

enum {
  ACT_NONE = 0,
  ACT_TOGGLE_LIVE = 1,
  ACT_TOGGLE_REC = 2,
  ACT_SWITCH_RES = 3,
  ACT_EXIT = 4,
};

static const char *const k_cats[5] = {
    "Broadcast", "Capture", "Controls", "Web Studio", "Exit"
};

static int build_rows(int cat, uint16_t port, const oc_state_t *st, oc_row_t *rows) {
  int n = 0;
  char clk[32];
  const char *dest = st->live_service[0] ? st->live_service : (st->dest[0] ? st->dest : (st->live_host[0] ? st->live_host : "RTMP"));
  if (cat == 0) {
    format_clock(st->uptime_s, clk, sizeof(clk));
    snprintf(rows[n].title, sizeof(rows[n].title), "%s", st->active ? "End broadcast" : "Go live");
    if (st->active) {
      snprintf(rows[n].sub, sizeof(rows[n].sub), st->connected ? "Live on %s for %s" : "Connecting to %s...", dest, clk);
      snprintf(rows[n].val, sizeof(rows[n].val), "%s", st->connected ? "LIVE" : "WAIT");
    } else if (st->standby) {
      snprintf(rows[n].sub, sizeof(rows[n].sub), "Paused while Remote Play is connected");
      snprintf(rows[n].val, sizeof(rows[n].val), "PAUSED");
    } else if (st->configured) {
      snprintf(rows[n].sub, sizeof(rows[n].sub), "Streams to %s", dest);
      snprintf(rows[n].val, sizeof(rows[n].val), "READY");
    } else {
      snprintf(rows[n].sub, sizeof(rows[n].sub), "Set stream key in Web Studio first");
      snprintf(rows[n].val, sizeof(rows[n].val), "SETUP");
    }
    rows[n].primary = 1;
    rows[n].disabled = (!st->active && (!st->configured || st->standby));
    rows[n].action_id = ACT_TOGGLE_LIVE;
    n++;

    snprintf(rows[n].title, sizeof(rows[n].title), "Stream health");
    if (st->connected) {
      snprintf(rows[n].sub, sizeof(rows[n].sub), "%.1f Mbps upload | %llu dropped | audio %llu pkts",
               (double)st->kbps / 1000.0,
               (unsigned long long)st->frames_dropped,
               (unsigned long long)st->audio_sent);
      snprintf(rows[n].val, sizeof(rows[n].val), st->audio_sent > 0 ? "AUDIO ON" : "VIDEO ONLY");
    } else {
      snprintf(rows[n].sub, sizeof(rows[n].sub), "%dp%d hardware capture ready", st->height ? st->height : 720, st->fps ? st->fps : 60);
      snprintf(rows[n].val, sizeof(rows[n].val), "IDLE");
    }
    rows[n].primary = 0;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_NONE;
    n++;

    snprintf(rows[n].title, sizeof(rows[n].title), "Destination");
    snprintf(rows[n].sub, sizeof(rows[n].sub), st->configured ? "Configured on console (edit in Web Studio)" : "Not configured yet");
    snprintf(rows[n].val, sizeof(rows[n].val), "%s", st->configured ? dest : "NONE");
    rows[n].primary = 0;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_NONE;
    n++;
  } else if (cat == 1) {
    format_clock(st->rec_seconds, clk, sizeof(clk));
    snprintf(rows[n].title, sizeof(rows[n].title), "Record on console");
    snprintf(rows[n].sub, sizeof(rows[n].sub), st->recording ? "Recording MP4 (%s)" : "Saves H.264/MP4 files on console", clk);
    snprintf(rows[n].val, sizeof(rows[n].val), "%s", st->recording ? "ON" : "OFF");
    rows[n].primary = 1;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_TOGGLE_REC;
    n++;

    int locked = st->active || st->recording;
    snprintf(rows[n].title, sizeof(rows[n].title), "Resolution");
    snprintf(rows[n].sub, sizeof(rows[n].sub), locked ? "Locked while live or recording" : "Select to switch between 720p and 1080p");
    snprintf(rows[n].val, sizeof(rows[n].val), "%dp", st->height ? st->height : 720);
    rows[n].primary = 0;
    rows[n].disabled = locked;
    rows[n].action_id = ACT_SWITCH_RES;
    n++;
  } else if (cat == 2) {
    snprintf(rows[n].title, sizeof(rows[n].title), "In-game Quick Menu");
    snprintf(rows[n].sub, sizeof(rows[n].sub), "Hold L1 + R1 + Touchpad for 0.5s inside any game");
    snprintf(rows[n].val, sizeof(rows[n].val), "L1+R1+PAD");
    rows[n].primary = 0;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_NONE;
    n++;

    snprintf(rows[n].title, sizeof(rows[n].title), "Quick Go Live / End");
    snprintf(rows[n].sub, sizeof(rows[n].sub), "Hold L1 + R1 + L3 for 0.5s inside any game");
    snprintf(rows[n].val, sizeof(rows[n].val), "L1+R1+L3");
    rows[n].primary = 0;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_NONE;
    n++;
  } else if (cat == 3) {
    snprintf(rows[n].title, sizeof(rows[n].title), "Web Studio URL");
    if (st->lan_ip[0]) {
      snprintf(rows[n].sub, sizeof(rows[n].sub), "Open http://%s:%u on your phone or laptop", st->lan_ip, (unsigned)port);
      snprintf(rows[n].val, sizeof(rows[n].val), ":%u", (unsigned)port);
    } else {
      snprintf(rows[n].sub, sizeof(rows[n].sub), "Open http://<PS4-IP>:%u on your local network", (unsigned)port);
      snprintf(rows[n].val, sizeof(rows[n].val), ":%u", (unsigned)port);
    }
    rows[n].primary = 0;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_NONE;
    n++;

    snprintf(rows[n].title, sizeof(rows[n].title), "PS4 IP Address");
    snprintf(rows[n].sub, sizeof(rows[n].sub), "Use Web Studio for Twitch/YouTube sign-in, keys, and chat");
    snprintf(rows[n].val, sizeof(rows[n].val), "%s", st->lan_ip[0] ? st->lan_ip : "UNKNOWN");
    rows[n].primary = 0;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_NONE;
    n++;

    snprintf(rows[n].title, sizeof(rows[n].title), "Game Audio Tap");
    snprintf(rows[n].sub, sizeof(rows[n].sub), st->audio_sent > 0 ? "Receiving live PCM audio from game" : "Starts automatically when you launch a retail game");
    snprintf(rows[n].val, sizeof(rows[n].val), st->audio_sent > 0 ? "CONNECTED" : "WAITING");
    rows[n].primary = 0;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_NONE;
    n++;
  } else {
    snprintf(rows[n].title, sizeof(rows[n].title), "Close OrbisCast");
    snprintf(rows[n].sub, sizeof(rows[n].sub), "Return to PS4 Home (daemon keeps streaming in background)");
    snprintf(rows[n].val, sizeof(rows[n].val), "HOME");
    rows[n].primary = 1;
    rows[n].disabled = 0;
    rows[n].action_id = ACT_EXIT;
    n++;
  }
  return n;
}

typedef struct {
  float cat_pos;
  float focus_idx;
  float list_slide_x;
  float list_alpha;
  float toast_alpha;
  uint32_t frame_tick;
} oc_anim_t;

static float oc_absf(float v) { return v < 0.0f ? -v : v; }

static void render_xmb(uint32_t *fb,
                       uint16_t port,
                       int cat,
                       int item,
                       int enter_cross,
                       const oc_state_t *st,
                       const char *toast,
                       const oc_anim_t *anim) {
  /* Deep dark Sony-style background */
  oc_fill_rect(fb, 0, 0, OC_FB_W, OC_FB_H, 0xFF08090Au);

  /* Gently breathing ambient orbital rings (bottom-right) */
  int drift = (int)((anim->frame_tick / 3u) % 80u);
  int wave = drift < 40 ? drift - 20 : 60 - drift;
  int ox = 1690 + wave / 2;
  int oy = 760 - wave / 3;
  oc_fill_circle(fb, ox, oy, 130, 0xFF111317u);
  oc_stroke_circle(fb, ox, oy, 132, 2, 0x16FFFFFFu);
  oc_stroke_circle(fb, ox, oy, 230 + wave / 2, 2, 0x12FFFFFFu);
  oc_stroke_circle(fb, ox, oy, 350 - wave / 2, 2, 0x0CFFFFFFu);
  oc_stroke_circle(fb, ox, oy, 490 + wave / 3, 2, 0x08FFFFFFu);

  /* Subtle top/bottom ambient bands */
  oc_fill_rect(fb, 0, 0, OC_FB_W, 140, 0xFF0D0F12u);
  oc_fill_rect(fb, 0, OC_FB_H - 96, OC_FB_W, 96, 0xFF0C0E11u);
  oc_fill_rect(fb, 0, 140, OC_FB_W, 1, 0x1AFFFFFFu);
  oc_fill_rect(fb, 0, OC_FB_H - 96, OC_FB_W, 1, 0x1AFFFFFFu);

  /* Brand mark + title */
  oc_fill_circle(fb, 112, 70, 22, 0xFFF7F8F8u);
  oc_stroke_circle(fb, 112, 70, 32, 3, 0x66FFFFFFu);
  oc_draw_text(fb, 164, 54, "OrbisCast", 4, 0xFFF7F8F8u);
  char ver_s[32];
  snprintf(ver_s, sizeof(ver_s), "v%s", ORBISCAST_VERSION);
  oc_draw_text(fb, 470, 62, ver_s, 2, 0xFF8A8F98u);

  /* Live status pill */
  char pill_txt[64];
  uint32_t dot_col = 0xFF62666Du;
  uint32_t pill_bg = 0xFF17181Bu;
  uint32_t pill_fg = 0xFFD0D6E0u;
  if (st->standby) {
    snprintf(pill_txt, sizeof(pill_txt), "Paused - Remote Play");
    dot_col = 0xFFF2C94Cu;
  } else if (st->connected) {
    char clk[32];
    format_clock(st->uptime_s, clk, sizeof(clk));
    snprintf(pill_txt, sizeof(pill_txt), "LIVE %s", clk);
    dot_col = 0xFFEB5757u;
    pill_bg = 0xFF2B1517u;
    pill_fg = 0xFFFF9B9Bu;
  } else if (st->active) {
    snprintf(pill_txt, sizeof(pill_txt), "Connecting...");
    dot_col = 0xFFF2C94Cu;
  } else if (st->configured) {
    snprintf(pill_txt, sizeof(pill_txt), "Ready");
    dot_col = 0xFF4CB782u;
  } else {
    snprintf(pill_txt, sizeof(pill_txt), "Not set up");
  }

  int pw = oc_text_width(pill_txt, 2) + 64;
  int px = OC_FB_W - 96 - pw;
  oc_fill_round_rect(fb, px, 46, pw, 48, 24, pill_bg);
  oc_fill_circle(fb, px + 26, 70, 7, dot_col);
  oc_draw_text(fb, px + 46, 62, pill_txt, 2, pill_fg);

  /* Web Studio hint on header */
  char hint[96];
  if (st->lan_ip[0]) snprintf(hint, sizeof(hint), "Web Studio: http://%s:%u", st->lan_ip, (unsigned)port);
  else snprintf(hint, sizeof(hint), "Web Studio: port %u", (unsigned)port);
  int hw = oc_text_width(hint, 2);
  oc_draw_text(fb, px - hw - 36, 62, hint, 2, 0xFF8A8F98u);

  /* Sony XMB gliding horizontal category ribbon (active category smoothly glides to anchor X=340) */
  int anchor_x = 340;
  int tab_base_y = 192;
  int tab_step = 264;
  for (int i = 0; i < 5; i++) {
    float rel = (float)i - anim->cat_pos;
    float dist = oc_absf(rel);
    float focus_t = dist < 1.0f ? (1.0f - dist) : 0.0f;
    int tw_box = 220 + (int)(28.0f * focus_t);
    int th_box = 62 + (int)(16.0f * focus_t);
    int tx = anchor_x + (int)(rel * (float)tab_step) + (248 - tw_box) / 2;
    int ty = tab_base_y + (78 - th_box) / 2;
    if (tx + tw_box < 40 || tx > OC_FB_W - 40) continue;

    uint32_t bg = oc_lerp_color(0xFF111216u, 0xFF282A30u, focus_t);
    uint32_t fg = oc_lerp_color(0xFF6B707Au, 0xFFF7F8F8u, focus_t);
    oc_fill_round_rect(fb, tx, ty, tw_box, th_box, 16, bg);
    if (focus_t > 0.08f) {
      oc_stroke_round_rect(fb, tx, ty, tw_box, th_box, 16, 2, oc_with_alpha(0xD0FFFFFFu, focus_t));
    }
    int label_w = oc_text_width(k_cats[i], 2);
    oc_draw_text(fb, tx + (tw_box - label_w) / 2, ty + (th_box - 16) / 2, k_cats[i], 2, fg);
  }

  /* Vertical XMB items list with gliding focus pill & category slide-in */
  oc_row_t rows[8];
  int nrows = build_rows(cat, port, st, rows);
  if (item >= nrows) item = nrows - 1;
  if (item < 0) item = 0;

  int list_x = 340 + (int)anim->list_slide_x;
  int list_y = 324;
  int list_w = 1240;
  int row_h = 112;
  int row_gap = 18;
  int row_step = row_h + row_gap;
  float la = anim->list_alpha;

  /* Draw subtle row backplates */
  for (int i = 0; i < nrows; i++) {
    int ry = list_y + i * row_step;
    oc_fill_round_rect(fb, list_x, ry, list_w, row_h, 18, oc_with_alpha(0xFF111215u, la));
  }

  /* Draw smoothly gliding focus highlight pill */
  int fy = list_y + (int)(anim->focus_idx * (float)row_step);
  int cur_primary = rows[item].primary && !rows[item].disabled;
  uint32_t pill_fill = cur_primary ? 0xFFF7F8F8u : 0xFF1F2023u;
  oc_fill_round_rect(fb, list_x, fy, list_w, row_h, 18, oc_with_alpha(pill_fill, la));
  if (!cur_primary) {
    oc_stroke_round_rect(fb, list_x, fy, list_w, row_h, 18, 3, oc_with_alpha(0xCCFFFFFFu, la));
  }

  /* Draw row typography with smooth proximity highlight */
  for (int i = 0; i < nrows; i++) {
    int ry = list_y + i * row_step;
    float d = oc_absf((float)i - anim->focus_idx);
    float ft = d < 1.0f ? (1.0f - d) : 0.0f;
    uint32_t base_title = rows[i].disabled ? 0xFF6B7079u : 0xFFF7F8F8u;
    uint32_t base_sub = 0xFF8A8F98u;
    uint32_t base_val = 0xFF9EA4AEu;
    uint32_t foc_title = (rows[i].primary && !rows[i].disabled) ? 0xFF08090Au : base_title;
    uint32_t foc_sub = (rows[i].primary && !rows[i].disabled) ? 0xFF3A3D42u : 0xFFD0D6E0u;
    uint32_t foc_val = (rows[i].primary && !rows[i].disabled) ? 0xFF08090Au : 0xFFF7F8F8u;

    uint32_t title_col = oc_with_alpha(oc_lerp_color(base_title, foc_title, ft), la);
    uint32_t sub_col = oc_with_alpha(oc_lerp_color(base_sub, foc_sub, ft), la);
    uint32_t val_col = oc_with_alpha(oc_lerp_color(base_val, foc_val, ft), la);

    oc_draw_text(fb, list_x + 36, ry + 22, rows[i].title, 3, title_col);
    oc_draw_text(fb, list_x + 36, ry + 66, rows[i].sub, 2, sub_col);
    if (rows[i].val[0]) {
      int vw = oc_text_width(rows[i].val, 2);
      oc_draw_text(fb, list_x + list_w - 36 - vw, ry + 48, rows[i].val, 2, val_col);
    }
  }

  /* Smoothly fading & rising toast message */
  if (toast && toast[0] && anim->toast_alpha > 0.02f) {
    int ty = OC_FB_H - 148 + (int)((1.0f - anim->toast_alpha) * 14.0f);
    oc_draw_text(fb, 340, ty, toast, 2, oc_with_alpha(0xFFF7F8F8u, anim->toast_alpha));
  }

  /* Footer bar with dynamic system Enter/Cancel button icons */
  oc_draw_text(fb, 96, OC_FB_H - 56, "D-Pad / Left Stick: Navigate", 2, 0xFF8A8F98u);

  int bx = OC_FB_W - 440;
  int by = OC_FB_H - 48;
  oc_draw_ps_icon(fb, bx, by, enter_cross);
  oc_draw_text(fb, bx + 28, by - 8, "Select", 2, 0xFFD0D6E0u);

  bx += 190;
  oc_draw_ps_icon(fb, bx, by, !enter_cross);
  oc_draw_text(fb, bx + 28, by - 8, "Back / Home", 2, 0xFFD0D6E0u);
}

int main(void) {
  (void)sceCommonDialogInitialize();
  sceUserServiceInitialize(NULL);

  int32_t enter_assign = 0;
  (void)sceSystemServiceParamGetInt(1000, &enter_assign);
  int enter_cross = (enter_assign == 1);

  mkdir("/data/orbiscast", 0755);
  mkdir("/data/orbiscast/web", 0755);
  mkdir("/data/GoldHEN", 0755);
  mkdir("/data/GoldHEN/plugins", 0755);

  write_enter_assign_file(enter_cross);
  copy_file("/app0/oc_index.html", "/data/orbiscast/web/index.html");
  copy_file("/app0/oc_app.html", "/data/orbiscast/web/app.html");
  copy_file("/app0/oc_overlay.html", "/data/orbiscast/web/overlay.html");
  copy_file("/app0/oc_oauth.js", "/data/orbiscast/web/oauth.js");
  copy_file("/app0/orbiscast_audio_tap.prx", "/data/GoldHEN/plugins/orbiscast_audio_tap.prx");
  register_goldhen_plugin();
  copy_file("/app0/orbiscast-daemon.elf", "/data/orbiscast/orbiscast-daemon.elf");

  struct stat prob_before;
  int had_prob_before = (stat("/data/pbs/ps4/problems.txt", &prob_before) == 0);
  int binloader_ok = 0;
  int version_match = 1;
  int daemon_port = launch_daemon_via_binloader("/data/orbiscast/orbiscast-daemon.elf", &binloader_ok, &version_match);
  if (daemon_port && !version_match) {
    send_launcher_notify("OrbisCast v" ORBISCAST_VERSION " installed. Reboot once to load the updated daemon.");
  }

  int32_t user_id = 0;
  sceUserServiceGetInitialUser(&user_id);
  if (video_init() < 0) {
    send_launcher_notify("OrbisCast couldn't open the TV display. Open Web Studio on port 7520 or reopen OrbisCast.");
    sceSystemServiceLoadExec("exit", NULL);
    return 0;
  }
  video_present();
  sceSystemServiceHideSplashScreen();

  if (!daemon_port) {
    if (!binloader_ok) {
      show_notice(user_id,
                  "OrbisCast couldn't connect to BinLoader on port 9090.\nTurn on BinLoader Server (or Payload Loader) in GoldHEN Settings, then open OrbisCast again.");
    } else {
      char summary[256], msg[512];
      if (read_problem_summary(had_prob_before, had_prob_before ? prob_before.st_mtime : 0, summary, sizeof(summary))) {
        snprintf(msg, sizeof(msg),
                 "OrbisCast couldn't start.\n%s\nDisconnect Remote Play if active, or check /data/pbs/ps4/problems.txt.",
                 summary);
      } else {
        snprintf(msg, sizeof(msg),
                 "OrbisCast daemon exited before starting (no new log written).\nDisconnect Remote Play if active, or check /data/pbs/ps4/problems.txt.");
      }
      show_notice(user_id, msg);
    }
    sceSystemServiceLoadExec("exit", NULL);
    return 0;
  }

  (void)scePadInit();
  int32_t pad_handle = scePadOpen(user_id, ORBIS_PAD_PORT_TYPE_STANDARD, 0, NULL);

  uint32_t enter_mask = enter_cross ? ORBIS_PAD_BUTTON_CROSS : ORBIS_PAD_BUTTON_CIRCLE;
  uint32_t cancel_mask = enter_cross ? ORBIS_PAD_BUTTON_CIRCLE : ORBIS_PAD_BUTTON_CROSS;

  oc_state_t st;
  memset(&st, 0, sizeof(st));
  poll_daemon((uint16_t)daemon_port, &st);

  int cat = 0;
  int item = 0;
  char toast[160] = "";
  uint64_t toast_until = 0;
  uint64_t next_poll = oc_now_ms() + 1000;
  uint32_t prev_btn = 0;
  int prev_dir = 0;
  uint64_t next_dir_ms = 0;
  oc_anim_t anim = {.cat_pos = 0.0f, .focus_idx = 0.0f, .list_slide_x = 0.0f, .list_alpha = 1.0f, .toast_alpha = 0.0f, .frame_tick = 0};

  for (;;) {
    uint64_t now = oc_now_ms();
    if (now >= next_poll) {
      poll_daemon((uint16_t)daemon_port, &st);
      next_poll = now + 1000;
    }

    OrbisPadData pad;
    memset(&pad, 0, sizeof(pad));
    if (pad_handle >= 0 && scePadReadState(pad_handle, &pad) == 0) {
      uint32_t btn = pad.buttons;
      uint32_t pressed = btn & ~prev_btn;
      prev_btn = btn;

      int dir = 0;
      if ((btn & ORBIS_PAD_BUTTON_LEFT) || pad.leftStick.x < 72) dir = 1;
      else if ((btn & ORBIS_PAD_BUTTON_RIGHT) || pad.leftStick.x > 184) dir = 2;
      else if ((btn & ORBIS_PAD_BUTTON_UP) || pad.leftStick.y < 72) dir = 3;
      else if ((btn & ORBIS_PAD_BUTTON_DOWN) || pad.leftStick.y > 184) dir = 4;

      int fire_dir = 0;
      if (dir != 0) {
        if (dir != prev_dir) {
          fire_dir = dir;
          next_dir_ms = now + 260;
        } else if (now >= next_dir_ms) {
          fire_dir = dir;
          next_dir_ms = now + 130;
        }
      }
      prev_dir = dir;

      oc_row_t rows[8];
      int nrows = build_rows(cat, (uint16_t)daemon_port, &st, rows);
      if (item >= nrows) item = nrows - 1;

      if (fire_dir == 1 && cat > 0) {
        cat--;
        item = 0;
        anim.focus_idx = 0.0f;
        anim.list_slide_x = -56.0f;
        anim.list_alpha = 0.0f;
      } else if (fire_dir == 2 && cat < 4) {
        cat++;
        item = 0;
        anim.focus_idx = 0.0f;
        anim.list_slide_x = 56.0f;
        anim.list_alpha = 0.0f;
      } else if (fire_dir == 3 && item > 0) {
        item--;
      } else if (fire_dir == 4 && item + 1 < nrows) {
        item++;
      }

      if (pressed & cancel_mask) {
        break;
      }
      if (pressed & enter_mask) {
        oc_row_t *cur = &rows[item];
        if (!cur->disabled) {
          char resp[512];
          if (cur->action_id == ACT_TOGGLE_LIVE) {
            int rc = http_request((uint16_t)daemon_port, "POST", st.active ? "/rtmp/stop" : "/rtmp/start", resp, sizeof(resp));
            if (rc == 0 && strstr(resp, "\"ok\":true")) {
              snprintf(toast, sizeof(toast), "%s", st.active ? "Broadcast ended." : "Starting broadcast...");
            } else {
              snprintf(toast, sizeof(toast), "Couldn't start broadcast. Check stream key in Web Studio.");
            }
            toast_until = now + 4000;
            poll_daemon((uint16_t)daemon_port, &st);
          } else if (cur->action_id == ACT_TOGGLE_REC) {
            (void)http_request((uint16_t)daemon_port, "POST", st.recording ? "/record/stop" : "/record/start", resp, sizeof(resp));
            snprintf(toast, sizeof(toast), "%s", st.recording ? "Recording stopped." : "Recording started.");
            toast_until = now + 4000;
            poll_daemon((uint16_t)daemon_port, &st);
          } else if (cur->action_id == ACT_SWITCH_RES) {
            int next_h = (st.height == 1080) ? 720 : 1080;
            char path[64];
            snprintf(path, sizeof(path), "/capture/profile?height=%d", next_h);
            int rc = http_request((uint16_t)daemon_port, "POST", path, resp, sizeof(resp));
            snprintf(toast, sizeof(toast), rc == 0 ? "Switching resolution to %dp..." : "Couldn't switch resolution.", next_h);
            toast_until = now + 4000;
            poll_daemon((uint16_t)daemon_port, &st);
          } else if (cur->action_id == ACT_EXIT) {
            break;
          }
        }
      }
    }

    /* Advance 60fps exponential ease-out animations */
    anim.frame_tick++;
    anim.cat_pos += ((float)cat - anim.cat_pos) * 0.22f;
    if (oc_absf((float)cat - anim.cat_pos) < 0.002f) anim.cat_pos = (float)cat;
    anim.focus_idx += ((float)item - anim.focus_idx) * 0.26f;
    if (oc_absf((float)item - anim.focus_idx) < 0.002f) anim.focus_idx = (float)item;
    anim.list_slide_x *= 0.74f;
    if (oc_absf(anim.list_slide_x) < 0.4f) anim.list_slide_x = 0.0f;
    anim.list_alpha += (1.0f - anim.list_alpha) * 0.24f;
    if (anim.list_alpha > 0.99f) anim.list_alpha = 1.0f;
    float toast_target = (toast[0] && now < toast_until) ? 1.0f : 0.0f;
    anim.toast_alpha += (toast_target - anim.toast_alpha) * 0.22f;
    if (toast_target == 0.0f && anim.toast_alpha < 0.02f) {
      anim.toast_alpha = 0.0f;
      toast[0] = '\0';
    }

    uint32_t *fb = video_backbuffer();
    render_xmb(fb, (uint16_t)daemon_port, cat, item, enter_cross, &st, toast, &anim);
    video_present();
    usleep(16667);
  }

  if (pad_handle >= 0) scePadClose(pad_handle);
  sceSystemServiceLoadExec("exit", NULL);
  return 0;
}
