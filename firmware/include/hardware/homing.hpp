#pragma once

#include "hardware/handleMove.hpp"
#include "utils/vector.hpp"

/*
Finds the zero position of a handle, like the homing of a laser cutter.

At rest the handle tips sit in a small gap at the front of the device, and can't move further back from there.
After a start the firmware may not know where the handle is, the encoders can be off. Only the movements it
measures are right, so the homing only relies on those:

1. Back: pushes the handle back, towards the device, until it stops.
2. Check: pushes it to the left, then to the right, each until it stops. The gap holds the tip tightly, in there it
   moves less than c_gapPlay. Further, it got stuck somewhere else: the back edge of the workspace has pockets, and
   ridges where the arms are almost aligned and the motors can't move the handle further. Pushed straight back, the
   handle only gets into the gap from a funnel in front of it.
3. Not the gap: lifts off by c_liftDistance (forward) and moves sideways by the next of c_steps, measured from where
   the first push back ended, then back to 1. Once all steps are used up, the homing fails.
4. The gap: the middle of the left and right push is the x of the zero position. Pushed back once more, precisely,
   the y.

A push stops once the handle moved less than c_stallDistance within c_stallTime. The push back stops once the handle
got less than c_searchStallDistance further back within c_searchStallTime: near the ridges it only crawls back, and
at a ridge it can crawl sideways for a long time without getting any further back. The force is
damped by the handle velocity (see Panto), so the handle moves at most about 40 mm/s, slow enough to stop at a wall.

The result is the measured zero position, as the firmware computes it with its current encoder values. The
difference to the real one gives the correction of the encoders.
*/
class Homing
{
public:
    enum Status
    {
        Idle,
        Running,
        Homed,
        Failed
    };

    enum Action
    {
        // move to moveTarget() with position control
        Move,
        // push with pushForce() in force mode
        Push,
        // nothing to do, the motors are released
        Release
    };

    static constexpr double c_force = 0.3;
    static constexpr double c_stallDistance = 0.1; // mm
    static constexpr double c_stallTime = 0.3; // s
    static constexpr double c_searchStallDistance = 0.2; // mm
    static constexpr double c_searchStallTime = 1; // s
    static constexpr double c_minPushTime = 0.3; // s
    static constexpr double c_maxBackTime = 10; // s, at the speed of the damping across the whole workspace
    static constexpr double c_maxCheckTime = 2; // s
    static constexpr double c_gapPlay = 3; // mm, the tip moves at most this far sideways in the gap
    static constexpr double c_liftDistance = 30; // mm
    static constexpr int c_stepCount = 8;
    static const double c_steps[c_stepCount]; // mm sideways, from where the first push back ended

private:
    enum Phase
    {
        Back,
        CheckLeft,
        CheckRight,
        MeasureBack,
        StepAside,
        Done
    };

    Status m_status = Idle;
    Phase m_phase = Back;
    double m_phaseTime = 0;
    bool m_hasPushStart = false;
    Vector2D m_pushStart = Vector2D(0, 0);
    Vector2D m_stallAnchor = Vector2D(0, 0);
    double m_stallWindow = 0;
    int m_attempt = 0; // 0: where the handle was, then the steps
    bool m_hasOrigin = false;
    double m_originX = 0;
    Vector2D m_moveTarget = Vector2D(0, 0);
    bool m_moveStarted = false;
    double m_leftX = 0;
    double m_rightX = 0;
    Vector2D m_measured = Vector2D(0, 0);

    void startPhase(Phase phase);
    void stepAside(Vector2D position);

public:
    void start();
    void cancel();
    // dt in s, position as the firmware sees it, moveStatus: the status of the move started for Action Move,
    // Idle if none ended in this frame
    void update(double dt, Vector2D position, HandleMove::Status moveStatus = HandleMove::Idle);
    Status status() const;
    bool active() const;
    Action action() const;
    // true once, in the frame the move has to be started
    bool startMoveNow();
    Vector2D moveTarget() const;
    // the direction to push the handle in, the firmware damps it with the handle velocity
    Vector2D pushForce() const;
    // where the firmware sees the zero position, valid once Homed
    Vector2D measured() const;
    double leftX() const;
    double rightX() const;
    // how many places it pushed back at, 1 if the first one was the gap
    int attempts() const;
};
