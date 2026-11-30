// Host test for the handle velocity estimate, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude -Itest/hapticGraph test/velocityEstimator/test.cpp src/utils/velocityEstimator.cpp src/utils/vector.cpp -o /tmp/velocityEstimatorTest && /tmp/velocityEstimatorTest

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "utils/velocityEstimator.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

// the 14 bit encoders give about 0.04 mm steps at the handle
static double quantize(double value)
{
    return std::round(value / 0.04) * 0.04;
}

static void testRestIsZero()
{
    VelocityEstimator estimator;
    for (auto i = 0; i < 100; ++i)
    {
        estimator.update(Vector2D(10, -100), 1000 * i);
    }
    CHECK(estimator.velocity().length() == 0);
}

static void testConstantVelocity()
{
    VelocityEstimator estimator;
    // 50 mm/s in x, -20 mm/s in y, 1 kHz
    for (auto i = 0; i < 100; ++i)
    {
        const auto t = i * 0.001;
        estimator.update(Vector2D(50 * t, -100 - 20 * t), 1000 * i);
    }
    CHECK(std::fabs(estimator.velocity().x - 50) < 0.5);
    CHECK(std::fabs(estimator.velocity().y + 20) < 0.5);
}

// the physics loop runs between 0.8 and 3 ms, the result must not depend on it
static void testUnevenLoop()
{
    VelocityEstimator estimator;
    srand(1);
    uint64_t time = 0;
    for (auto i = 0; i < 300; ++i)
    {
        time += 800 + rand() % 2200;
        estimator.update(Vector2D(30 * time * 1e-6, 0), time);
    }
    CHECK(std::fabs(estimator.velocity().x - 30) < 0.5);
}

// encoder steps of a slowly moving handle must not show up as big velocity spikes
static void testQuantizationNoiseIsSmall()
{
    VelocityEstimator estimator;
    auto maxError = 0.0;
    for (auto i = 0; i < 2000; ++i)
    {
        const auto t = i * 0.001;
        const auto v = estimator.update(Vector2D(quantize(5 * t), 0), 1000 * i);
        if (i > 50)
        {
            maxError = std::fmax(maxError, std::fabs(v.x - 5));
        }
    }
    // a single step over one frame would be 40 mm/s
    CHECK(maxError < 6);
}

static void testFollowsStepInVelocityQuickly()
{
    VelocityEstimator estimator;
    auto x = 0.0;
    auto settledAt = -1;
    for (auto i = 0; i < 100; ++i)
    {
        x += (i < 20 ? 0 : 100) * 0.001;
        const auto v = estimator.update(Vector2D(x, 0), 1000 * i);
        if (settledAt < 0 && v.x > 90)
        {
            settledAt = i - 20;
        }
    }
    // within about the window plus a few filter time constants
    CHECK(settledAt >= 0 && settledAt <= 20);
}

static void testInvalidPositionResets()
{
    VelocityEstimator estimator;
    for (auto i = 0; i < 50; ++i)
    {
        estimator.update(Vector2D(i * 0.1, 0), 1000 * i);
    }
    CHECK(estimator.velocity().x > 50);
    estimator.update(Vector2D(NAN, NAN), 50000);
    CHECK(estimator.velocity().length() == 0);
    // starts over without a jump from the last position before the NaN
    const auto v = estimator.update(Vector2D(100, 0), 51000);
    CHECK(v.length() == 0);
}

static void testSameTimeDoesntDivideByZero()
{
    VelocityEstimator estimator;
    estimator.update(Vector2D(0, 0), 1000);
    const auto v = estimator.update(Vector2D(1, 0), 1000);
    CHECK(!std::isnan(v.x) && !std::isinf(v.x));
}

int main()
{
    testRestIsZero();
    testConstantVelocity();
    testUnevenLoop();
    testQuantizationNoiseIsSmall();
    testFollowsStepInVelocityQuickly();
    testInvalidPositionResets();
    testSameTimeDoesntDivideByZero();

    if (failures == 0)
    {
        printf("All tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
