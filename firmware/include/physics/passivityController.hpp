#pragma once

#include <cstdint>

#include "utils/vector.hpp"

/*
Keeps a contact force (wall, freeze) from putting energy into the handle, which is what makes it oscillate.

An ideal spring only gives back the energy that was stored in it. Sampled and with delay it gives back more,
how much more depends on the handle: its mass, the friction, a hand holding it or not. So instead of tuning a
fixed damping for the worst case, this counts the energy: what the handle put into the contact minus what the
spring holds right now. If that goes below 0, the contact is about to give out more than it got, and enough
damping is added to take the difference out again. With a hand on the handle this is almost never needed, on a
free light handle it damps hard. (Time domain passivity control, Hannaford and Ryu 2002.)

The energy has to be counted with the force that really acted while the handle moved. The position is seen late
(median filter) and a force acts for the whole next frame, so a measured movement is paired with the force from
lag frames before. Counted with the delayed force and position together the spring would always look passive.
*/
class PassivityController
{
private:
    static const uint8_t c_historyLength = 8;
    // force * mm the contact may give back on top of the stored spring energy, before damping kicks in.
    // Some credit keeps encoder noise from triggering it, too much lets an oscillation grow first.
    static constexpr double c_maxCredit = 0.02;
    // force per mm/s, so the added damping itself can't become violent with a noisy, late velocity.
    // On the device more damping made a handle shake at 30 Hz, so this stays small.
    static constexpr double c_maxDamping = 0.002;
    // mm/s, below this the deficit is taken out gradually, the velocity is mostly noise there
    static constexpr double c_minSpeed = 2;

    uint8_t m_lag;
    double m_maxDamping = c_maxDamping;
    Vector2D m_forces[c_historyLength];
    uint8_t m_next = 0;
    uint8_t m_count = 0;
    Vector2D m_lastPosition = Vector2D(0, 0);
    double m_balance = 0;
    double m_addedDamping = 0;

public:
    // lag: frames between the force being applied and the resulting movement being seen
    explicit PassivityController(uint8_t lag = 2);
    // force: the contact force on the handle, position in mm, velocity in mm/s, storedEnergy: what the spring
    // holds now (force * mm), dt in s. Returns the force with the damping that keeps the contact passive.
    Vector2D update(Vector2D force, Vector2D position, Vector2D velocity, double storedEnergy, double dt);
    // the contact ended, nothing is stored anymore
    void reset();
    // the damping added in the last update, for logging
    double addedDamping() const;
    // force per mm/s the controller may add at most, negative for the default
    void setMaxDamping(double maxDamping);
};
