#pragma once

#include <cstdint>

#include "utils/vector.hpp"

/*
Finds how stiff the contact (walls, freeze) of a handle can be without the handle oscillating.

The handles of a device differ, a stiffness that is fine on one makes the other shake. Above its limit a handle
may still hold still for a while and only start to shake once something disturbs it, so every level is tested
with kicks: the handle is frozen, then the point it is held at jumps by c_kick for a moment, once in x and once
in y. The level passes if the handle holds still before and settles again after each kick.

The levels go from stiff to soft. The result is the level below the stiffest one that passed, and it has to pass
as well: that's the margin. The damping is the stiffness times c_dampingTime, which worked across the handles.

Between the levels the motors are released for a moment, so a shaking handle calms down and the next level
starts from rest, held where the handle is then.
*/
class ContactTuner
{
public:
    enum Status
    {
        Idle,
        Running,
        Finished,
        Failed
    };

    struct Gains
    {
        double stiffness;
        double damping;
    };

    static const uint8_t c_levelCount = 10;
    static constexpr double c_topStiffness = 0.4;
    static constexpr double c_levelFactor = 0.8;
    static constexpr double c_dampingTime = 0.005; // s, damping / stiffness

private:
    enum Phase
    {
        Rest,
        Settle,
        KickX,
        ObserveX,
        KickY,
        ObserveY
    };

    static constexpr double c_restTime = 0.3; // s, motors released
    static constexpr double c_settleTime = 0.5; // s
    static constexpr double c_kickTime = 0.04; // s
    static constexpr double c_observeTime = 0.6; // s
    static constexpr double c_measureTime = 0.3; // s, at the end of settle and observe
    static constexpr double c_kick = 2; // mm
    static constexpr double c_maxSpread = 0.25; // mm, the encoder noise is about 0.07
    static constexpr double c_maxDeviation = 6; // mm, further off fails the level at once

    Status m_status = Idle;
    Phase m_phase = Rest;
    double m_phaseTime = 0;
    uint8_t m_level = 0;
    int8_t m_passedLevel = -1; // the last level that passed, -1 if the one before failed
    uint8_t m_trials = 0;
    Vector2D m_anchor = Vector2D(0, 0);
    bool m_hasAnchor = false;
    // position spread in the current measure window
    uint32_t m_count = 0;
    Vector2D m_sum = Vector2D(0, 0);
    double m_squareSum = 0;
    double m_maxSpread = 0;
    double m_lastSpread = 0;
    Gains m_result = {0, 0};

    void startLevel();
    void endLevel(bool passed);
    void measure(Vector2D handle);
    double spread() const;
    void resetMeasure();

public:
    static Gains levelGains(uint8_t level);
    void start();
    void cancel();
    // advances by dt seconds with the current handle position
    void update(double dt, Vector2D handle);
    Status status() const;
    bool active() const;
    // while false, the motors have to be released
    bool holding() const;
    // the point to hold the handle at, valid while holding()
    Vector2D anchor() const;
    // the gains of the level under test
    Gains gains() const;
    // the result, valid once Finished
    Gains result() const;
    uint8_t trials() const;
    // the largest position spread of the last level, for logging
    double lastSpread() const;
};
