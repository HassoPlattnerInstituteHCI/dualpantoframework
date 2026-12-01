#pragma once

#include <Encoder.h>

#include "config/config.hpp"
#include "hardware/angleAccessor.hpp"
#include "hardware/goHome.hpp"
#include "hardware/handleMove.hpp"
#include "hardware/homing.hpp"
#include "hardware/jumpFilter.hpp"
#include "hardware/medianFilter.hpp"
#include "hardware/pidTuner.hpp"
#include "utils/vector.hpp"
#include "utils/velocityEstimator.hpp"
#include <EEPROM.h>
#include "hardware/Kalman.h"

// make sure results are in range -270° ~ 0° ~ +90°
#define ensureAngleRange(angle) \
    angle > HALF_PI ? \
        angle - TWO_PI : \
    angle < -(PI + HALF_PI) ? \
        angle + TWO_PI : \
        angle



class Panto
{
public:
    enum HomingResult
    {
        NoHomingResult,
        Homed,
        HomingFailed,
        HomingCanceled
    };

    enum PidCalibrationResult
    {
        NoPidCalibrationResult,
        PidCalibrated,
        PidCalibrationFailed,
        PidCalibrationCanceled
    };

private:
    static const uint16_t c_ledcFrequency = 20000;
    static const uint16_t c_ledcResolution = 12;
    static const uint16_t PWM_MAX = 4095; // (2^12)-1
    static const uint8_t c_dofCount = 3;
    const uint8_t c_localLeftIndex = 0;
    const uint8_t c_localRightIndex = 1;
    const uint8_t c_localHandleIndex = 2;

    const uint8_t c_pantoIndex;
    const uint8_t c_globalIndexOffset;
    const uint8_t c_globalLeftIndex;
    const uint8_t c_globalRightIndex;
    const uint8_t c_globalHandleIndex;
    const float c_leftInnerLength;
    const float c_rightInnerLength;
    const float c_leftOuterLength;
    const float c_rightOuterLength;
    const float c_leftInnerLengthDoubled;
    const float c_rightInnerLengthDoubled;
    const float c_leftInnerLengthSquared;
    const float c_rightInnerLengthSquared;
    const float c_leftOuterLengthSquared;
    const float c_rightOuterLengthSquared;
    const float c_leftInnerLengthSquaredMinusLeftOuterLengthSquared;
    const float c_rightInnerLengthSquaredMinusRightOuterLengthSquared;
    const float c_leftOuterLengthSquaredMinusRightOuterLengthSquared;
    const bool c_handleMountedOnRightArm;
    const float c_leftBaseX;
    const float c_leftBaseY;
    const float c_rightBaseX;
    const float c_rightBaseY;

    #ifdef LINKAGE_ENCODER_USE_SPI
    AngleAccessor m_angleAccessors[2];
    uint32_t m_actualAngleAccessors[2] = {0, 0}; // last raw value that wasn't 0
    #endif
    Encoder* m_encoder[c_dofCount];
    float m_actuationAngle[c_dofCount];
    float m_previousAngle[c_dofCount];
    // drops single outliers of the linkage encoders
    MedianFilter m_angleFilter[c_dofCount - 1];
    // drops readings of the linkage encoders that jump further than an arm can turn in a frame
    JumpFilter m_jumpFilter[c_dofCount - 1];
    float m_targetAngle[c_dofCount];
    float m_previousDiff[c_dofCount];
    float m_integral[c_dofCount];
    float m_derivative[c_dofCount];
    static constexpr float c_derivativeFilter = 0.2f; // low pass on the derivative against encoder noise
    uint32_t m_prevTime = 0;

//    kalman
    #define Nstate 4 // positionX,positionY, speedX,speedY
    #define Nobs 2 // positionX, positionY
    // measurement std of the noise
    #define n_p 0.3 // position measurement noise
    #define n_a 5.0 // acceleration measurement noise

    uint32_t encoderSteps[6];
    bool handleEncodersInvertedUpper = false;
    bool handleEncodersInvertedLower = false;

    BLA::Matrix<Nobs> obs;
    BLA::Matrix<Nstate> state;
    KALMAN<Nstate, Nobs> K;
    unsigned long T; // current time
    unsigned long T_period;
    float DT; // delay between two updates of the filter


    int m_encoderErrorCount = 0;
    int m_encoderErrorCounts[4] = {0,0,0,0};
    int m_encoderRequestCount = 0;
    int m_encoderRequestCounts[4] = {0,0,0,0};
    float m_leftInnerAngle = 0;
    float m_rightInnerAngle = 0;
    float m_pointingAngle = 0;
    float m_handleX = 0;
    float m_handleY = 0;
    VelocityEstimator m_velocityEstimator;

    float m_prev_handleX = 0;
    float m_prev_handleY = 0;

    float m_targetX = 0;
    float m_targetY = 0;
    float m_filteredX = 0;
    float m_filteredY = 0;
    float m_tweeningSpeed = 1.0f;
    uint32_t m_tweeningPrevtime = 0;
    float m_dt = 0.0001f;
    float delta = 0.01;
    float velocity = 1.0f;
    bool m_isforceRendering = false;
    bool m_inTransition = false;
    float m_jacobian[2][2] = {{0.0, 0.0}, {0.0, 0.0}};
    bool m_isFrozen = false;
    bool m_isCalibrating = false;

    // Moves are requested by the I/O task, but only the physics task touches m_move.
    enum MoveCommand
    {
        NoMoveCommand,
        StartMove,
        CancelMove,
        StartPidCalibration,
        StartHoming,
        StartGoHome
    };
    HandleMove m_move;
    MoveCommand m_moveCommand = NoMoveCommand;
    Vector2D m_moveCommandTarget = Vector2D(0, 0);
    HandleMove::Status m_moveResult = HandleMove::Idle;
    // the target of the last move that landed, NaN if the handle got another command since. Only the physics task touches it.
    Vector2D m_landedTarget = Vector2D(NAN, NAN);
    portMUX_TYPE m_moveMutex = portMUX_INITIALIZER_UNLOCKED;

    // The PID calibration drives the moves itself, only the physics task touches m_tuner.
    // times the mean arm reach, from the bases. At half of it the handle is close to the folded linkage, where it
    // follows the motors badly, and even good gains failed there.
    static constexpr double c_pidCalibrationCenterDistance = 1.0;
    static constexpr double c_pidCalibrationAmplitude = 0.12; // times the mean arm reach
    // times the mean arm reach: the pattern also runs this far left, right, nearer and further away
    static constexpr double c_pidCalibrationSpread = 0.3;
    PidTuner m_tuner;

    // Homing: pushes the handle into the gap of the zero position, and corrects the arm angles by the difference
    // between where the firmware sees it there and where it really is (homePosition). Until the next restart.
    Homing m_homing;
    float m_angleOffset[c_dofCount - 1] = {0, 0};
    // force per mm/s while homing: the pushes move the handle at most about Homing::c_force / this = 40 mm/s, a plain
    // force would throw it across the workspace
    static constexpr double c_homingDamping = Homing::c_force / 40;
    static constexpr double c_homingMoveSpeed = 1; // 1/s, for the sideways steps
    static constexpr double c_maxHomingCorrection = 0.35; // rad per arm, more isn't encoder drift
    HomingResult m_homingResult = NoHomingResult;
    Vector2D m_homingMeasured = Vector2D(0, 0);
    float m_homingCorrection[c_dofCount - 1] = {0, 0};
    void updateHoming(const Vector2D handlePosition, const double dt);
    void finishHoming(HomingResult result);
    // Go home: drives the handle back into the gap, reported like a move (0x93)
    GoHome m_goHome;
    void updateGoHome(const Vector2D handlePosition, const double dt);
    void finishGoHome(const GoHome::Result result);
    PidCalibrationResult m_pidCalibrationResult = NoPidCalibrationResult;
    PidTuner::Gains m_pidCalibrationGains = {0, 0, 0};
    double m_pidCalibrationBaseline = 0;
    double m_pidCalibrationScore = 0;
    int m_pidCalibrationTrials = 0;

    void startMove(const Vector2D target, const double speed, const double settleTimeout = HandleMove::defaultSettleTimeout());
    void setLinkageGains(const PidTuner::Gains gains);
    void finishPidCalibration(const PidCalibrationResult result);
    void updateMove();
    void inverseKinematics();
    // the arm angles for a handle position, false if it is out of reach
    bool linkageAngles(const Vector2D position, float& left, float& right) const;
    void setMotor(
        const uint8_t& localIndex, const bool& dir, const float& power);
    void disengageMotors();
public:
    Panto(uint8_t pantoIndex);
    float getActuationAngle(const uint8_t index) const;
    Vector2D getPosition() const;
    // mm/s, estimated from the positions of the last few ms
    Vector2D getVelocity() const;
    float getRotation() const;
    void setAngleAccessor(const uint8_t index, const AngleAccessor accessor);
    void setTarget(const Vector2D target, const bool isForceRendering);
    void moveTo(const Vector2D target);
    void cancelMove();
    // a move ran into a wall: it ends as deviated and the wall holds the handle. Pushing on into the wall and the
    // wall pushing back would alternate every frame, and the handle would bounce. Physics task only.
    void stopMoveAtWall();
    // gives the motors back to a running move after a force interrupted it
    void resumeMove();
    // returns Landed, TimedOut or Deviated once per finished move, otherwise Idle
    HandleMove::Status consumeMoveResult();
    // tunes P and D of the linkage motors with test moves, any other move, force, freeze or free cancels it
    void calibratePid();
    // drives the handle into the gap of the zero position and corrects the encoders, any other move, force, freeze
    // or free cancels it
    void home();
    // drives the handle into the gap of its home position, the end is reported like a move. Any other move, force,
    // freeze or free cancels it.
    void goHome();
    // the arm angles at the home position, false if it is out of reach
    bool homeAngles(float& left, float& right) const;
    // drops the corrections of the automatic homing, after the encoders were set to the home position
    void resetAngleOffset();
    // returns the result once per finished homing, otherwise NoHomingResult. measured: where the firmware saw the
    // zero position, correction: added to the left and right arm angle (rad)
    HomingResult consumeHomingResult(Vector2D& measured, float& leftCorrection, float& rightCorrection);
    // returns the result once per finished calibration, otherwise NoPidCalibrationResult. The gains are in use already.
    PidCalibrationResult consumePidCalibrationResult(
        PidTuner::Gains& gains, double& baselineScore, double& score, int& trials);
    void setLinkagePid(const float p, const float i, const float d);
    void setSpeed(const float speed);
    void setRotation(const float rotation);
    bool getCalibrationState();
    void calibrateEncoders();
    void calibratePanto();
    void calibrationEnd();
    void resetActuationAngle();
    void readEncoders();
    void forwardKinematics();
    void actuateMotors();
    // readings of the linkage encoder (0 left, 1 right) dropped by the jump filter since the last call. Physics task.
    uint32_t consumeRejectedJumps(const uint8_t localIndex);
    const JumpFilter& jumpFilter(const uint8_t localIndex) const;
    int getEncoderErrorCount();
    int getEncoderRequests();
    int getEncoderErrorCounts(int i);
    int getEncoderRequestsCounts(int i);
    uint8_t getPantoIndex();
    bool getInTransition();
    void setInTransition(bool inTransition);
    bool getIsFrozen();
    void setIsFrozen(bool isFrozen);

    void setKalman();
    void setHandleEncoderParameters(const uint32_t handleEncoderStepsUpper, const uint32_t handleEncoderStepsLower, const bool isInvertedUpper, const bool isInvertedLower);
};

extern std::vector<Panto> pantos;

