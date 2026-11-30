#include "hardware/homing.hpp"

#include <cmath>

const double Homing::c_steps[c_stepCount] = {20, -20, 40, -40, 60, -60, 80, -80};

void Homing::start()
{
    m_status = Running;
    m_attempt = 0;
    m_hasOrigin = false;
    startPhase(Back);
}

void Homing::cancel()
{
    m_status = Idle;
}

void Homing::startPhase(Phase phase)
{
    m_phase = phase;
    m_phaseTime = 0;
    m_hasPushStart = false;
    m_stallWindow = 0;
    m_moveStarted = false;
}

void Homing::stepAside(Vector2D position)
{
    if (m_attempt >= c_stepCount)
    {
        m_status = Failed;
        return;
    }
    m_moveTarget = Vector2D(m_originX + c_steps[m_attempt], position.y - c_liftDistance);
    ++m_attempt;
    startPhase(StepAside);
}

void Homing::update(double dt, Vector2D position, HandleMove::Status moveStatus)
{
    if (m_status != Running || std::isnan(position.x) || std::isnan(position.y))
    {
        return;
    }

    if (m_phase == StepAside)
    {
        // whatever the move ended with: push back from where the handle is now
        if (m_moveStarted && moveStatus != HandleMove::Idle && moveStatus != HandleMove::Running)
        {
            startPhase(Back);
        }
        return;
    }

    if (!m_hasPushStart)
    {
        m_pushStart = position;
        m_stallAnchor = position;
        m_hasPushStart = true;
    }
    m_phaseTime += dt;

    const auto checking = m_phase == CheckLeft || m_phase == CheckRight;
    if (checking && (position - m_pushStart).length() > c_gapPlay)
    {
        // moves freely: not the gap
        stepAside(position);
        return;
    }

    const auto searching = m_phase == Back;
    const auto stallTime = searching ? c_searchStallTime : c_stallTime;
    const auto stallDistance = searching ? c_searchStallDistance : c_stallDistance;
    m_stallWindow += dt;
    auto stalled = false;
    if (m_stallWindow >= stallTime)
    {
        // pushing back, only getting further back counts: at a ridge the handle can crawl sideways for a long time
        const auto moved = searching ? position.y - m_stallAnchor.y : (position - m_stallAnchor).length();
        stalled = moved < stallDistance && m_phaseTime >= c_minPushTime;
        m_stallAnchor = position;
        m_stallWindow = 0;
    }
    if (!stalled)
    {
        const auto limit = searching ? c_maxBackTime : c_maxCheckTime;
        if (m_phaseTime > limit)
        {
            if (searching)
            {
                // nothing stopped it, try somewhere else
                stepAside(position);
            }
            else
            {
                m_status = Failed;
            }
        }
        return;
    }

    switch (m_phase)
    {
    case Back:
        if (!m_hasOrigin)
        {
            m_originX = position.x;
            m_hasOrigin = true;
        }
        startPhase(CheckLeft);
        break;
    case CheckLeft:
        m_leftX = position.x;
        startPhase(CheckRight);
        break;
    case CheckRight:
        m_rightX = position.x;
        startPhase(MeasureBack);
        break;
    case MeasureBack:
        m_measured = Vector2D((m_leftX + m_rightX) / 2, position.y);
        m_phase = Done;
        m_status = Homed;
        break;
    default:
        break;
    }
}

Homing::Status Homing::status() const
{
    return m_status;
}

bool Homing::active() const
{
    return m_status == Running;
}

Homing::Action Homing::action() const
{
    if (m_status != Running || m_phase == Done)
    {
        return Release;
    }
    return m_phase == StepAside ? Move : Push;
}

bool Homing::startMoveNow()
{
    if (m_status != Running || m_phase != StepAside || m_moveStarted)
    {
        return false;
    }
    m_moveStarted = true;
    return true;
}

Vector2D Homing::moveTarget() const
{
    return m_moveTarget;
}

Vector2D Homing::pushForce() const
{
    switch (m_phase)
    {
    case CheckLeft:
        return Vector2D(-c_force, c_force / 2);
    case CheckRight:
        return Vector2D(c_force, c_force / 2);
    default:
        return Vector2D(0, c_force);
    }
}

Vector2D Homing::measured() const
{
    return m_measured;
}

double Homing::leftX() const
{
    return m_leftX;
}

double Homing::rightX() const
{
    return m_rightX;
}

int Homing::attempts() const
{
    return m_attempt + 1;
}
