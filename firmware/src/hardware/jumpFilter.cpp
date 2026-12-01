#include "hardware/jumpFilter.hpp"

#include <cmath>

static float angleDifference(float a, float b)
{
    // the angles wrap around (see ensureAngleRange)
    auto difference = std::fmod(a - b, 2 * (float)M_PI);
    if (difference > (float)M_PI)
    {
        difference -= 2 * (float)M_PI;
    }
    else if (difference < -(float)M_PI)
    {
        difference += 2 * (float)M_PI;
    }
    return difference;
}

float JumpFilter::update(float angle)
{
    if (!m_filled || std::isnan(m_accepted))
    {
        m_accepted = angle;
        m_filled = true;
        return angle;
    }
    if (std::fabs(angleDifference(angle, m_accepted)) <= c_maxStep)
    {
        m_accepted = angle;
        m_count = 0;
        return angle;
    }
    if (m_count > 0 && std::fabs(angleDifference(angle, m_candidate)) <= c_maxStep)
    {
        m_count++;
    }
    else
    {
        m_count = 1;
    }
    m_candidate = angle;
    if (m_count >= c_confirmCount)
    {
        m_accepted = angle;
        m_count = 0;
        return angle;
    }
    m_rejected++;
    m_lastRejected = angle;
    m_lastRejectedAgainst = m_accepted;
    return m_accepted;
}

void JumpFilter::reset()
{
    m_filled = false;
    m_count = 0;
}

float JumpFilter::lastRejected() const
{
    return m_lastRejected;
}

float JumpFilter::lastRejectedAgainst() const
{
    return m_lastRejectedAgainst;
}

uint32_t JumpFilter::consumeRejected()
{
    const auto rejected = m_rejected;
    m_rejected = 0;
    return rejected;
}
