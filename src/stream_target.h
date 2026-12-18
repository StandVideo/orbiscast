#ifndef PS4_STREAM_TARGET_H
#define PS4_STREAM_TARGET_H

#include <stddef.h>

int ps4_stream_target_supported(const char *url);
int ps4_json_validate_object(const char *src, size_t len);

#endif
