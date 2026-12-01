#include "hardware/goHome.hpp"

#include <cmath>

void GoHome::start(const Vector2D home)
{
    m_home = home;
    m_phase = Approach;
    m_result = NoResult;
    m_startMove = true;
    m_attempts = 1;
    m_restTime = 0;
    m_pushTime = 0;
    m_stallTime = 0;
}

void GoHome::cancel()
{
    m_phase = Idle;
    m_startMove = false;
}

void GoHome::finish(Result result)
{
    m_phase = Done;
    m_result = result;
    m_startMove = false;
}

void GoHome::update(const double dt, const Vector2D position, const HandleMove::Status moveStatus)
{
    if (m_phase == Approach)
    {
        if (m_startMove || moveStatus == HandleMove::Running || moveStatus == HandleMove::Idle)
        {
            return;
        }
        if (moveStatus == HandleMove::Landed || inFunnel(position))
        {
            m_phase = Push;
            m_pushTime = 0;
            m_stallTime = 0;
            m_stallAnchor = position;
        }
        else if (m_attempts < c_maxApproachAttempts)
        {
            m_phase = Rest;
            m_restTime = 0;
        }
        else
        {
            finish(moveStatus == HandleMove::Deviated ? Deviated : TimedOut);
        }
        return;
    }
    if (m_phase == Rest)
    {
        m_restTime += dt;
        if (m_restTime >= c_restTime)
        {
            m_phase = Approach;
            m_attempts++;
            m_startMove = true;
        }
        return;
    }
    if (m_phase != Push)
    {
        return;
    }
    m_pushTime += dt;
    if ((position - m_stallAnchor).length() > c_stallDistance)
    {
        m_stallAnchor = position;
        m_stallTime = 0;
    }
    else
    {
        m_stallTime += dt;
    }
    if (m_pushTime >= c_minPushTime && m_stallTime >= c_stallTime)
    {
        finish((position - m_home).length() <= c_arrivedTolerance ? Arrived : Deviated);
    }
    else if (m_pushTime >= c_maxPushTime)
    {
        finish(TimedOut);
    }
}

bool GoHome::inFunnel(const Vector2D position) const
{
    const auto inFront = m_home.y - position.y;
    return fabs(position.x - m_home.x) <= c_funnelHalfWidth && inFront > 0 &&
        inFront <= c_approachDistance + c_funnelExtraDepth;
}

bool GoHome::active() const
{
    return m_phase == Approach || m_phase == Rest || m_phase == Push;
}

int GoHome::attempts() const
{
    return m_attempts;
}

GoHome::Phase GoHome::phase() const
{
    return m_phase;
}

GoHome::Result GoHome::result() const
{
    return m_result;
}

bool GoHome::startMoveNow()
{
    const auto start = m_startMove;
    m_startMove = false;
    return start;
}

Vector2D GoHome::approachTarget() const
{
    // the back of the device, and so the gap, is at +y
    return Vector2D(m_home.x, m_home.y - c_approachDistance);
}

Vector2D GoHome::pushForce() const
{
    return m_phase == Push ? Vector2D(0, c_force) : Vector2D(0, 0);
}
