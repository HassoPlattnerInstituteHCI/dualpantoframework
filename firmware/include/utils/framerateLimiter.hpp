#pragma once

#include <Arduino.h>

class FramerateLimiter
{
private:
    uint64_t m_delta;
    uint64_t m_last;
    FramerateLimiter(uint64_t microseconds);
public:
    // microseconds since boot, 64 bit so it doesn't roll over (micros() does after about 71 minutes)
    static uint64_t now();
    static FramerateLimiter fromFPS(double fps);
    static FramerateLimiter fromSeconds(uint64_t seconds);
    static FramerateLimiter fromMilliseconds(uint64_t milliseconds);
    static FramerateLimiter fromMicroseconds(uint64_t microseconds);
    bool step();
    void reset();
};
