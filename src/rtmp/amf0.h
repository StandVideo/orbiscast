#ifndef PS4_STREAM_AMF0_H
#define PS4_STREAM_AMF0_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint8_t *buf;
  size_t cap;
  size_t len;
  int overflow;
} ps4_amf0_buf_t;

void ps4_amf0_init(ps4_amf0_buf_t *b, uint8_t *buf, size_t cap);
void ps4_amf0_put_number(ps4_amf0_buf_t *b, double val);
void ps4_amf0_put_bool(ps4_amf0_buf_t *b, int val);
void ps4_amf0_put_string(ps4_amf0_buf_t *b, const char *s);
void ps4_amf0_put_null(ps4_amf0_buf_t *b);
void ps4_amf0_put_object_start(ps4_amf0_buf_t *b);
void ps4_amf0_put_ecma_array_start(ps4_amf0_buf_t *b, uint32_t count);
void ps4_amf0_put_prop_key(ps4_amf0_buf_t *b, const char *key);
void ps4_amf0_put_object_end(ps4_amf0_buf_t *b);

#endif
