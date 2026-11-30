#pragma once

#include <cstdint>

// Collects the duration of the loops of a task, in microseconds, over one interval.
class LoopStatistics
{
public:
    struct Result
    {
        uint32_t loops;
        uint32_t periodMin;
        uint32_t periodAvg;
        uint32_t periodMax;
    };
private:
    uint64_t m_lastLoopTime = 0;
    uint64_t m_periodSum = 0;
    uint32_t m_loops = 0;
    uint32_t m_periodMin = UINT32_MAX;
    uint32_t m_periodMax = 0;
public:
    // the time the first loop starts at
    void start(uint64_t now);
    // called at the end of every loop
    void loopEnded(uint64_t now);
    // returns the statistics of the loops since the last call and starts a new interval
    Result take();
};
