// Host test for the contact calibration logic, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude -Itest/hapticGraph test/contactTuner/test.cpp src/physics/contactTuner.cpp src/utils/vector.cpp -o /tmp/contactTunerTest && /tmp/contactTunerTest

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "physics/contactTuner.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

static const double c_dt = 0.001;

// A handle like the ones on the device: above its stiffness limit it holds still at first, but once kicked it
// keeps shaking at 30 Hz. Below the limit it follows the point it is held at, with some encoder noise.
struct Handle
{
    Handle(double stiffnessLimit, bool shakesAtRest = false) : limit(stiffnessLimit), shakeAtRest(shakesAtRest) {}
    double limit;
    bool shakeAtRest; // above the limit it shakes even without a kick
    Vector2D position = Vector2D(10, -100);
    bool shaking = false;
    double time = 0;

    void step(const ContactTuner& tuner)
    {
        time += c_dt;
        const auto noise = Vector2D((rand() % 100 - 50) * 0.001, (rand() % 100 - 50) * 0.001);
        if (!tuner.holding())
        {
            // released: calms down and stays where it is
            shaking = false;
            return;
        }
        const auto target = tuner.anchor();
        const auto tooStiff = tuner.gains().stiffness > limit;
        const auto kicked = target != lastTarget;
        lastTarget = target;
        if (tooStiff && (kicked || shakeAtRest))
        {
            shaking = true;
        }
        if (shaking)
        {
            position = target + Vector2D(3 * std::sin(2 * M_PI * 30 * time), 0);
            return;
        }
        // settles within some 20 ms
        position = position + (target - position) * (c_dt / 0.02) + noise * 0.1;
    }

    Vector2D measured() const
    {
        const auto noise = Vector2D((rand() % 100 - 50) * 0.002, (rand() % 100 - 50) * 0.002);
        return position + noise;
    }

    Vector2D lastTarget = Vector2D(NAN, NAN);
};

static double run(ContactTuner& tuner, Handle& handle, double maxTime = 120)
{
    tuner.start();
    auto time = 0.0;
    while (tuner.active() && time < maxTime)
    {
        tuner.update(c_dt, handle.measured());
        handle.step(tuner);
        time += c_dt;
    }
    return time;
}

static void testFindsLevelBelowTheLimitWithMargin()
{
    srand(1);
    ContactTuner tuner;
    // levels 0.4, 0.32, 0.256, 0.2048, 0.1638, 0.131, ... The handle is fine up to 0.17
    Handle handle{0.17};
    run(tuner, handle);
    CHECK(tuner.status() == ContactTuner::Finished);
    // 0.1638 passes, one level softer is the result
    CHECK(std::fabs(tuner.result().stiffness - ContactTuner::levelGains(5).stiffness) < 1e-9);
    CHECK(std::fabs(tuner.result().damping - tuner.result().stiffness * ContactTuner::c_dampingTime) < 1e-12);
    CHECK(tuner.trials() == 6);
}

// above the limit the handle holds still until kicked, the kicks have to catch that
static void testKicksCatchAHandleThatOnlyLooksStable()
{
    srand(2);
    ContactTuner tuner;
    Handle handle{0.1};
    run(tuner, handle);
    CHECK(tuner.status() == ContactTuner::Finished);
    CHECK(tuner.result().stiffness <= 0.1);
}

static void testStableHandleGetsTheSecondLevel()
{
    srand(3);
    ContactTuner tuner;
    Handle handle{10};
    run(tuner, handle);
    CHECK(tuner.status() == ContactTuner::Finished);
    CHECK(std::fabs(tuner.result().stiffness - ContactTuner::levelGains(1).stiffness) < 1e-9);
    CHECK(tuner.trials() == 2);
}

static void testSoftestLevelWithoutMargin()
{
    srand(4);
    ContactTuner tuner;
    // only the softest level is below the limit
    Handle handle{ContactTuner::levelGains(ContactTuner::c_levelCount - 1).stiffness * 1.01};
    run(tuner, handle);
    CHECK(tuner.status() == ContactTuner::Finished);
    CHECK(std::fabs(tuner.result().stiffness - ContactTuner::levelGains(ContactTuner::c_levelCount - 1).stiffness) < 1e-9);
}

static void testFailsIfNothingIsStable()
{
    srand(5);
    ContactTuner tuner;
    Handle handle{0, true};
    const auto time = run(tuner, handle);
    CHECK(tuner.status() == ContactTuner::Failed);
    CHECK(tuner.trials() == ContactTuner::c_levelCount);
    // a shaking level ends early instead of running through all kicks
    CHECK(time < ContactTuner::c_levelCount * 1.2);
}

static void testShakingLevelEndsEarly()
{
    srand(6);
    ContactTuner tuner;
    Handle handle{0, true};
    tuner.start();
    auto time = 0.0;
    while (tuner.trials() == 0 && time < 10)
    {
        tuner.update(c_dt, handle.measured());
        handle.step(tuner);
        time += c_dt;
    }
    // rest 0.3 s plus the settle window, not the whole level of about 2 s
    CHECK(time < 0.9);
    CHECK(tuner.lastSpread() > 0.25);
}

static void testReleasesBetweenLevelsAndKicks()
{
    srand(7);
    ContactTuner tuner;
    Handle handle{10};
    tuner.start();
    auto released = false;
    auto kickedX = false;
    auto kickedY = false;
    Vector2D anchor(NAN, NAN);
    for (auto i = 0; i < 3000 && tuner.active(); ++i)
    {
        tuner.update(c_dt, handle.measured());
        handle.step(tuner);
        if (!tuner.holding())
        {
            released = true;
            continue;
        }
        if (std::isnan(anchor.x))
        {
            anchor = tuner.anchor();
        }
        const auto offset = tuner.anchor() - anchor;
        kickedX |= std::fabs(offset.x - 2) < 1e-9 && offset.y == 0;
        kickedY |= std::fabs(offset.y - 2) < 1e-9 && offset.x == 0;
    }
    CHECK(released);
    CHECK(kickedX);
    CHECK(kickedY);
}

static void testCancel()
{
    ContactTuner tuner;
    tuner.start();
    tuner.update(c_dt, Vector2D(0, -100));
    tuner.cancel();
    CHECK(!tuner.active());
    CHECK(!tuner.holding());
    CHECK(tuner.status() == ContactTuner::Idle);
}

static void testInvalidPositionsAreSkipped()
{
    ContactTuner tuner;
    tuner.start();
    for (auto i = 0; i < 1000; ++i)
    {
        tuner.update(c_dt, Vector2D(NAN, NAN));
    }
    // no time passed for the tuner, still resting
    CHECK(tuner.active());
    CHECK(!tuner.holding());
}

int main()
{
    testFindsLevelBelowTheLimitWithMargin();
    testKicksCatchAHandleThatOnlyLooksStable();
    testStableHandleGetsTheSecondLevel();
    testSoftestLevelWithoutMargin();
    testFailsIfNothingIsStable();
    testShakingLevelEndsEarly();
    testReleasesBetweenLevelsAndKicks();
    testCancel();
    testInvalidPositionsAreSkipped();

    if (failures == 0)
    {
        printf("All tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
