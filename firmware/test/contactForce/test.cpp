// Host test for the wall and freeze forces, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude -Itest/hapticGraph test/contactForce/test.cpp src/physics/contactForce.cpp src/utils/vector.cpp -o /tmp/contactForceTest && /tmp/contactForceTest

#include <cmath>
#include <cstdio>

#include "physics/contactForce.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

static bool near(double a, double b)
{
    return std::fabs(a - b) < 1e-9;
}

static const double k = 0.375;
static const double d = 0.004;
// wall surface at y = -100, the handle comes from above (y > -100) and goes into it
static const Vector2D anchor(0, -100);

static void testWallSpringAtRest()
{
    const auto force = ContactForce::wall(anchor, Vector2D(0, -102), Vector2D(0, 0), k, d);
    CHECK(near(force.x, 0));
    CHECK(near(force.y, 2 * k));
}

static void testWallDampsMovingIn()
{
    // moving further in at 100 mm/s: more force out
    const auto force = ContactForce::wall(anchor, Vector2D(0, -102), Vector2D(0, -100), k, d);
    CHECK(near(force.y, 2 * k + 100 * d));
}

static void testWallDampsMovingOut()
{
    // moving out at 50 mm/s: less force, the spring doesn't give all its energy back
    const auto force = ContactForce::wall(anchor, Vector2D(0, -102), Vector2D(0, 50), k, d);
    CHECK(near(force.y, 2 * k - 50 * d));
}

static void testWallNeverPullsIn()
{
    // moving out fast with little depth: the damper would pull the handle into the wall
    const auto force = ContactForce::wall(anchor, Vector2D(0, -100.1), Vector2D(0, 500), k, d);
    CHECK(near(force.length(), 0));
}

static void testWallDoesntDampSliding()
{
    // sliding along the wall doesn't change the force and doesn't push sideways
    const auto still = ContactForce::wall(anchor, Vector2D(0, -102), Vector2D(0, 0), k, d);
    const auto sliding = ContactForce::wall(anchor, Vector2D(0, -102), Vector2D(200, 0), k, d);
    CHECK(near(still.x, sliding.x) && near(still.y, sliding.y));
}

static void testWallWithoutDepth()
{
    const auto force = ContactForce::wall(anchor, anchor, Vector2D(0, -100), k, d);
    CHECK(near(force.length(), 0));
    const auto invalid = ContactForce::wall(anchor, Vector2D(NAN, NAN), Vector2D(0, 0), k, d);
    CHECK(!std::isnan(invalid.x) && !std::isnan(invalid.y));
}

static void testHoldDampsAnyDirection()
{
    const auto force = ContactForce::hold(Vector2D(0, 0), Vector2D(1, 0), Vector2D(0, 100), k, d);
    CHECK(near(force.x, -k));
    CHECK(near(force.y, -100 * d));
}

// A handle of some mass bouncing on the wall in a loop with delay: with damping the bouncing has to die out,
// and the damped wall has to lose energy on every bounce.
static double simulateBounces(double damping, double mass, int delayFrames)
{
    const auto dt = 0.001;
    auto y = -100.0;
    auto v = -100.0; // hits the wall at 100 mm/s
    Vector2D history[16];
    for (auto& h : history)
    {
        h = Vector2D(y, v);
    }
    auto maxLateDepth = 0.0;
    for (auto i = 0; i < 3000; ++i)
    {
        const auto& seen = history[(i + 16 - delayFrames) % 16];
        const auto force = ContactForce::wall(anchor, Vector2D(0, seen.x), Vector2D(0, seen.y), k, damping);
        v += force.y / mass * dt;
        y += v * dt;
        history[i % 16] = Vector2D(y, v);
        if (i > 2000)
        {
            maxLateDepth = std::fmax(maxLateDepth, -100 - y);
        }
    }
    return maxLateDepth;
}

static void testDampingStopsBouncingWithDelay()
{
    // a light handle without a hand, the loop seeing the handle 3 frames late
    const auto mass = 0.0005;
    CHECK(simulateBounces(0.004, mass, 3) < 0.05);
    // without damping it keeps bouncing, otherwise this test wouldn't show anything
    CHECK(simulateBounces(0, mass, 3) > 0.5);
}

static void testSpringIsCapped()
{
    // 10 mm in, capped at 1.5 mm: the same force as at 1.5 mm, and damping is still added on top
    const auto deep = ContactForce::wall(anchor, Vector2D(0, -110), Vector2D(0, 0), k, d, 1.5);
    CHECK(near(deep.y, 1.5 * k));
    const auto moving = ContactForce::wall(anchor, Vector2D(0, -110), Vector2D(0, -100), k, d, 1.5);
    CHECK(near(moving.y, 1.5 * k + 100 * d));
    const auto hold = ContactForce::hold(Vector2D(0, 0), Vector2D(30, 40), Vector2D(0, 0), k, d, 1.5);
    CHECK(near(hold.length(), 1.5 * k));
    CHECK(hold.x < 0 && hold.y < 0);
}

static void testSpringEnergy()
{
    CHECK(near(ContactForce::springEnergy(2, k), 0.5 * k * 4));
    // beyond the cap the force is constant, the energy grows linearly
    CHECK(near(ContactForce::springEnergy(3, k, 1.5), 0.5 * k * 1.5 * 1.5 + k * 1.5 * 1.5));
    CHECK(ContactForce::springEnergy(-1, k) == 0);
}

static void testPushOnly()
{
    const Vector2D out(0, 1);
    // a pull into the wall loses its part across the wall, sliding along it stays
    const auto pulled = ContactForce::pushOnly(Vector2D(0.3, -0.5), out);
    CHECK(near(pulled.x, 0.3) && near(pulled.y, 0));
    const auto pushed = ContactForce::pushOnly(Vector2D(0.3, 0.5), out);
    CHECK(near(pushed.x, 0.3) && near(pushed.y, 0.5));
}

int main()
{
    testSpringIsCapped();
    testSpringEnergy();
    testPushOnly();
    testWallSpringAtRest();
    testWallDampsMovingIn();
    testWallDampsMovingOut();
    testWallNeverPullsIn();
    testWallDoesntDampSliding();
    testWallWithoutDepth();
    testHoldDampsAnyDirection();
    testDampingStopsBouncingWithDelay();

    if (failures == 0)
    {
        printf("All tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
