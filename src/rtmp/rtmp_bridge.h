#ifndef PS4_STREAM_RTMP_BRIDGE_H
#define PS4_STREAM_RTMP_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

int ps4_rtmp_bridge_start(const char *url, int width, int height, int fps);
void ps4_rtmp_bridge_stop(void);
void ps4_rtmp_bridge_feed_video(const uint8_t *annexb, size_t len, uint32_t pts90k, int is_key);
size_t ps4_rtmp_bridge_status_json(char *out, size_t cap);

#endif
