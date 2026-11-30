// Host test for the encoder median filter, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude test/medianFilter/test.cpp src/hardware/medianFilter.cpp -o /tmp/medianFilterTest && /tmp/medianFilterTest

#include <algorithm>
#include <cstdio>
#include <vector>

#include "hardware/medianFilter.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

static std::vector<float> filter(const std::vector<float>& samples)
{
    MedianFilter filter;
    std::vector<float> result;
    for (const auto sample : samples)
    {
        result.push_back(filter.update(sample));
    }
    return result;
}

static void testFirstSamplePassesThrough()
{
    MedianFilter filter;
    CHECK(filter.update(-1.5f) == -1.5f);
}

static void testConstantStaysConstant()
{
    for (const auto value : filter({0.7f, 0.7f, 0.7f, 0.7f, 0.7f}))
    {
        CHECK(value == 0.7f);
    }
}

static void testSingleOutlierIsDropped()
{
    for (const auto value : filter({1, 1, 1, 50, 1, 1, -50, 1, 1}))
    {
        CHECK(value == 1);
    }
    // also right at the start, where the history is filled with the first sample
    for (const auto value : filter({1, 50, 1, 1}))
    {
        CHECK(value == 1);
    }
}

static void testStepIsDelayedByOneSample()
{
    const auto result = filter({10, 10, 10, 20, 20, 20});
    CHECK(result[2] == 10);
    CHECK(result[3] == 10);
    CHECK(result[4] == 20);
    CHECK(result[5] == 20);
}

// The old filter only updated every 5th frame and reused the minimum of the last window.
// The new one has to follow a moving arm every frame, one sample behind and without bias.
static void testRampIsFollowedEverySample()
{
    std::vector<float> ramp;
    for (auto i = 0; i < 100; ++i)
    {
        ramp.push_back(i * 0.01f);
    }
    const auto rising = filter(ramp);
    for (auto i = 1; i < 100; ++i)
    {
        CHECK(rising[i] == ramp[i - 1]);
    }

    std::reverse(ramp.begin(), ramp.end());
    const auto falling = filter(ramp);
    for (auto i = 1; i < 100; ++i)
    {
        CHECK(falling[i] == ramp[i - 1]);
    }
}

static void testMedianOfEveryOrder()
{
    const float values[] = {-3, 2, 7};
    std::vector<int> order = {0, 1, 2};
    do
    {
        MedianFilter filter;
        // fill the history with something else first, so that only the 3 values count
        filter.update(100);
        float result = 0;
        for (const auto index : order)
        {
            result = filter.update(values[index]);
        }
        CHECK(result == 2);
    } while (std::next_permutation(order.begin(), order.end()));
}

static void testResetForgetsHistory()
{
    MedianFilter filter;
    filter.update(5);
    filter.update(5);
    filter.reset();
    CHECK(filter.update(-2) == -2);
    CHECK(filter.update(-2) == -2);
}

int main()
{
    testFirstSamplePassesThrough();
    testConstantStaysConstant();
    testSingleOutlierIsDropped();
    testStepIsDelayedByOneSample();
    testRampIsFollowedEverySample();
    testMedianOfEveryOrder();
    testResetForgetsHistory();

    if (failures == 0)
    {
        printf("All tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
