#include "../src/stream_target.h"

#include <assert.h>

int run_rtmp_tests(void);

int main(void)
{
    assert(ps4_stream_target_supported("rtmp://<ingest-host>/live/<STREAM_KEY>"));
    assert(ps4_stream_target_supported("http://<PS4_IP>:8080/stream"));
    assert(ps4_stream_target_supported("https://<ingest-host>/live"));
    assert(!ps4_stream_target_supported("file:///tmp/stream"));
    assert(!ps4_stream_target_supported(""));
    assert(!ps4_stream_target_supported(0));
    assert(run_rtmp_tests() == 0);
    return 0;
}
