#pragma once

#include <cstdint>

#include "utils/vector.hpp"

/*
Estimates the velocity of the handle in mm/s from its positions, for damping forces.

A difference over a single frame of about 1 ms would be far too noisy: one encoder step is already about
40 mm/s there. So the difference is taken over the oldest position that is at most c_window old, and then
low pass filtered. Uses the real time stamps, so an uneven loop doesn't change the result.
*/
class VelocityEstimator
{
private:
    static const uint8_t c_bufferLength = 32;
    static constexpr double c_window = 0.003; // s
    static constexpr double c_filterTime = 0.0015; // s, time constant of the low pass. More delay turns the damping into the opposite at high frequencies

    Vector2D m_positions[c_bufferLength];
    uint64_t m_times[c_bufferLength];
    uint8_t m_next = 0;
    uint8_t m_count = 0;
    Vector2D m_velocity = Vector2D(0, 0);
    uint64_t m_lastTime = 0;

public:
    // time in microseconds. Invalid positions (NaN) restart the estimate at 0.
    Vector2D update(const Vector2D& position, uint64_t time);
    Vector2D velocity() const;
    void reset();
};
