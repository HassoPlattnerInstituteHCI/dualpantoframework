#include "physics/passivityController.hpp"

#include <algorithm>
#include <cmath>

PassivityController::PassivityController(uint8_t lag)
: m_lag(std::min<uint8_t>(lag, c_historyLength - 1)) { }

Vector2D PassivityController::update(Vector2D force, Vector2D position, Vector2D velocity, double storedEnergy, double dt)
{
    m_addedDamping = 0;
    if (!(dt > 0) || std::isnan(velocity.x) || std::isnan(velocity.y) || std::isnan(force.x) || std::isnan(force.y) ||
        std::isnan(position.x) || std::isnan(position.y))
    {
        return force;
    }

    if (m_count > m_lag)
    {
        // the movement seen now happened while the force from m_lag frames before acted.
        // Moving against the force puts energy into the contact.
        const auto& acting = m_forces[(m_next + c_historyLength - 1 - m_lag) % c_historyLength];
        m_balance -= acting * (position - m_lastPosition);
    }

    // the balance is relative to the spring, it may only give back what is stored in it
    const auto available = m_balance - storedEnergy;
    auto result = force;
    const auto speedSquared = velocity * velocity;
    if (available < 0)
    {
        // slow, the deficit is taken out over several frames instead of with one jolt once the handle speeds up
        const auto minSpeedSquared = static_cast<double>(c_minSpeed) * c_minSpeed;
        m_addedDamping = std::min(-available / (std::max(speedSquared, minSpeedSquared) * dt), m_maxDamping);
        result = force - velocity * m_addedDamping;
        // what the damping takes out, counted now: its movement is only seen later, and it isn't in the history
        m_balance += m_addedDamping * speedSquared * dt;
    }
    // don't save up credit, an oscillation could otherwise grow for a while until it is spent
    m_balance = std::min(m_balance, storedEnergy + static_cast<double>(c_maxCredit));

    m_forces[m_next] = force;
    m_next = (m_next + 1) % c_historyLength;
    if (m_count < c_historyLength)
    {
        ++m_count;
    }
    m_lastPosition = position;
    return result;
}

void PassivityController::reset()
{
    m_balance = 0;
    m_addedDamping = 0;
    m_count = 0;
    m_next = 0;
}

double PassivityController::addedDamping() const
{
    return m_addedDamping;
}

void PassivityController::setMaxDamping(double maxDamping)
{
    m_maxDamping = maxDamping >= 0 ? maxDamping : static_cast<double>(c_maxDamping);
}
