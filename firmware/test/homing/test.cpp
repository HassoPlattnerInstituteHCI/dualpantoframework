// Host test for the homing logic, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude -Itest/hapticGraph test/homing/test.cpp src/hardware/homing.cpp src/utils/vector.cpp -o /tmp/homingTest && /tmp/homingTest

#include <cmath>
#include <cstdio>

#include "hardware/homing.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

static const double c_dt = 0.001;
static const Vector2D c_home(0.4, -14.3);

// A device like the real one: pushed straight back from within funnel of the gap (in x) the handle ends in the gap,
// elsewhere at the back edge (y = edgeY) with nothing holding it sideways. In the gap it can move gapWidth sideways.
// Pushes move it at 40 mm/s, moves at 50 mm/s. The firmware sees it shifted by offset (wrong encoders).
struct Device
{
    Vector2D real = Vector2D(-60, -110);
    Vector2D offset = Vector2D(0, 0);
    double funnel = 20;
    double edgeY = -38;
    double gapWidth = 0;
    bool hasGap = true;
    bool inGap = false;
    Vector2D moveTarget = Vector2D(NAN, NAN);
    int pushesSideways = 0;
    double sidewaysTravel = 0; // the furthest a sideways push got outside the gap

    Vector2D seen() const
    {
        return real + offset;
    }

    HandleMove::Status step(Homing& homing)
    {
        if (homing.startMoveNow())
        {
            moveTarget = homing.moveTarget() - offset;
            inGap = false;
        }
        if (homing.action() == Homing::Move && !std::isnan(moveTarget.x))
        {
            const auto toTarget = moveTarget - real;
            const auto step = 50 * c_dt;
            if (toTarget.length() <= step)
            {
                real = moveTarget;
                moveTarget = Vector2D(NAN, NAN);
                return HandleMove::Landed;
            }
            real = real + toTarget * (step / toTarget.length());
            return HandleMove::Running;
        }
        if (homing.action() != Homing::Push)
        {
            return HandleMove::Idle;
        }
        const auto force = homing.pushForce();
        const auto step = 40 * c_dt;
        if (inGap)
        {
            // only the play of the gap
            const auto x = real.x + (force.x > 0 ? step : force.x < 0 ? -step : 0);
            real.x = std::fmax(c_home.x - gapWidth / 2, std::fmin(c_home.x + gapWidth / 2, x));
            return HandleMove::Idle;
        }
        if (force.x == 0)
        {
            // straight back
            if (hasGap && std::fabs(real.x - c_home.x) <= funnel)
            {
                // the funnel leads into the gap
                const auto toGap = c_home - real;
                if (toGap.length() <= step)
                {
                    real = c_home;
                    inGap = true;
                }
                else
                {
                    real = real + toGap * (step / toGap.length());
                }
            }
            else
            {
                real.y = std::fmin(edgeY, real.y + step);
            }
            return HandleMove::Idle;
        }
        // sideways along the edge, nothing holds it
        real.x += force.x > 0 ? step : -step;
        return HandleMove::Idle;
    }
};

static Homing::Status run(Homing& homing, Device& device, double limit = 120)
{
    homing.start();
    auto time = 0.0;
    while (homing.active() && time < limit)
    {
        const auto status = device.step(homing);
        homing.update(c_dt, device.seen(), status);
        time += c_dt;
    }
    return homing.status();
}

static void testFindsTheGapFromAnywhere()
{
    for (auto x = -90; x <= 90; x += 15)
    {
        Homing homing;
        Device device;
        device.real = Vector2D(x, -110);
        const auto status = run(homing, device);
        if (status != Homing::Homed || (homing.measured() - c_home).length() >= 0.1)
        {
            printf("  from x %i: status %i, measured (%.2f, %.2f)\n", x, status, homing.measured().x, homing.measured().y);
        }
        CHECK(status == Homing::Homed);
        CHECK((homing.measured() - c_home).length() < 0.1);
    }
}

static void testInTheFunnelNeedsNoSteps()
{
    Homing homing;
    Device device;
    device.real = Vector2D(10, -80);
    CHECK(run(homing, device) == Homing::Homed);
    CHECK(homing.attempts() == 1);
}

static void testAlreadyInTheGap()
{
    Homing homing;
    Device device;
    device.real = c_home;
    device.inGap = true;
    CHECK(run(homing, device, 5) == Homing::Homed);
    CHECK((homing.measured() - c_home).length() < 0.1);
}

// the firmware doesn't know where the handle is: only the steps are relative, it still finds the gap
static void testWorksWithWrongEncoders()
{
    Homing homing;
    Device device;
    device.real = Vector2D(55, -100);
    device.offset = Vector2D(-30, 25);
    CHECK(run(homing, device) == Homing::Homed);
    CHECK((homing.measured() - (c_home + device.offset)).length() < 0.1);
}

static void testFindsTheMiddleOfAWideGap()
{
    Homing homing;
    Device device;
    device.real = Vector2D(5, -60);
    device.gapWidth = 2;
    CHECK(run(homing, device) == Homing::Homed);
    CHECK(std::fabs(homing.leftX() - (c_home.x - 1)) < 0.1);
    CHECK(std::fabs(homing.rightX() - (c_home.x + 1)) < 0.1);
    CHECK((homing.measured() - c_home).length() < 0.1);
}

static void testStepsAlternateAndGrow()
{
    Homing homing;
    Device device;
    device.hasGap = false;
    device.real = Vector2D(0, -100);
    homing.start();
    double targets[Homing::c_stepCount];
    auto count = 0;
    auto originX = NAN;
    for (auto i = 0; i < 400000 && homing.active(); ++i)
    {
        if (homing.action() == Homing::Move && count < Homing::c_stepCount)
        {
            const auto target = homing.moveTarget().x;
            if (count == 0 || targets[count - 1] != target)
            {
                targets[count++] = target;
            }
        }
        if (std::isnan(originX) && homing.action() == Homing::Push && homing.pushForce().x < 0)
        {
            originX = device.seen().x;
        }
        const auto status = device.step(homing);
        homing.update(c_dt, device.seen(), status);
    }
    CHECK(count == Homing::c_stepCount);
    for (auto i = 0; i < count; ++i)
    {
        CHECK(std::fabs(targets[i] - (originX + Homing::c_steps[i])) < 0.5);
    }
    // without a gap it gives up after the last step
    CHECK(homing.status() == Homing::Failed);
}

// outside the gap a sideways check goes no further than the play of the gap
static void testCheckDoesntRunAway()
{
    Homing homing;
    homing.start();
    auto position = Vector2D(-60, -38);
    // the push back ends at the edge
    for (auto i = 0; i < 3000 && homing.pushForce().x == 0; ++i)
    {
        homing.update(c_dt, position);
    }
    CHECK(homing.pushForce().x < 0);
    const auto start = position;
    for (auto i = 0; i < 3000 && homing.action() == Homing::Push; ++i)
    {
        position.x -= 0.04;
        homing.update(c_dt, position);
    }
    CHECK(homing.action() == Homing::Move);
    CHECK((position - start).length() < Homing::c_gapPlay + 0.1);
    // lifts off forward and goes sideways
    CHECK(homing.moveTarget().y < position.y - Homing::c_liftDistance + 1);
}

// near the ridges the handle only crawls back, that isn't where it stops
static void testCrawlingBackIsntStuck()
{
    Homing homing;
    homing.start();
    auto position = Vector2D(20, -40);
    for (auto i = 0; i < 3000; ++i)
    {
        position.y += 0.0005;
        homing.update(c_dt, position);
    }
    CHECK(homing.active());
    CHECK(homing.pushForce().x == 0);
}

static void testCrawlingSidewaysAtARidgeIsStuck()
{
    Homing homing;
    homing.start();
    auto position = Vector2D(100, -77);
    auto time = 0.0;
    while (homing.pushForce().x == 0 && time < 5)
    {
        position.x += 0.001; // 1 mm/s sideways, but not further back
        homing.update(c_dt, position);
        time += c_dt;
    }
    CHECK(time < 2.5);
    CHECK(homing.pushForce().x != 0);
}

static void testCancel()
{
    Homing homing;
    homing.start();
    homing.cancel();
    CHECK(!homing.active());
    CHECK(homing.action() == Homing::Release);
}

int main()
{
    testFindsTheGapFromAnywhere();
    testInTheFunnelNeedsNoSteps();
    testAlreadyInTheGap();
    testWorksWithWrongEncoders();
    testFindsTheMiddleOfAWideGap();
    testStepsAlternateAndGrow();
    testCheckDoesntRunAway();
    testCrawlingBackIsntStuck();
    testCrawlingSidewaysAtARidgeIsStuck();
    testCancel();

    if (failures == 0)
    {
        printf("All tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
