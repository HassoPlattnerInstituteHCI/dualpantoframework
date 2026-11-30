// Host test for the passivity controller, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude -Itest/hapticGraph test/passivityController/test.cpp src/physics/passivityController.cpp src/physics/contactForce.cpp src/utils/vector.cpp -o /tmp/passivityTest && /tmp/passivityTest

#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "physics/contactForce.hpp"
#include "physics/passivityController.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

static const double k = 0.375;
static const double dt = 0.001;

// A handle frozen at 0 (spring towards it), with mass, a bit of friction, and a loop that sees the handle
// delayFrames late, which is what makes the spring oscillate. Returns the peak to peak motion in the last second.
// The simulation checks the mechanism, with a larger maximum than the device default: it has no motor and
// structure dynamics, on the device more added damping made a handle shake at 30 Hz.
static double simulateHold(double damping, bool passivity, double mass, int delayFrames, double friction)
{
    PassivityController controller(delayFrames);
    controller.setMaxDamping(0.02);
    auto x = 1.0; // starts 1 mm off
    auto v = 0.0;
    double xs[32];
    double vs[32];
    for (auto i = 0; i < 32; ++i)
    {
        xs[i] = x;
        vs[i] = v;
    }
    auto low = 1e9;
    auto high = -1e9;
    for (auto i = 0; i < 4000; ++i)
    {
        const auto seenX = xs[(i + 32 - delayFrames) % 32];
        const auto seenV = vs[(i + 32 - delayFrames) % 32];
        auto force = ContactForce::hold(Vector2D(0, 0), Vector2D(seenX, 0), Vector2D(seenV, 0), k, damping);
        if (passivity)
        {
            force = controller.update(force, Vector2D(seenX, 0), Vector2D(seenV, 0), 0.5 * k * seenX * seenX, dt);
        }
        // the motors can't do more than this
        const auto f = std::fmax(-1.0, std::fmin(1.0, force.x));
        v += (f - friction * v) / mass * dt;
        x += v * dt;
        xs[i % 32] = x;
        vs[i % 32] = v;
        if (i >= 3000)
        {
            low = std::fmin(low, x);
            high = std::fmax(high, x);
        }
    }
    return high - low;
}

static void testSlowSpringIsHardlyTouched()
{
    // A spring moved slowly back and forth without delay. Holding the force for a frame makes even this spring
    // give back a tiny bit too much (k / 2 * dx^2 per frame), so a little damping is right, but it has to stay
    // small against the spring force of up to 0.75.
    PassivityController controller(0);
    auto maxAddedForce = 0.0;
    for (auto i = 0; i < 1000; ++i)
    {
        const auto t = i * dt;
        // the handle moves slowly back and forth around the anchor at 0, the force follows without delay
        const auto x = 2 * std::sin(t * 3);
        const auto v = 6 * std::cos(t * 3);
        controller.update(Vector2D(-k * x, 0), Vector2D(x, 0), Vector2D(v, 0), 0.5 * k * x * x, dt);
        maxAddedForce = std::fmax(maxAddedForce, controller.addedDamping() * std::fabs(v));
    }
    CHECK(maxAddedForce < 0.01);
}

static void testDelayedSpringOscillatesWithoutIt()
{
    // light free handle, 3 frames delay: the plain spring keeps oscillating, which is what we see on the device
    CHECK(simulateHold(0, false, 0.0002, 3, 0.0001) > 1);
}

static void testPassivityStopsIt()
{
    CHECK(simulateHold(0, true, 0.0002, 3, 0.0001) < 0.2);
}

// The same controller has to work for a light free handle and for a heavy one with a hand on it,
// that's the point of it. A fixed damping tuned for one of them doesn't do this.
static void testPassivityWorksForDifferentHandles()
{
    for (const auto mass : {0.0001, 0.0002, 0.0005, 0.002})
    {
        for (const auto delay : {1, 3, 6})
        {
            const auto motion = simulateHold(0, true, mass, delay, 0.0001);
            if (!(motion < 0.5))
            {
                printf("  mass %.4f delay %i: %.3f mm\n", mass, delay, motion);
            }
            CHECK(motion < 0.5);
        }
    }
}

static void testResetClearsTheBalance()
{
    PassivityController controller(0);
    // the handle pushes against the force for a while: a lot of energy taken in
    for (auto i = 0; i < 10; ++i)
    {
        controller.update(Vector2D(-1, 0), Vector2D(i * 0.1, 0), Vector2D(100, 0), 0, dt);
    }
    controller.reset();
    // after the reset nothing is saved up: the force pushing along the motion gets damped
    controller.update(Vector2D(1, 0), Vector2D(0, 0), Vector2D(100, 0), 0, dt);
    const auto force = controller.update(Vector2D(1, 0), Vector2D(0.1, 0), Vector2D(100, 0), 0, dt);
    CHECK(controller.addedDamping() > 0);
    CHECK(force.x < 1);
}

static void testInvalidInputIsPassedThrough()
{
    PassivityController controller;
    const auto force = controller.update(Vector2D(1, 0), Vector2D(0, 0), Vector2D(NAN, 0), 0, dt);
    CHECK(force.x == 1);
}

static void testMaxDampingZeroSwitchesItOff()
{
    PassivityController controller(0);
    controller.setMaxDamping(0);
    controller.update(Vector2D(1, 0), Vector2D(0, 0), Vector2D(100, 0), 0, dt);
    const auto force = controller.update(Vector2D(1, 0), Vector2D(0.1, 0), Vector2D(100, 0), 0, dt);
    CHECK(controller.addedDamping() == 0);
    CHECK(force.x == 1);
    // negative goes back to the default
    controller.setMaxDamping(-1);
    controller.update(Vector2D(1, 0), Vector2D(0.2, 0), Vector2D(100, 0), 0, dt);
    CHECK(controller.addedDamping() > 0);
}

int main()
{
    testMaxDampingZeroSwitchesItOff();
    testSlowSpringIsHardlyTouched();
    testDelayedSpringOscillatesWithoutIt();
    testPassivityStopsIt();
    testPassivityWorksForDifferentHandles();
    testResetClearsTheBalance();
    testInvalidInputIsPassedThrough();

    if (failures == 0)
    {
        printf("All tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
