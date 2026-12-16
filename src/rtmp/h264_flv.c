#include "h264_flv.h"

#include <string.h>

void ps4_h264_state_init(ps4_h264_state_t *st) {
  memset(st, 0, sizeof(*st));
}

static int find_start_code(const uint8_t *buf, size_t len, size_t pos, size_t *sc_len) {
  for (size_t i = pos; i + 3 <= len; i++) {
    if (buf[i] == 0x00 && buf[i + 1] == 0x00) {
      if (buf[i + 2] == 0x01) {
        *sc_len = 3;
        return (int)i;
      }
      if (i + 4 <= len && buf[i + 2] == 0x00 && buf[i + 3] == 0x01) {
        *sc_len = 4;
        return (int)i;
      }
    }
  }
  return -1;
}

size_t ps4_flv_build_avc_seq_header(const ps4_h264_state_t *st, uint8_t *out, size_t cap) {
  if (st->sps_len < 4 || st->pps_len == 0) {
    return 0;
  }
  size_t needed = 5 + 6 + 2 + st->sps_len + 1 + 2 + st->pps_len;
  if (needed > cap) {
    return 0;
  }
  size_t p = 0;
  out[p++] = 0x17;
  out[p++] = 0x00;
  out[p++] = 0x00;
  out[p++] = 0x00;
  out[p++] = 0x00;

  out[p++] = 0x01;
  out[p++] = st->sps[1];
  out[p++] = st->sps[2];
  out[p++] = st->sps[3];
  out[p++] = 0xff;
  out[p++] = 0xe1;
  out[p++] = (uint8_t)((st->sps_len >> 8) & 0xff);
  out[p++] = (uint8_t)(st->sps_len & 0xff);
  memcpy(out + p, st->sps, st->sps_len);
  p += st->sps_len;

  out[p++] = 0x01;
  out[p++] = (uint8_t)((st->pps_len >> 8) & 0xff);
  out[p++] = (uint8_t)(st->pps_len & 0xff);
  memcpy(out + p, st->pps, st->pps_len);
  p += st->pps_len;
  return p;
}

size_t ps4_flv_build_avc_nalu(ps4_h264_state_t *st,
                              const uint8_t *annexb,
                              size_t len,
                              uint8_t *out,
                              size_t cap,
                              int *is_keyframe) {
  if (cap < 5 || len == 0) {
    return 0;
  }
  size_t p = 5;
  int key = 0;
  int has_slice = 0;
  size_t sc_len = 0;
  int start = find_start_code(annexb, len, 0, &sc_len);
  if (start < 0) {
    return 0;
  }

  while (start >= 0) {
    size_t nalu_start = (size_t)start + sc_len;
    size_t next_sc_len = 0;
    int next = find_start_code(annexb, len, nalu_start, &next_sc_len);
    size_t nalu_end = (next >= 0) ? (size_t)next : len;
    if (nalu_end > nalu_start) {
      const uint8_t *nalu = annexb + nalu_start;
      size_t nalu_len = nalu_end - nalu_start;
      uint8_t nalu_type = nalu[0] & 0x1f;
      if (nalu_type == 7 && nalu_len <= PS4_MAX_SPS_LEN) {
        if (nalu_len != st->sps_len || memcmp(st->sps, nalu, nalu_len) != 0) {
          memcpy(st->sps, nalu, nalu_len);
          st->sps_len = nalu_len;
          st->config_dirty = 1;
        }
      } else if (nalu_type == 8 && nalu_len <= PS4_MAX_PPS_LEN) {
        if (nalu_len != st->pps_len || memcmp(st->pps, nalu, nalu_len) != 0) {
          memcpy(st->pps, nalu, nalu_len);
          st->pps_len = nalu_len;
          st->config_dirty = 1;
        }
      } else if (nalu_type != 9) {
        if (nalu_type == 5) {
          key = 1;
        }
        if (nalu_type == 1 || nalu_type == 5) {
          has_slice = 1;
        }
        if (p + 4 + nalu_len > cap) {
          return 0;
        }
        out[p++] = (uint8_t)((nalu_len >> 24) & 0xff);
        out[p++] = (uint8_t)((nalu_len >> 16) & 0xff);
        out[p++] = (uint8_t)((nalu_len >> 8) & 0xff);
        out[p++] = (uint8_t)(nalu_len & 0xff);
        memcpy(out + p, nalu, nalu_len);
        p += nalu_len;
      }
    }
    start = next;
    sc_len = next_sc_len;
  }

  if (!has_slice || p <= 5) {
    return 0;
  }
  out[0] = key ? 0x17 : 0x27;
  out[1] = 0x01;
  out[2] = 0x00;
  out[3] = 0x00;
  out[4] = 0x00;
  if (is_keyframe) {
    *is_keyframe = key;
  }
  return p;
}

static int aac_freq_index(int sample_rate) {
  static const int freqs[13] = {
      96000, 88200, 64000, 48000, 44100, 32000, 24000,
      22050, 16000, 12000, 11025, 8000,  7350,
  };
  for (int i = 0; i < 13; i++) {
    if (freqs[i] == sample_rate) {
      return i;
    }
  }
  return -1;
}

size_t ps4_flv_build_aac_seq_header(int sample_rate, int channels, uint8_t *out, size_t cap) {
  int fidx = aac_freq_index(sample_rate);
  if (cap < 4 || fidx < 0 || channels < 1 || channels > 2) {
    return 0;
  }
  uint16_t asc = (uint16_t)((2 << 11) | (fidx << 7) | (channels << 3));
  out[0] = 0xaf;
  out[1] = 0x00;
  out[2] = (uint8_t)((asc >> 8) & 0xff);
  out[3] = (uint8_t)(asc & 0xff);
  return 4;
}

size_t ps4_flv_build_aac_frame(const uint8_t *aac_raw, size_t len, uint8_t *out, size_t cap) {
  if (cap < 2 + len || len == 0) {
    return 0;
  }
  out[0] = 0xaf;
  out[1] = 0x01;
  memcpy(out + 2, aac_raw, len);
  return 2 + len;
}
