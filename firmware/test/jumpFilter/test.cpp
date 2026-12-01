// Host test for the jump filter of the arm encoders. Run from the firmware directory:
// g++ -std=c++11 -Iinclude test/jumpFilter/test.cpp src/hardware/jumpFilter.cpp -o /tmp/jumpFilterTest && /tmp/jumpFilterTest

#include <cmath>
#include <cstdio>

#include "hardware/jumpFilter.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

static bool near(float a, float b)
{
    return std::fabs(a - b) < 1e-5f;
}

int main()
{
    {
        // follows normal movement
        JumpFilter filter;
        for (auto i = 0; i < 100; ++i)
        {
            const auto angle = -1.0f + 0.01f * i;
            CHECK(near(filter.update(angle), angle));
        }
        CHECK(filter.consumeRejected() == 0);
    }
    {
        // drops a run of two corrupted readings
        JumpFilter filter;
        filter.update(-1.0f);
        CHECK(near(filter.update(2.0f), -1.0f));
        CHECK(near(filter.update(2.0f), -1.0f));
        CHECK(near(filter.update(-1.01f), -1.01f));
        CHECK(filter.consumeRejected() == 2);
        CHECK(filter.consumeRejected() == 0);
    }
    {
        // drops scattered garbage, that doesn't agree with itself
        JumpFilter filter;
        filter.update(-1.0f);
        CHECK(near(filter.update(1.0f), -1.0f));
        CHECK(near(filter.update(-3.0f), -1.0f));
        CHECK(near(filter.update(0.3f), -1.0f));
        CHECK(near(filter.update(-1.0f), -1.0f));
    }
    {
        // a wrong value that stays the same for a few frames is dropped
        JumpFilter filter;
        filter.update(-1.0f);
        for (auto i = 0; i < 10; ++i)
        {
            CHECK(near(filter.update(1.5f), -1.0f));
        }
        CHECK(near(filter.lastRejected(), 1.5f));
        CHECK(near(filter.lastRejectedAgainst(), -1.0f));
        CHECK(near(filter.update(-1.0f), -1.0f));
    }
    {
        // takes a real jump once c_confirmCount readings agree
        JumpFilter filter;
        filter.update(-1.0f);
        for (auto i = 1; i < JumpFilter::c_confirmCount; ++i)
        {
            CHECK(near(filter.update(0.5f + 0.001f * i), -1.0f));
        }
        CHECK(near(filter.update(0.52f), 0.52f));
        CHECK(near(filter.update(0.53f), 0.53f));
    }
    {
        // after a reset it takes the next reading as it is
        JumpFilter filter;
        filter.update(-1.0f);
        filter.reset();
        CHECK(near(filter.update(2.0f), 2.0f));
    }
    {
        // across the wrap of the angle range
        JumpFilter filter;
        const auto pi = (float)M_PI;
        filter.update(pi / 2 - 0.01f);
        CHECK(near(filter.update(-3 * pi / 2 + 0.01f), -3 * pi / 2 + 0.01f));
        CHECK(filter.consumeRejected() == 0);
    }
    if (failures == 0)
    {
        printf("All jump filter tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
