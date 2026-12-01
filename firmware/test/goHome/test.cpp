// Host test for the way home, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude -Itest/hapticGraph test/goHome/test.cpp src/hardware/goHome.cpp src/utils/vector.cpp -o /tmp/goHomeTest && /tmp/goHomeTest

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "hardware/goHome.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

static const double c_dt = 0.001;
static const Vector2D c_home(0.4, -14.3);

// moves at 50 mm/s and lands, pushes move the handle back at 40 mm/s until stopY (the back of the gap), and to the
// middle in the funnel
struct Device
{
    Vector2D position = Vector2D(-60, -110);
    double stopY = c_home.y;
    Vector2D moveTarget = Vector2D(NAN, NAN);
    HandleMove::Status moveEnd = HandleMove::Landed; // how the approach ends
    Vector2D moveEndsAt = Vector2D(NAN, NAN); // where it ends, if not at the target

    HandleMove::Status step(GoHome& goHome)
    {
        if (goHome.startMoveNow())
        {
            moveTarget = goHome.approachTarget();
        }
        auto status = HandleMove::Idle;
        if (goHome.phase() == GoHome::Approach && !std::isnan(moveTarget.x))
        {
            const auto end = std::isnan(moveEndsAt.x) ? moveTarget : moveEndsAt;
            const auto toTarget = end - position;
            const auto stepLength = 50 * c_dt;
            if (toTarget.length() <= stepLength)
            {
                position = end;
                moveTarget = Vector2D(NAN, NAN);
                status = moveEnd;
            }
            else
            {
                position = position + toTarget * (stepLength / toTarget.length());
                status = HandleMove::Running;
            }
        }
        else if (goHome.phase() == GoHome::Push)
        {
            CHECK(goHome.pushForce().y > 0);
            position.y = std::min(stopY, position.y + 40 * c_dt);
            // the funnel in front of the gap centers the handle on the way in
            const auto toCenter = c_home.x - position.x;
            if (std::fabs(toCenter) <= GoHome::c_funnelHalfWidth)
            {
                position.x += std::max(-20 * c_dt, std::min(20 * c_dt, toCenter));
            }
        }
        return status;
    }
};

static GoHome::Result run(Device& device, double& time)
{
    GoHome goHome;
    goHome.start(c_home);
    time = 0;
    while (goHome.active() && time < 30)
    {
        const auto status = device.step(goHome);
        goHome.update(c_dt, device.position, status);
        time += c_dt;
    }
    CHECK(!goHome.active());
    return goHome.result();
}

int main()
{
    double time;
    {
        // from anywhere: approach in front of the gap, then pushed in
        Device device;
        CHECK(run(device, time) == GoHome::Arrived);
        CHECK((device.position - c_home).length() < 0.5);
        CHECK(time < 6);
    }
    {
        // the approach times out near its target, near the edge the linkage follows badly: still pushes
        Device device;
        device.moveEnd = HandleMove::TimedOut;
        device.moveEndsAt = Vector2D(c_home.x + 1, c_home.y - GoHome::c_approachDistance - 6);
        CHECK(run(device, time) == GoHome::Arrived);
    }
    {
        // the approach times out far away
        Device device;
        device.moveEnd = HandleMove::TimedOut;
        device.moveEndsAt = Vector2D(-30, -80);
        CHECK(run(device, time) == GoHome::TimedOut);
    }
    {
        // the approach left its path
        Device device;
        device.moveEnd = HandleMove::Deviated;
        device.moveEndsAt = Vector2D(-30, -80);
        CHECK(run(device, time) == GoHome::Deviated);
    }
    {
        // the approach left its path, but ended in front of the gap: pushes anyway
        Device device;
        device.moveEnd = HandleMove::Deviated;
        device.moveEndsAt = Vector2D(c_home.x - 7, c_home.y - 34);
        CHECK(run(device, time) == GoHome::Arrived);
    }
    {
        // an approach that fails away from the funnel is tried again, after a rest
        GoHome goHome;
        goHome.start(c_home);
        CHECK(goHome.startMoveNow());
        goHome.update(c_dt, Vector2D(-30, -80), HandleMove::TimedOut);
        CHECK(goHome.phase() == GoHome::Rest);
        CHECK(!goHome.startMoveNow());
        for (auto t = 0.0; t < GoHome::c_restTime + 0.01; t += c_dt)
        {
            goHome.update(c_dt, Vector2D(-30, -80), HandleMove::Idle);
        }
        CHECK(goHome.phase() == GoHome::Approach);
        CHECK(goHome.attempts() == 2);
        CHECK(goHome.startMoveNow());
        // the second one gets there
        goHome.update(c_dt, goHome.approachTarget(), HandleMove::Landed);
        CHECK(goHome.phase() == GoHome::Push);
    }
    {
        // stopped in front of the gap (something in the way, or the encoders are far off)
        Device device;
        device.stopY = c_home.y - 10;
        CHECK(run(device, time) == GoHome::Deviated);
    }
    {
        // a push that never stops
        Device device;
        device.stopY = 1000;
        CHECK(run(device, time) == GoHome::TimedOut);
    }
    {
        // canceled: no result, no move afterwards
        GoHome goHome;
        goHome.start(c_home);
        CHECK(goHome.startMoveNow());
        CHECK(!goHome.startMoveNow());
        goHome.cancel();
        CHECK(!goHome.active());
        CHECK(goHome.result() == GoHome::NoResult);
        CHECK(goHome.pushForce().length() == 0);
    }

    if (failures == 0)
    {
        printf("All go home tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
