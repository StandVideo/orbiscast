#!/usr/bin/env bash
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
PBS_SRC=${PBS_PAYLOAD_DIR:-"$ROOT/../fork/PBS-Payload"}
DOCKER_HOST_SSH=${PS4_DOCKER_HOST:-docker}
OUT_DIR="$ROOT/build/ps4"

if [[ ! -d "$PBS_SRC/payload" ]]; then
  echo "Missing PBS-Payload checkout at $PBS_SRC" >&2
  exit 1
fi

mkdir -p "$OUT_DIR"
TMP_STAGE=$(mktemp -d)
trap 'rm -rf "$TMP_STAGE"' EXIT

cp -R "$PBS_SRC/payload" "$TMP_STAGE/payload"
cp -R "$PBS_SRC/tools" "$TMP_STAGE/tools"
mkdir -p "$TMP_STAGE/payload/src/ps4_stream"
cp "$ROOT"/src/rtmp/*.h "$ROOT"/src/rtmp/*.c "$TMP_STAGE/payload/src/ps4_stream/"

python3 - "$TMP_STAGE/payload/src/common/http/server.c" "$TMP_STAGE/payload/build.sh" "$TMP_STAGE/payload/src/platform/ps4/system/kernel_write.c" << 'PY'
import sys

srv_path, bld_path, kw_path = sys.argv[1], sys.argv[2], sys.argv[3]
kw = open(kw_path, "r", encoding="utf-8").read()
kw_anchor = """  if (find_copyin(&real, &seen, log)) {
    if (log)
      fprintf(log, "kwrite: copyin discovery failed near copyout=%p (%u prologues)\\n",
              (void *)KERNEL_ADDRESS_COPYOUT, seen);
    return -1;
  }"""
assert kw_anchor in kw
kw_fix = """  if (find_copyin(&real, &seen, log)) {
    unsigned char sdk_buf[0x100];
    int has_movsq = 0;
    if (KERNEL_ADDRESS_COPYIN && kernel_copyout(KERNEL_ADDRESS_COPYIN, sdk_buf, sizeof sdk_buf) == 0) {
      for (size_t j = 0; j + sizeof rep_movsq <= sizeof sdk_buf; ++j) {
        if (!memcmp(sdk_buf + j, rep_movsq, sizeof rep_movsq)) {
          has_movsq = 1;
          break;
        }
      }
    }
    if (has_movsq) {
      if (log)
        fprintf(log, "kwrite: verified SDK copyin (+%lx)\\n",
                (long)(KERNEL_ADDRESS_COPYIN - KERNEL_ADDRESS_IMAGE_BASE));
      ready = 1;
      return 0;
    }
    if (log)
      fprintf(log, "kwrite: copyin discovery failed near copyout=%p (%u prologues)\\n",
              (void *)KERNEL_ADDRESS_COPYOUT, seen);
    return -1;
  }"""
kw = kw.replace(kw_anchor, kw_fix, 1)
open(kw_path, "w", encoding="utf-8").write(kw)
srv = open(srv_path, "r", encoding="utf-8").read()

inc_anchor = '#include "common/http/recording_storage.h"'
assert inc_anchor in srv
srv = srv.replace(inc_anchor, inc_anchor + '\n#include "ps4_stream/rtmp_bridge.h"', 1)

pub_anchor = "    } else { live.rec_frames++; live.rec_bytes += length; }\n  }\n  pthread_cond_broadcast(&live.changed);\n  pthread_mutex_unlock(&live.lock);"
assert pub_anchor in srv
feed_snippet = """    } else { live.rec_frames++; live.rec_bytes += length; }
  }
  ps4_rtmp_bridge_feed_video(data, length, pts, frame->key);
  pthread_cond_broadcast(&live.changed);
  pthread_mutex_unlock(&live.lock);"""
srv = srv.replace(pub_anchor, feed_snippet, 1)

route_anchor = '  else if (!strcmp(method, "GET") && !strcmp(path, "/status.json")) status(fd);'
assert route_anchor in srv
rtmp_routes = route_anchor + """
  else if (!strcmp(method, "GET") && !strcmp(path, "/rtmp/status")) {
    char j[256];
    size_t jn = ps4_rtmp_bridge_status_json(j, sizeof(j));
    reply(fd, "application/json", j, jn);
  } else if (!strcmp(method, "POST") && !strncmp(path, "/rtmp/start?url=", 16)) {
    int w = 1280, h = 720, f = 60;
    unsigned char sps[128], pps[128];
    size_t sps_len = 0, pps_len = 0;
    pthread_mutex_lock(&live.lock);
    if (live.width > 0) w = live.width;
    if (live.height > 0) h = live.height;
    if (live.fps > 0) f = live.fps;
    if (live.sps_len > 0 && live.sps_len <= sizeof sps) { memcpy(sps, live.sps, live.sps_len); sps_len = live.sps_len; }
    if (live.pps_len > 0 && live.pps_len <= sizeof pps) { memcpy(pps, live.pps, live.pps_len); pps_len = live.pps_len; }
    live.key_request = 1;
    pthread_mutex_unlock(&live.lock);
    if (sps_len > 0 && pps_len > 0) ps4_rtmp_bridge_set_sps_pps(sps, sps_len, pps, pps_len);
    int rc = ps4_rtmp_bridge_start(path + 16, w, h, f);
    if (rc == 0) reply(fd, "application/json", "{\\"ok\\":true}", 11);
    else reply(fd, "application/json", "{\\"ok\\":false}", 12);
  } else if (!strcmp(method, "POST") && !strcmp(path, "/rtmp/stop")) {
    ps4_rtmp_bridge_stop();
    reply(fd, "application/json", "{\\"ok\\":true}", 11);
  }"""
srv = srv.replace(route_anchor, rtmp_routes, 1)

stop_anchor = "void pbs_h264_server_stop(void) {"
assert stop_anchor in srv
srv = srv.replace(stop_anchor, stop_anchor + "\n  ps4_rtmp_bridge_stop();", 1)

open(srv_path, "w", encoding="utf-8").write(srv)

bld = open(bld_path, "r", encoding="utf-8").read()
src_anchor = '"$root/src/common/http/server.c"'
assert src_anchor in bld
bld = bld.replace(
    src_anchor,
    src_anchor + ' "$root/src/ps4_stream/amf0.c" "$root/src/ps4_stream/h264_flv.c" "$root/src/ps4_stream/rtmp_client.c" "$root/src/ps4_stream/rtmp_bridge.c"',
    1,
)
open(bld_path, "w", encoding="utf-8").write(bld)
PY

tar -C "$TMP_STAGE" -czf - payload tools | ssh -o BatchMode=yes "$DOCKER_HOST_SSH" '
  rm -rf /tmp/ps4-stream-build && mkdir -p /tmp/ps4-stream-build
  tar -xzf - -C /tmp/ps4-stream-build
  docker run --rm -v /tmp/ps4-stream-build:/work \
    -e PS4_PAYLOAD_SDK=/opt/ps4-payload-sdk/ps4-payload-sdk \
    ps4-stream-builder:latest bash -c "bash payload/build.sh ps4 stream"
'
scp -q "$DOCKER_HOST_SSH:/tmp/ps4-stream-build/payload/build/ps4/pbs-remote-stream.elf" "$OUT_DIR/orbiscast-daemon.elf"
ls -lh "$OUT_DIR/orbiscast-daemon.elf"
