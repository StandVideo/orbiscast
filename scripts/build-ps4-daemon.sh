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

python3 - "$TMP_STAGE/payload/src/common/http/server.c" "$TMP_STAGE/payload/build.sh" << 'PY'
import sys

srv_path, bld_path = sys.argv[1], sys.argv[2]
srv = open(srv_path, "r", encoding="utf-8").read()

inc_anchor = '#include "common/http/recording_storage.h"'
assert inc_anchor in srv
srv = srv.replace(inc_anchor, inc_anchor + '\n#include "ps4_stream/rtmp_bridge.h"', 1)

pub_anchor = "    } else { live.rec_frames++; live.rec_bytes += length; }\n  }\n  pthread_cond_broadcast(&live.changed);\n  pthread_mutex_unlock(&live.lock);"
assert pub_anchor in srv
feed_snippet = """    } else { live.rec_frames++; live.rec_bytes += length; }
  }
  if (frame->key && live.sps_len > 0 && live.pps_len > 0) {
    ps4_rtmp_bridge_feed_video(live.sps, live.sps_len, pts, 1);
    ps4_rtmp_bridge_feed_video(live.pps, live.pps_len, pts, 1);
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
    pthread_mutex_lock(&live.lock);
    if (live.width > 0) w = live.width;
    if (live.height > 0) h = live.height;
    if (live.fps > 0) f = live.fps;
    live.key_request = 1;
    pthread_mutex_unlock(&live.lock);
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
scp -q "$DOCKER_HOST_SSH:/tmp/ps4-stream-build/payload/build/ps4/pbs-remote-stream.elf" "$OUT_DIR/ps4-stream-daemon.elf"
ls -lh "$OUT_DIR/ps4-stream-daemon.elf"
