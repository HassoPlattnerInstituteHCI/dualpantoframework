#include "utils/velocityEstimator.hpp"

#include <cmath>

Vector2D VelocityEstimator::update(const Vector2D& position, uint64_t time)
{
    if (std::isnan(position.x) || std::isnan(position.y))
    {
        reset();
        return m_velocity;
    }
    if (m_count > 0 && time <= m_lastTime)
    {
        // no time passed, nothing to estimate from
        return m_velocity;
    }

    // the oldest stored position that is still within the window
    auto raw = Vector2D(0, 0);
    auto found = false;
    for (auto age = m_count; age > 0; --age)
    {
        const auto index = (m_next + c_bufferLength - age) % c_bufferLength;
        const auto dt = (time - m_times[index]) * 1e-6;
        if (dt <= c_window)
        {
            raw = (position - m_positions[index]) * (1 / dt);
            found = true;
            break;
        }
    }
    if (!found && m_count > 0)
    {
        // the loop stalled for longer than the window, the last position is all there is
        const auto index = (m_next + c_bufferLength - 1) % c_bufferLength;
        raw = (position - m_positions[index]) * (1 / ((time - m_times[index]) * 1e-6));
        found = true;
    }

    if (found)
    {
        const auto dt = (time - m_lastTime) * 1e-6;
        const auto alpha = dt / (c_filterTime + dt);
        m_velocity = m_velocity + (raw - m_velocity) * alpha;
    }

    m_positions[m_next] = position;
    m_times[m_next] = time;
    m_next = (m_next + 1) % c_bufferLength;
    if (m_count < c_bufferLength)
    {
        ++m_count;
    }
    m_lastTime = time;
    return m_velocity;
}

Vector2D VelocityEstimator::velocity() const
{
    return m_velocity;
}

void VelocityEstimator::reset()
{
    m_next = 0;
    m_count = 0;
    m_velocity = Vector2D(0, 0);
    m_lastTime = 0;
}
