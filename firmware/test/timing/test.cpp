// Host test for the framerate limiter and the loop statistics, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude -Itest/timing -Itest/hapticGraph test/timing/test.cpp src/utils/framerateLimiter.cpp src/utils/loopStatistics.cpp -o /tmp/timingTest && /tmp/timingTest

#include <cstdio>

#include "utils/framerateLimiter.hpp"
#include "utils/loopStatistics.hpp"

int64_t g_fakeTime = 0;

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

// micros() on the ESP32 is 32 bit and rolls over here, after about 71.6 minutes
static const int64_t c_microsRollover = 4294967296LL;

static void testLimiterStepsWithPeriod()
{
    g_fakeTime = 1000;
    auto limiter = FramerateLimiter::fromMilliseconds(10);
    limiter.reset();
    CHECK(!limiter.step());
    g_fakeTime += 9999;
    CHECK(!limiter.step());
    g_fakeTime += 1;
    CHECK(limiter.step());
    CHECK(!limiter.step());
    g_fakeTime += 10000;
    CHECK(limiter.step());
}

static void testLimiterCountsFps()
{
    g_fakeTime = 0;
    auto limiter = FramerateLimiter::fromFPS(60);
    limiter.reset();
    auto steps = 0;
    // one second in steps of 100 us
    for (auto i = 0; i < 10000; ++i)
    {
        g_fakeTime += 100;
        if (limiter.step())
        {
            ++steps;
        }
    }
    CHECK(steps >= 59 && steps <= 60);
}

// The old limiter used micros() and never noticed the rollover, after that step() returned false forever
// and the positions weren't sent to the host anymore.
static void testLimiterKeepsSteppingPastMicrosRollover()
{
    g_fakeTime = c_microsRollover - 50000;
    auto limiter = FramerateLimiter::fromMilliseconds(10);
    limiter.reset();
    auto steps = 0;
    for (auto i = 0; i < 1000; ++i)
    {
        g_fakeTime += 100;
        if (limiter.step())
        {
            ++steps;
        }
    }
    CHECK(steps == 10);
}

static void testStatisticsOfLoops()
{
    LoopStatistics statistics;
    statistics.start(1000);
    statistics.loopEnded(1100);
    statistics.loopEnded(1400);
    statistics.loopEnded(1600);
    const auto result = statistics.take();
    CHECK(result.loops == 3);
    CHECK(result.periodMin == 100);
    CHECK(result.periodAvg == 200);
    CHECK(result.periodMax == 300);
}

static void testTakeStartsNewInterval()
{
    LoopStatistics statistics;
    statistics.start(0);
    statistics.loopEnded(5000);
    statistics.take();
    // the period continues from the last loop, not from the take
    statistics.loopEnded(5050);
    statistics.loopEnded(5100);
    const auto result = statistics.take();
    CHECK(result.loops == 2);
    CHECK(result.periodMin == 50);
    CHECK(result.periodAvg == 50);
    CHECK(result.periodMax == 50);
}

static void testEmptyInterval()
{
    LoopStatistics statistics;
    statistics.start(0);
    const auto result = statistics.take();
    CHECK(result.loops == 0);
    CHECK(result.periodMin == 0);
    CHECK(result.periodAvg == 0);
    CHECK(result.periodMax == 0);
}

static void testStatisticsPastMicrosRollover()
{
    LoopStatistics statistics;
    statistics.start(c_microsRollover - 100);
    statistics.loopEnded(c_microsRollover + 100);
    statistics.loopEnded(c_microsRollover + 400);
    const auto result = statistics.take();
    CHECK(result.loops == 2);
    CHECK(result.periodMin == 200);
    CHECK(result.periodAvg == 250);
    CHECK(result.periodMax == 300);
}

int main()
{
    testLimiterStepsWithPeriod();
    testLimiterCountsFps();
    testLimiterKeepsSteppingPastMicrosRollover();
    testStatisticsOfLoops();
    testTakeStartsNewInterval();
    testEmptyInterval();
    testStatisticsPastMicrosRollover();

    if (failures == 0)
    {
        printf("All tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
