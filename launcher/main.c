#include <arpa/inet.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <pthread.h>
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

#include "xmb_ui.h"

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

static void video_present_ram(const uint32_t *ram_fb) {
  OrbisVideoOutFlipStatus fs;
  for (int guard = 0; guard < 40; guard++) {
    memset(&fs, 0, sizeof(fs));
    if (sceVideoOutGetFlipStatus(g_video.handle, &fs) != 0) break;
    if (fs.numFlipPending == 0) break;
    usleep(500);
  }
  if (ram_fb) {
    memcpy(video_backbuffer(), ram_fb, OC_VIDEO_BYTES);
  }
  sceVideoOutSubmitFlip(g_video.handle, g_video.frame % 2, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_video.frame);
  g_video.frame++;
}

static void video_present(void) {
  video_present_ram(NULL);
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

static void poll_daemon(uint16_t port, oc_state_t *st) {
  char buf[4096];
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
  if (http_request(port, "GET", "/recordings", buf, sizeof(buf)) == 0) {
    int count = 0;
    uint64_t total_b = 0;
    const char *p = buf;
    while ((p = strstr(p, "\"bytes\":")) != NULL) {
      p += 8;
      while (*p == ' ') p++;
      if (*p >= '0' && *p <= '9') {
        total_b += strtoull(p, NULL, 10);
        count++;
      }
    }
    st->rec_count = count;
    st->rec_bytes = total_b;
  }
}

typedef struct {
  pthread_mutex_t mu;
  oc_state_t state;
  uint16_t port;
  volatile int stop;
  volatile int wake_now;
} oc_poller_t;

static void *poller_main(void *arg) {
  oc_poller_t *pl = (oc_poller_t *)arg;
  while (!pl->stop) {
    oc_state_t tmp;
    pthread_mutex_lock(&pl->mu);
    tmp = pl->state;
    pthread_mutex_unlock(&pl->mu);

    poll_daemon(pl->port, &tmp);

    pthread_mutex_lock(&pl->mu);
    pl->state = tmp;
    pl->wake_now = 0;
    pthread_mutex_unlock(&pl->mu);

    for (int i = 0; i < 30 && !pl->stop && !pl->wake_now; i++) {
      usleep(50000);
    }
  }
  return NULL;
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

  /* Pre-render static background and bake Inter glyph cache in cached system RAM */
  uint32_t *bg_buf = (uint32_t *)malloc(OC_VIDEO_BYTES);
  uint32_t *ram_fb = (uint32_t *)malloc(OC_VIDEO_BYTES);
  xmb_fonts_t fonts;
  if (!bg_buf || !ram_fb || xmb_fonts_init(&fonts, "/app0/oc_font_reg.ttf", "/app0/oc_font_sb.ttf") != 0) {
    send_launcher_notify("OrbisCast couldn't initialize display resources.");
    sceSystemServiceLoadExec("exit", NULL);
    return 0;
  }
  xmb_render_static_bg(bg_buf);
  video_present_ram(bg_buf);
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

  oc_poller_t poller;
  memset(&poller, 0, sizeof(poller));
  pthread_mutex_init(&poller.mu, NULL);
  poller.port = (uint16_t)daemon_port;
  poll_daemon((uint16_t)daemon_port, &poller.state);

  pthread_t poll_th;
  int poll_th_ok = (pthread_create(&poll_th, NULL, poller_main, &poller) == 0);

  int cat = (!poller.state.configured && !poller.state.dest[0]) ? 1 : 0;
  int item = 0;
  float cat_anim = (float)cat;
  float item_anim = 0.0f;
  float list_shift_x = 0.0f;
  float list_alpha = 1.0f;
  float toast_alpha = 0.0f;

  char toast[160] = "";
  uint64_t toast_until = 0;
  uint32_t prev_btn = 0;
  int prev_dir = 0;
  uint64_t next_dir_ms = 0;
  uint64_t prev_frame_ms = oc_now_ms();

  xmb_qr_t qr;
  memset(&qr, 0, sizeof(qr));
  char qr_url[96] = "";

  for (;;) {
    uint64_t now = oc_now_ms();
    float dt = (float)(now - prev_frame_ms) / 1000.0f;
    prev_frame_ms = now;
    if (dt < 0.004f) dt = 0.004f;
    if (dt > 0.050f) dt = 0.050f;

    oc_state_t st;
    pthread_mutex_lock(&poller.mu);
    st = poller.state;
    pthread_mutex_unlock(&poller.mu);

    if (st.lan_ip[0]) {
      char want_url[96];
      snprintf(want_url, sizeof(want_url), "http://%s:%u", st.lan_ip, (unsigned)daemon_port);
      if (strcmp(want_url, qr_url) != 0) {
        if (xmb_qr_encode(want_url, &qr) == 0) {
          snprintf(qr_url, sizeof(qr_url), "%s", want_url);
        }
      }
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
          next_dir_ms = now + 240;
        } else if (now >= next_dir_ms) {
          fire_dir = dir;
          next_dir_ms = now + 115;
        }
      }
      prev_dir = dir;

      oc_row_t rows[6];
      int nrows = oc_build_rows(cat, (uint16_t)daemon_port, &st, rows);
      if (item >= nrows) item = nrows - 1;
      if (item < 0) item = 0;

      if (fire_dir == 1 && cat > 0) {
        cat--;
        item = 0;
        item_anim = 0.0f;
        list_shift_x = -36.0f;
        list_alpha = 0.0f;
      } else if (fire_dir == 2 && cat + 1 < OC_CAT_COUNT) {
        cat++;
        item = 0;
        item_anim = 0.0f;
        list_shift_x = 36.0f;
        list_alpha = 0.0f;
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
        if (!cur->disabled && cur->action_id != ACT_NONE) {
          char resp[512];
          if (cur->action_id == ACT_TOGGLE_LIVE) {
            int rc = http_request((uint16_t)daemon_port, "POST", st.active ? "/rtmp/stop" : "/rtmp/start", resp, sizeof(resp));
            if (rc == 0 && strstr(resp, "\"ok\":true")) {
              snprintf(toast, sizeof(toast), "%s", st.active ? "Broadcast ended." : "Starting broadcast\xe2\x80\xa6");
            } else {
              snprintf(toast, sizeof(toast), "Couldn't start the broadcast. Check your network and stream key.");
            }
            toast_until = now + 4500;
            poller.wake_now = 1;
          } else if (cur->action_id == ACT_TOGGLE_REC) {
            (void)http_request((uint16_t)daemon_port, "POST", st.recording ? "/record/stop" : "/record/start", resp, sizeof(resp));
            snprintf(toast, sizeof(toast), "%s", st.recording ? "Recording stopped." : "Recording started.");
            toast_until = now + 4500;
            poller.wake_now = 1;
          } else if (cur->action_id == ACT_SWITCH_RES) {
            int next_h = (st.height == 1080) ? 720 : 1080;
            char path[64];
            snprintf(path, sizeof(path), "/capture/profile?height=%d", next_h);
            int rc = http_request((uint16_t)daemon_port, "POST", path, resp, sizeof(resp));
            snprintf(toast, sizeof(toast), rc == 0 ? "Switching to %dp\xe2\x80\xa6" : "Couldn't change resolution.", next_h);
            toast_until = now + 4500;
            poller.wake_now = 1;
          }
        }
      }
    }

    /* Frame-rate-independent exponential ease-out (~200ms cubic-bezier feel) */
    float k_cat = 1.0f - expf(-16.0f * dt);
    float k_item = 1.0f - expf(-20.0f * dt);
    cat_anim += ((float)cat - cat_anim) * k_cat;
    if (fabsf((float)cat - cat_anim) < 0.002f) cat_anim = (float)cat;
    item_anim += ((float)item - item_anim) * k_item;
    if (fabsf((float)item - item_anim) < 0.002f) item_anim = (float)item;
    list_shift_x *= expf(-18.0f * dt);
    if (fabsf(list_shift_x) < 0.3f) list_shift_x = 0.0f;
    list_alpha += (1.0f - list_alpha) * k_cat;
    if (list_alpha > 0.992f) list_alpha = 1.0f;
    float toast_target = (toast[0] && now < toast_until) ? 1.0f : 0.0f;
    toast_alpha += (toast_target - toast_alpha) * k_cat;
    if (toast_target == 0.0f && toast_alpha < 0.02f) {
      toast_alpha = 0.0f;
      toast[0] = '\0';
    }

    oc_render_params_t rp;
    rp.cat = cat;
    rp.item = item;
    rp.cat_anim = cat_anim;
    rp.item_anim = item_anim;
    rp.list_alpha = list_alpha;
    rp.list_shift_x = list_shift_x;
    rp.toast_alpha = toast_alpha;
    rp.enter_cross = enter_cross;
    rp.port = (uint16_t)daemon_port;
    rp.toast = toast;
    rp.qr = qr.size > 0 ? &qr : NULL;
    rp.qr_url = qr_url;

    oc_render_frame(ram_fb, bg_buf, &fonts, &st, &rp);
    video_present_ram(ram_fb);
  }

  poller.stop = 1;
  if (poll_th_ok) pthread_join(poll_th, NULL);
  if (pad_handle >= 0) scePadClose(pad_handle);
  sceSystemServiceLoadExec("exit", NULL);
  return 0;
}
