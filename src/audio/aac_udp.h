#ifndef ORBISCAST_AAC_UDP_H
#define ORBISCAST_AAC_UDP_H

#include <stdint.h>

#define ORBISCAST_AUDIO_UDP_PORT 7521
#define ORBISCAST_AUDIO_RATE 48000
#define ORBISCAST_AUDIO_CHANNELS 2

int orbiscast_audio_udp_start(uint16_t port);
void orbiscast_audio_udp_stop(void);

#endif
