// Stand-in for the ESP timer, so that the tests control the time.
#pragma once

#include <cstdint>

extern int64_t g_fakeTime;

inline int64_t esp_timer_get_time()
{
    return g_fakeTime;
}
