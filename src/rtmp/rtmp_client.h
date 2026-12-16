#ifndef PS4_STREAM_RTMP_CLIENT_H
#define PS4_STREAM_RTMP_CLIENT_H

#include "h264_flv.h"

#include <stddef.h>
#include <stdint.h>

#define PS4_RTMP_CHUNK_SIZE 4096

typedef struct {
  char host[256];
  uint16_t port;
  char app[128];
  char stream_key[256];
} ps4_rtmp_url_t;

typedef struct {
  int fd;
  int connected;
  int width;
  int height;
  int fps;
  int audio_rate;
  int audio_channels;
  int audio_header_sent;
  ps4_h264_state_t h264;
  uint8_t *scratch;
  size_t scratch_cap;
} ps4_rtmp_t;

int ps4_rtmp_parse_url(const char *url, ps4_rtmp_url_t *out);

int ps4_rtmp_connect(ps4_rtmp_t *ctx,
                     const char *rtmp_url,
                     int width,
                     int height,
                     int fps,
                     int audio_rate,
                     int audio_channels);

int ps4_rtmp_send_h264_annexb(ps4_rtmp_t *ctx,
                              const uint8_t *data,
                              size_t len,
                              uint32_t ts_ms);

int ps4_rtmp_send_aac(ps4_rtmp_t *ctx,
                      const uint8_t *aac_raw,
                      size_t len,
                      uint32_t ts_ms);

void ps4_rtmp_close(ps4_rtmp_t *ctx);

#endif
