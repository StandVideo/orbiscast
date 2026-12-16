#include "amf0.h"

#include <string.h>

static void put_bytes(ps4_amf0_buf_t *b, const void *src, size_t n) {
  if (b->overflow || b->len + n > b->cap) {
    b->overflow = 1;
    return;
  }
  memcpy(b->buf + b->len, src, n);
  b->len += n;
}

static void put_u8(ps4_amf0_buf_t *b, uint8_t v) {
  put_bytes(b, &v, 1);
}

static void put_u16_be(ps4_amf0_buf_t *b, uint16_t v) {
  uint8_t out[2] = {(uint8_t)(v >> 8), (uint8_t)(v & 0xff)};
  put_bytes(b, out, 2);
}

static void put_u32_be(ps4_amf0_buf_t *b, uint32_t v) {
  uint8_t out[4] = {
      (uint8_t)((v >> 24) & 0xff),
      (uint8_t)((v >> 16) & 0xff),
      (uint8_t)((v >> 8) & 0xff),
      (uint8_t)(v & 0xff),
  };
  put_bytes(b, out, 4);
}

void ps4_amf0_init(ps4_amf0_buf_t *b, uint8_t *buf, size_t cap) {
  b->buf = buf;
  b->cap = cap;
  b->len = 0;
  b->overflow = 0;
}

void ps4_amf0_put_number(ps4_amf0_buf_t *b, double val) {
  uint64_t bits = 0;
  uint8_t out[8];
  memcpy(&bits, &val, sizeof(bits));
  put_u8(b, 0x00);
  for (int i = 7; i >= 0; i--) {
    out[7 - i] = (uint8_t)((bits >> (i * 8)) & 0xff);
  }
  put_bytes(b, out, 8);
}

void ps4_amf0_put_bool(ps4_amf0_buf_t *b, int val) {
  put_u8(b, 0x01);
  put_u8(b, val ? 1 : 0);
}

void ps4_amf0_put_string(ps4_amf0_buf_t *b, const char *s) {
  size_t n = strlen(s);
  if (n > 0xffff) {
    b->overflow = 1;
    return;
  }
  put_u8(b, 0x02);
  put_u16_be(b, (uint16_t)n);
  put_bytes(b, s, n);
}

void ps4_amf0_put_null(ps4_amf0_buf_t *b) {
  put_u8(b, 0x05);
}

void ps4_amf0_put_object_start(ps4_amf0_buf_t *b) {
  put_u8(b, 0x03);
}

void ps4_amf0_put_ecma_array_start(ps4_amf0_buf_t *b, uint32_t count) {
  put_u8(b, 0x08);
  put_u32_be(b, count);
}

void ps4_amf0_put_prop_key(ps4_amf0_buf_t *b, const char *key) {
  size_t n = strlen(key);
  if (n > 0xffff) {
    b->overflow = 1;
    return;
  }
  put_u16_be(b, (uint16_t)n);
  put_bytes(b, key, n);
}

void ps4_amf0_put_object_end(ps4_amf0_buf_t *b) {
  uint8_t end[3] = {0x00, 0x00, 0x09};
  put_bytes(b, end, 3);
}
