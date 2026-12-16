#ifndef PS4_STREAM_H264_FLV_H
#define PS4_STREAM_H264_FLV_H

#include <stddef.h>
#include <stdint.h>

#define PS4_MAX_SPS_LEN 256
#define PS4_MAX_PPS_LEN 256

typedef struct {
  uint8_t sps[PS4_MAX_SPS_LEN];
  size_t sps_len;
  uint8_t pps[PS4_MAX_PPS_LEN];
  size_t pps_len;
  int config_dirty;
} ps4_h264_state_t;

void ps4_h264_state_init(ps4_h264_state_t *st);

size_t ps4_flv_build_avc_seq_header(const ps4_h264_state_t *st, uint8_t *out, size_t cap);

size_t ps4_flv_build_avc_nalu(ps4_h264_state_t *st,
                              const uint8_t *annexb,
                              size_t len,
                              uint8_t *out,
                              size_t cap,
                              int *is_keyframe);

size_t ps4_flv_build_aac_seq_header(int sample_rate, int channels, uint8_t *out, size_t cap);

size_t ps4_flv_build_aac_frame(const uint8_t *aac_raw, size_t len, uint8_t *out, size_t cap);

#endif
