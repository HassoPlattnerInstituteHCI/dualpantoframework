#pragma once

#include <vector>

#include "hardware/panto.hpp"
#include "physics/contactTuner.hpp"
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
    enum ContactCalibrationResult
    {
        NoContactCalibrationResult,
        ContactCalibrated,
        ContactCalibrationFailed,
        ContactCalibrationCanceled
    };

private:
    // the contact calibration runs in the physics task, the I/O task only requests it and picks up the result
    ContactTuner m_contactTuner;
    bool m_contactCalibrationRequested = false;
    bool m_contactCalibrationCancelRequested = false;
    ContactCalibrationResult m_contactCalibrationResult = NoContactCalibrationResult;
    ContactTuner::Gains m_contactCalibrationGains = {0, 0};
    uint8_t m_contactCalibrationTrials = 0;
    // the contact parameters from before the calibration, they are kept if it doesn't finish
    float m_previousStiffness = 0;
    float m_previousDamping = 0;
    float m_previousMaxAddedDamping = -1;
    portMUX_TYPE m_contactCalibrationMutex = portMUX_INITIALIZER_UNLOCKED;
    void updateContactCalibration(double dt);
    void finishContactCalibration(ContactCalibrationResult result);
public:
    PantoPhysics(Panto* panto);
    GodObject* godObject();
    void step();
    // finds the contact stiffness and damping of this handle, any motor, freeze, free or contact parameters
    // message cancels it
    void calibrateContact();
    void cancelContactCalibration();
    bool contactCalibrationRunning();
    // returns the result once per finished calibration, otherwise NoContactCalibrationResult
    ContactCalibrationResult consumeContactCalibrationResult(ContactTuner::Gains& gains, uint8_t& trials);
};

extern std::vector<PantoPhysics> pantoPhysics;
