#include "stream_target.h"

#include <string.h>

int ps4_stream_target_supported(const char *url)
{
    if (url == 0) {
        return 0;
    }

    return strncmp(url, "rtmp://", 7) == 0 ||
           strncmp(url, "http://", 7) == 0 ||
           strncmp(url, "https://", 8) == 0;
}
