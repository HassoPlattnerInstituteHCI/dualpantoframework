#pragma once

#include "hardware/handleMove.hpp"
#include "utils/vector.hpp"

/*
Drives a handle back into the gap of its home position, for example after a game.

The gap is at the edge of the workspace, where the linkage is almost stretched out and position control follows
badly. So the handle doesn't move into it with position control:

1. Approach: a regular move to c_approachDistance in front of the gap (towards the user). It doesn't have to be
   accurate: however the move ends (landed, timed out or off its path, for example with gains that don't suit the
   handle), the handle only has to be in the funnel in front of the gap, within c_funnelHalfWidth sideways.
   If it isn't, the motors rest for c_restTime and the approach starts again, up to c_maxApproachAttempts times.
2. Push: pushes the handle straight back (damped, see Panto), the gap funnels it in. The push stops once the handle
   moved less than c_stallDistance within c_stallTime.

The result:
- Arrived: the handle stopped within c_arrivedTolerance of the home position. With encoders that are off (no set
  home with 0xA5 yet), it can be in the gap and still stop further away, then it ends as Deviated.
- Deviated: the last approach left its path away from the funnel, or the handle stopped somewhere else.
- TimedOut: the last approach timed out away from the funnel, or the push didn't stop within c_maxPushTime.
*/
class GoHome
{
public:
    enum Phase
    {
        Idle,
        Approach,
        Rest,
        Push,
        Done
    };

    enum Result
    {
        NoResult,
        Arrived,
        TimedOut,
        Deviated
    };

    static constexpr double c_approachDistance = 40; // mm in front of the home position
    // mm sideways of the home position: pushed straight back from there, the gap catches the handle
    static constexpr double c_funnelHalfWidth = 12;
    // mm; the funnel reaches this far further forward than the approach target
    static constexpr double c_funnelExtraDepth = 20;
    static constexpr int c_maxApproachAttempts = 3;
    static constexpr double c_restTime = 0.5; // s, the motors are released between the attempts
    static constexpr double c_force = 0.3; // as for the homing
    static constexpr double c_stallDistance = 0.1; // mm
    static constexpr double c_stallTime = 0.3; // s
    static constexpr double c_minPushTime = 0.3; // s
    static constexpr double c_maxPushTime = 4; // s, the push takes about 1 s
    static constexpr double c_arrivedTolerance = 3; // mm

private:
    Phase m_phase = Idle;
    Result m_result = NoResult;
    Vector2D m_home = Vector2D(0, 0);
    bool m_startMove = false;
    int m_attempts = 0;
    double m_restTime = 0;
    double m_pushTime = 0;
    double m_stallTime = 0;
    Vector2D m_stallAnchor = Vector2D(0, 0);

    void finish(Result result);
    bool inFunnel(const Vector2D position) const;

public:
    void start(const Vector2D home);
    void cancel();
    // dt in s; moveStatus: the status of the approach move this frame, Idle if there is none
    void update(const double dt, const Vector2D position, const HandleMove::Status moveStatus);

    bool active() const;
    Phase phase() const;
    Result result() const;
    int attempts() const;
    // true once, when the approach move to approachTarget() has to be started
    bool startMoveNow();
    Vector2D approachTarget() const;
    // in the push phase, before the damping
    Vector2D pushForce() const;
};
