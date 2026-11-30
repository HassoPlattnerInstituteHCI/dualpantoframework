#include "physics/pantoPhysics.hpp"

#include <esp_timer.h>

#include "utils/performanceMonitor.hpp"
#include "utils/serial.hpp"

std::vector<PantoPhysics> pantoPhysics;

PantoPhysics::PantoPhysics(Panto* panto) : m_panto(panto)
{
    m_currentPosition = m_panto->getPosition();
    try
    {
        m_godObject = new GodObject(m_currentPosition, m_panto->getPantoIndex());
    }
    catch(const std::bad_alloc& e)
    {
        DPSerial::sendInstantDebugLog("Error while creating god object - the hash table may be too big.");
        DPSerial::sendInstantDebugLog("Error: %s", e.what());
        DPSerial::sendInstantDebugLog("Rebooting...");
        ESP.restart();
    }
}

void PantoPhysics::measureContact(uint64_t now)
{
    if (m_godObject->inContact() && !isnan(m_currentPosition.x) && !isnan(m_currentPosition.y))
    {
        if (m_contactFrames == 0)
        {
            m_contactLogStart = now;
        }
        const auto velocity = m_panto->getVelocity();
        const auto speedSquared = velocity * velocity;
        const auto added = m_godObject->addedDamping();
        ++m_contactFrames;
        m_contactSum = m_contactSum + m_currentPosition;
        m_contactSquareSum += m_currentPosition * m_currentPosition;
        m_contactSpeedSquareSum += speedSquared;
        m_contactMaxSpeed = max(m_contactMaxSpeed, sqrt(speedSquared));
        m_contactAddedDampingSum += added;
        m_contactMaxAddedDamping = max(m_contactMaxAddedDamping, added);
    }
    const auto ended = m_contactFrames > 0 && !m_godObject->inContact();
    if (m_contactFrames > 0 && (ended || now - m_contactLogStart >= c_contactLogPeriod))
    {
        const auto n = static_cast<double>(m_contactFrames);
        const auto mean = m_contactSum * (1 / n);
        // spread of the position around its mean: 0 for a handle that holds still
        const auto spread = sqrt(max(0.0, m_contactSquareSum / n - mean * mean));
        DPSerial::sendQueuedDebugLog(
            "Contact handle %i: %u frames, position spread %.3f mm, speed rms %.1f max %.1f mm/s, "
            "added damping avg %.5f max %.5f",
            m_panto->getPantoIndex(), m_contactFrames, spread, sqrt(m_contactSpeedSquareSum / n), m_contactMaxSpeed,
            m_contactAddedDampingSum / n, m_contactMaxAddedDamping);
        m_contactFrames = 0;
        m_contactSum = Vector2D(0, 0);
        m_contactSquareSum = 0;
        m_contactSpeedSquareSum = 0;
        m_contactMaxSpeed = 0;
        m_contactAddedDampingSum = 0;
        m_contactMaxAddedDamping = 0;
    }
}

GodObject* PantoPhysics::godObject()
{
    return m_godObject;
}

void PantoPhysics::step()
{
    // PERFMON_START("[ba] Physics::step");
    // PERFMON_START("[baa] Physics::step::prep");
    m_godObject->update();

    m_currentPosition = m_panto->getPosition();
    const uint64_t now = esp_timer_get_time();
    // the first frame has no previous one, a usual frame time is close enough
    const auto dt = m_lastStepTime == 0 ? 0.001 : (now - m_lastStepTime) * 1e-6;
    m_lastStepTime = now;
    m_godObject->setHandleVelocity(m_panto->getVelocity(), dt);

    bool isTweening = m_panto->getInTransition();

    auto difference = m_currentPosition - m_godObject->getPosition();
    m_godObject->setMovementDirection(difference);
    // PERFMON_STOP("[baa] Physics::step::prep");
    // PERFMON_START("[bab] Physics::step::move");
    bool isForceActive = m_godObject->move(isTweening, m_panto->getIsFrozen());
    measureContact(now);
    m_godObject->endFrame();
    // PERFMON_STOP("[bab] Physics::step::move");
    // PERFMON_START("[bac] Physics::step::motor");
    
    // force is active when frozen, tethering is enabled or collision is detected
    if(isForceActive )
    {
        m_panto->setTarget(m_godObject->getActiveForce(), true);
    }
    else
    {
        if (!isTweening){
            // TODO: is there actually another case?
            m_panto->setTarget(Vector2D(NAN, NAN), false);
        }
        else
        {
            m_panto->resumeMove();
        }
    }
    // PERFMON_STOP("[bac] Physics::step::motor");
    // PERFMON_STOP("[ba] Physics::step");
}
