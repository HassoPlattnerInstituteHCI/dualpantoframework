#pragma once

#include <vector>

#include "hardware/panto.hpp"
#include "physics/godObject.hpp"
#include "utils/vector.hpp"

class PantoPhysics
{
private:
    Panto* m_panto;
    Vector2D m_currentPosition;
    GodObject* m_godObject;
    uint64_t m_lastStepTime = 0;
    // how much the handle moves during a contact (wall, freeze), logged every c_contactLogPeriod.
    // Measured at the full frame rate, the position messages are too slow to see a fast oscillation.
    static const uint64_t c_contactLogPeriod = 500000; // us
    uint64_t m_contactLogStart = 0;
    uint32_t m_contactFrames = 0;
    Vector2D m_contactSum = Vector2D(0, 0);
    double m_contactSquareSum = 0;
    double m_contactSpeedSquareSum = 0;
    double m_contactMaxSpeed = 0;
    double m_contactAddedDampingSum = 0;
    double m_contactMaxAddedDamping = 0;
    void measureContact(uint64_t now);
public:
    PantoPhysics(Panto* panto);
    GodObject* godObject();
    void step();
};

extern std::vector<PantoPhysics> pantoPhysics;
