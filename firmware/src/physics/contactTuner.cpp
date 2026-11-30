#include "physics/contactTuner.hpp"

#include <cmath>

ContactTuner::Gains ContactTuner::levelGains(uint8_t level)
{
    const auto stiffness = c_topStiffness * std::pow(c_levelFactor, level);
    return {stiffness, stiffness * c_dampingTime};
}

void ContactTuner::start()
{
    m_status = Running;
    m_level = 0;
    m_passedLevel = -1;
    m_trials = 0;
    m_result = {0, 0};
    startLevel();
}

void ContactTuner::cancel()
{
    m_status = Idle;
}

void ContactTuner::startLevel()
{
    m_phase = Rest;
    m_phaseTime = 0;
    m_hasAnchor = false;
    m_maxSpread = 0;
    resetMeasure();
}

void ContactTuner::endLevel(bool passed)
{
    ++m_trials;
    m_lastSpread = m_maxSpread;
    if (passed && m_passedLevel >= 0 && m_level == m_passedLevel + 1)
    {
        // this one and the stiffer one before passed: this one has a margin
        m_result = levelGains(m_level);
        m_status = Finished;
        return;
    }
    if (passed && m_level == c_levelCount - 1)
    {
        // the softest level, nothing softer to keep a margin with
        m_result = levelGains(m_level);
        m_status = Finished;
        return;
    }
    if (m_level == c_levelCount - 1)
    {
        m_status = Failed;
        return;
    }
    m_passedLevel = passed ? m_level : -1;
    ++m_level;
    startLevel();
}

void ContactTuner::resetMeasure()
{
    m_count = 0;
    m_sum = Vector2D(0, 0);
    m_squareSum = 0;
}

void ContactTuner::measure(Vector2D handle)
{
    ++m_count;
    m_sum = m_sum + handle;
    m_squareSum += handle * handle;
}

double ContactTuner::spread() const
{
    if (m_count == 0)
    {
        return 0;
    }
    const auto mean = m_sum * (1.0 / m_count);
    const auto variance = m_squareSum / m_count - mean * mean;
    return variance > 0 ? std::sqrt(variance) : 0;
}

void ContactTuner::update(double dt, Vector2D handle)
{
    if (m_status != Running || std::isnan(handle.x) || std::isnan(handle.y))
    {
        return;
    }
    m_phaseTime += dt;

    if (m_phase == Rest)
    {
        if (m_phaseTime >= c_restTime)
        {
            // held where the handle is now
            m_anchor = handle;
            m_hasAnchor = true;
            m_phase = Settle;
            m_phaseTime = 0;
        }
        return;
    }

    if ((handle - m_anchor).length() > c_maxDeviation)
    {
        m_maxSpread = c_maxDeviation;
        endLevel(false);
        return;
    }

    const auto measuring =
        (m_phase == Settle && m_phaseTime > c_settleTime - c_measureTime) ||
        ((m_phase == ObserveX || m_phase == ObserveY) && m_phaseTime > c_observeTime - c_measureTime);
    if (measuring)
    {
        measure(handle);
    }

    const auto duration =
        m_phase == Settle ? c_settleTime :
        (m_phase == KickX || m_phase == KickY) ? c_kickTime : c_observeTime;
    if (m_phaseTime < duration)
    {
        return;
    }

    if (m_phase == Settle || m_phase == ObserveX || m_phase == ObserveY)
    {
        const auto measured = spread();
        m_maxSpread = measured > m_maxSpread ? measured : m_maxSpread;
        resetMeasure();
        if (measured > c_maxSpread)
        {
            endLevel(false);
            return;
        }
        if (m_phase == ObserveY)
        {
            endLevel(true);
            return;
        }
    }
    m_phase = static_cast<Phase>(m_phase + 1);
    m_phaseTime = 0;
}

ContactTuner::Status ContactTuner::status() const
{
    return m_status;
}

bool ContactTuner::active() const
{
    return m_status == Running;
}

bool ContactTuner::holding() const
{
    return m_status == Running && m_phase != Rest && m_hasAnchor;
}

Vector2D ContactTuner::anchor() const
{
    if (m_phase == KickX)
    {
        return m_anchor + Vector2D(c_kick, 0);
    }
    if (m_phase == KickY)
    {
        return m_anchor + Vector2D(0, c_kick);
    }
    return m_anchor;
}

ContactTuner::Gains ContactTuner::gains() const
{
    return levelGains(m_level);
}

ContactTuner::Gains ContactTuner::result() const
{
    return m_result;
}

uint8_t ContactTuner::trials() const
{
    return m_trials;
}

double ContactTuner::lastSpread() const
{
    return m_lastSpread;
}
