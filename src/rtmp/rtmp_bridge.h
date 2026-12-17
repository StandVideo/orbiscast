#ifndef PS4_STREAM_RTMP_BRIDGE_H
#define PS4_STREAM_RTMP_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

int ps4_rtmp_bridge_set_config(const char *url);
int ps4_rtmp_bridge_has_config(void);
int ps4_rtmp_bridge_start(const char *url, int width, int height, int fps, int audio_rate, int audio_channels);
void ps4_rtmp_bridge_set_sps_pps(const uint8_t *sps, size_t sps_len, const uint8_t *pps, size_t pps_len);
void ps4_rtmp_bridge_stop(void);
void ps4_rtmp_bridge_feed_video(const uint8_t *annexb, size_t len, uint32_t pts90k, int is_key);
void ps4_rtmp_bridge_feed_aac(const uint8_t *aac_raw, size_t len, uint32_t ts_ms);
void ps4_rtmp_bridge_set_standby(int standby);
int ps4_rtmp_bridge_is_standby(void);
void ps4_rtmp_bridge_notify(const char *msg);
int ps4_rtmp_bridge_is_active(void);
size_t ps4_rtmp_bridge_status_json(char *out, size_t cap);

#endif
