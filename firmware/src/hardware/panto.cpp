#include "hardware/panto.hpp"

#include <vector>

#include <esp_timer.h>

#include "utils/performanceMonitor.hpp"
#include "utils/serial.hpp"



std::vector<Panto> pantos;

void Panto::forwardKinematics()
{
    // base angles
    // PERFMON_START("[abba] base angles");
    // https://cim.mcgill.ca/~haptic/pub/GC-QW-VH-IROS-05.pdf
    const auto leftBaseAngle = m_actuationAngle[c_localLeftIndex]; // -pi at rest position
    const auto rightBaseAngle = m_actuationAngle[c_localRightIndex]; // 0 at rest 
    const auto handleAngle = m_actuationAngle[c_localHandleIndex];

    const auto theta_1 = leftBaseAngle + M_PI; // 0 at rest position 
    const auto theta_5 = rightBaseAngle + M_PI; // pi at rest position

    const auto a_1 = c_leftInnerLength;
    const auto a_2 = c_leftOuterLength;
    const auto a_3 = c_rightOuterLength;
    const auto a_4 = c_rightInnerLength;
    const auto a_5 = c_rightBaseX - c_leftBaseX;

    // P2
    const auto x_2 = a_1 * cos(theta_1);
    const auto y_2 = a_1 * sin(theta_1);

    // P4
    const auto x_4 = a_4 * cos(theta_5) - a_5;
    const auto y_4 = a_4  * sin(theta_5);

    // ||P4 - P2||
    const auto dist_p_4_minus_p_2 = sqrt(pow((x_4 - x_2), 2) + pow((y_4 - y_2), 2));
    // ||P2 - P4||
    const auto dist_p_2_minus_p_4 = sqrt(pow((x_2 - x_4), 2) + pow((y_2 - y_4), 2));
    // ||P2 - Ph||
    const auto dist_p_2_minus_p_h = (a_2 * a_2 - a_3 * a_3 + dist_p_4_minus_p_2 * dist_p_4_minus_p_2)/(2*dist_p_4_minus_p_2); 
    
    // Ph
    const auto x_h = x_2 + dist_p_2_minus_p_h/dist_p_2_minus_p_4*(x_4-x_2);
    const auto y_h = y_2 + dist_p_2_minus_p_h/dist_p_2_minus_p_4*(y_4-y_2);
    
    // ||P3 - Ph||
    const auto dist_p_3_minus_p_h = sqrt(a_2 * a_2 - dist_p_2_minus_p_h * dist_p_2_minus_p_h);

    // P3
    const auto x_3 = x_h + dist_p_3_minus_p_h/dist_p_2_minus_p_4 * (y_4 - y_2);
    const auto y_3 = y_h - dist_p_3_minus_p_h/dist_p_2_minus_p_4 * (x_4 - x_2);


    const auto h = sqrt(pow(x_3 - x_h, 2) + pow(y_3 - y_h, 2));
    const auto d = sqrt(pow(x_2 - x_4, 2) + pow(y_2 - y_4, 2));
    const auto b = dist_p_2_minus_p_h;

    // the derivatives delta_1_x_2 and delta_5_x_4 given in the paper are wrong (missing a minus)
    const auto delta_1_x_2 = -a_1 * sin(theta_1);
    const auto delta_1_y_2 = a_1 * cos(theta_1);

    const auto delta_5_x_4 = -a_4 * sin(theta_5);
    const auto delta_5_y_4 = a_4 * cos(theta_5);

    // yes, this needs to be 0
    const auto delta_1_y_4 = 0;
    const auto delta_1_x_4 = 0;
    const auto delta_5_y_2 = 0;
    const auto delta_5_x_2 = 0;

    const auto delta_1_d = ((x_4 - x_2) * (delta_1_x_4 - delta_1_x_2) + (y_4 - y_2) * (delta_1_y_4 - delta_1_y_2)) / d;
    const auto delta_5_d = ((x_4 - x_2) * (delta_5_x_4 - delta_5_x_2) + (y_4 - y_2) * (delta_5_y_4 - delta_5_y_2)) / d;
    
    const auto delta_1_b = delta_1_d - (delta_1_d * (a_2 * a_2 - a_3 * a_3 + d * d)) / (2 * d * d);
    const auto delta_5_b = delta_5_d - (delta_5_d * (a_2 * a_2 - a_3 * a_3 + d * d)) / (2 * d * d);

    const auto delta_1_h = -b * delta_1_b / h;
    const auto delta_5_h = -b * delta_5_b / h;

    const auto delta_1_x_h = delta_1_x_2 + (delta_1_b * d - delta_1_d * b) / (d * d) * (x_4 - x_2) + b/d * (delta_1_x_4 - delta_1_x_2);
    const auto delta_5_x_h = delta_5_x_2 + (delta_5_b * d - delta_5_d * b) / (d * d) * (x_4 - x_2) + b/d * (delta_5_x_4 - delta_5_x_2);

    const auto delta_1_y_h = delta_1_y_2 + (delta_1_b * d - delta_1_d * b) / (d * d) * (y_4 - y_2) + b/d * (delta_1_y_4 - delta_1_y_2);
    const auto delta_5_y_h = delta_5_y_2 + (delta_5_b * d - delta_5_d * b) / (d * d) * (y_4 - y_2) + b/d * (delta_5_y_4 - delta_5_y_2);

    const auto delta_1_x_3 = delta_1_x_h + h /d * (delta_1_y_4 - delta_1_y_2) + (delta_1_h * d - delta_1_d * h) / (d * d) * (y_4 - y_2);
    const auto delta_5_x_3 = delta_5_x_h + h /d * (delta_5_y_4 - delta_5_y_2) + (delta_5_h * d - delta_5_d * h) / (d * d) * (y_4 - y_2);
    
    const auto delta_1_y_3 = delta_1_y_h - h /d * (delta_1_x_4 - delta_1_x_2) - (delta_1_h * d - delta_1_d * h) / (d * d) * (x_4 - x_2);
    const auto delta_5_y_3 = delta_5_y_h - h /d * (delta_5_x_4 - delta_5_x_2) - (delta_5_h * d - delta_5_d * h) / (d * d) * (x_4 - x_2);

    // offset by left base and mirror coordinate system across x and y
    m_handleX = -(x_3 - c_leftBaseX);
    m_handleY = -y_3;

    // const auto rightElbowTotalAngle = atan((m_handleY - y_4) / (x_4 - m_handleX));
    // const auto leftElbowTotalAngle = atan((m_handleY - y_2) / (m_handleX - x_2));
    const auto rightElbowTotalAngle = -atan((y_3 - y_4) / (x_4 - x_3));
    const auto leftElbowTotalAngle = atan((y_3 - y_2) / (x_3 - x_2));

    m_pointingAngle =
        handleAngle +
        (encoderFlipped[c_globalHandleIndex]==1? -1 : 1)* //sign changes when encoder is flipped
        (c_handleMountedOnRightArm==1 ?
        (-rightElbowTotalAngle) :
        (leftElbowTotalAngle));

    // set jacobian matrix
    // PERFMON_START("[abbl] set jacobian matrix");
    m_jacobian[0][0] = delta_1_x_3;
    m_jacobian[0][1] = delta_5_x_3;
    m_jacobian[1][0] = delta_1_y_3;
    m_jacobian[1][1] = delta_5_y_3;
    // PERFMON_STOP("[abbl] set jacobian matrix");
    m_velocityEstimator.update(Vector2D(m_handleX, m_handleY), esp_timer_get_time());
    updateMove();
    inverseKinematics();
}

void Panto::startMove(const Vector2D target, const double speed, const double settleTimeout)
{
    m_move.start(Vector2D(m_handleX, m_handleY), target, speed, settleTimeout);
    m_isforceRendering = false;
    for (auto localIndex = 0; localIndex < c_dofCount - 1; ++localIndex)
    {
        m_previousDiff[localIndex] = NAN;
        m_derivative[localIndex] = 0.0;
        m_integral[localIndex] = 0.0;
    }
}

void Panto::setLinkageGains(const PidTuner::Gains gains)
{
    for (const auto globalIndex : {c_globalLeftIndex, c_globalRightIndex})
    {
        pidFactor[globalIndex][0] = gains.p;
        pidFactor[globalIndex][1] = gains.i;
        pidFactor[globalIndex][2] = gains.d;
    }
}

void Panto::finishPidCalibration(const PidCalibrationResult result)
{
    const auto gains = result == PidCalibrated ? m_tuner.best() : m_tuner.initial();
    setLinkageGains(gains);
    portENTER_CRITICAL(&m_moveMutex);
    m_pidCalibrationResult = result;
    m_pidCalibrationGains = gains;
    m_pidCalibrationBaseline = m_tuner.baselineScore();
    m_pidCalibrationScore = m_tuner.bestScore();
    m_pidCalibrationTrials = m_tuner.trials();
    portEXIT_CRITICAL(&m_moveMutex);
    m_tuner.cancel();
}

void Panto::updateMove()
{
    //update tweening delta micro here
    unsigned long now = micros();
    float tweening_dt = now - m_tweeningPrevtime;
    m_tweeningPrevtime = now;
    const auto dt = 0.000001 * tweening_dt;
    const auto handlePosition = Vector2D(m_handleX, m_handleY);

    portENTER_CRITICAL(&m_moveMutex);
    const auto command = m_moveCommand;
    const auto commandTarget = m_moveCommandTarget;
    m_moveCommand = NoMoveCommand;
    portEXIT_CRITICAL(&m_moveMutex);

    auto alreadyLanded = false;
    if (command != NoMoveCommand)
    {
        // only a repeat of the very same target counts as already landed
        m_landedTarget = command == StartMove && commandTarget == m_landedTarget ? m_landedTarget : Vector2D(NAN, NAN);
    }
    if (command != NoMoveCommand && m_tuner.active())
    {
        // anything else the host asks for ends the calibration, with the gains from before
        m_move.cancel();
        finishPidCalibration(PidCalibrationCanceled);
    }
    if (command != NoMoveCommand && m_homing.active())
    {
        // the same for the homing, the encoders stay as they are
        finishHoming(HomingCanceled);
    }
    if (command == StartHoming)
    {
        m_move.cancel();
        m_homing.start();
    }
    if (m_homing.active())
    {
        updateHoming(handlePosition, dt);
        return;
    }
    if (command != NoMoveCommand && m_goHome.active())
    {
        // anything else the host asks for replaces the way home, without a result
        m_goHome.cancel();
        m_move.cancel();
        m_isforceRendering = false;
        m_targetX = NAN;
        m_targetY = NAN;
    }
    if (command == StartGoHome)
    {
        m_move.cancel();
        m_goHome.start(Vector2D(homePosition[c_pantoIndex][0], homePosition[c_pantoIndex][1]));
    }
    if (m_goHome.active())
    {
        updateGoHome(handlePosition, dt);
        return;
    }
    if (command == CancelMove)
    {
        m_move.cancel();
    }
    else if (command == StartMove)
    {
        // The host sends the target again every frame while the handle follows an object (Unity SwitchTo). A running move
        // is retargeted; starting it over each time would keep the reference at the handle, so the handle wouldn't follow.
        const auto retargeted = m_move.retarget(handlePosition, commandTarget);
        // the handle already landed at this target and is still there: confirm it instead of engaging the motors again
        alreadyLanded = !retargeted && !m_move.active() && commandTarget == m_landedTarget &&
            (commandTarget - handlePosition).length() <= HandleMove::landingTolerance();
        if (!retargeted && !alreadyLanded)
        {
            startMove(commandTarget, m_tweeningSpeed);
        }
    }
    else if (command == StartPidCalibration)
    {
        m_move.cancel();
        const auto& pid = pidFactor[c_globalLeftIndex];
        // the middle of the workspace, scaled with the linkage, so that the test moves stay well within reach.
        // The workspace is centered on x = 0 (both handles close there), not between the bases of the asymmetric arms.
        const auto reach =
            (c_leftInnerLength + c_leftOuterLength + c_rightInnerLength + c_rightOuterLength) / 4;
        const auto center = Vector2D(
            0,
            (c_leftBaseY + c_rightBaseY) / 2 - c_pidCalibrationCenterDistance * reach);
        m_tuner.start({pid[0], pid[1], pid[2]}, center, c_pidCalibrationAmplitude * reach,
            c_pidCalibrationSpread * reach);
    }

    const auto isTuning = m_tuner.active();
    if (isTuning && !m_move.active())
    {
        Vector2D target;
        double speed;
        // after an unstable trial the motors stay released for a moment, so that the handle calms down
        if (!m_tuner.resting(dt) && m_tuner.nextMove(handlePosition, target, speed))
        {
            setLinkageGains(m_tuner.gains());
            startMove(target, speed, m_tuner.settleTimeout());
        }
    }

    auto status = m_move.update(handlePosition, dt);
    if (alreadyLanded)
    {
        status = HandleMove::Landed;
    }
    if (isTuning && status == HandleMove::Running &&
        !m_tuner.sample(handlePosition, m_move.reference(), dt))
    {
        // the candidate gains are unstable
        DPSerial::sendQueuedDebugLog("PID calibration of handle %i: trial aborted, the handle traveled too far "
            "(oscillation)", c_pantoIndex);
        m_move.cancel();
        status = HandleMove::Deviated;
    }
    else if (isTuning && status == HandleMove::Deviated)
    {
        DPSerial::sendQueuedDebugLog("PID calibration of handle %i: trial aborted, the handle left the path at "
            "(%.1f, %.1f)", c_pantoIndex, handlePosition.x, handlePosition.y);
    }

    if (status == HandleMove::Running)
    {
        const auto reference = m_move.reference();
        m_filteredX = reference.x;
        m_filteredY = reference.y;
    }
    else if (status == HandleMove::Landed || status == HandleMove::TimedOut || status == HandleMove::Deviated)
    {
        m_targetX = NAN;
        m_targetY = NAN;
        if (status != HandleMove::Landed)
        {
            m_targetAngle[c_localHandleIndex] = NAN;
        }
        if (isTuning)
        {
            // the moves of the calibration aren't reported to the host
            const auto trials = m_tuner.trials();
            m_tuner.moveEnded(status);
            if (m_tuner.trials() != trials)
            {
                const auto gains = m_tuner.lastTrialGains();
                DPSerial::sendQueuedDebugLog(
                    "PID calibration of handle %i, trial %i: P %.3f, D %.1f, score %.3f%s (best %.3f)",
                    c_pantoIndex, m_tuner.trials(), gains.p, gains.d, m_tuner.lastTrialScore(),
                    m_tuner.lastTrialStoppedEarly() ? " or more, stopped early" : "", m_tuner.bestScore());
            }
            if (m_tuner.status() == PidTuner::Finished || m_tuner.status() == PidTuner::Failed)
            {
                finishPidCalibration(m_tuner.status() == PidTuner::Finished ? PidCalibrated : PidCalibrationFailed);
            }
        }
        else
        {
            if (status == HandleMove::Landed)
            {
                m_landedTarget = m_move.target();
            }
            portENTER_CRITICAL(&m_moveMutex);
            m_moveResult = status;
            portEXIT_CRITICAL(&m_moveMutex);
        }
    }

    if (isTuning && !m_tuner.active())
    {
        portENTER_CRITICAL(&m_moveMutex);
        // a new move could have been requested in the meantime
        if (m_moveCommand == NoMoveCommand)
        {
            m_inTransition = false;
        }
        portEXIT_CRITICAL(&m_moveMutex);
    }
    else if (!isTuning && status != HandleMove::Running && status != HandleMove::Idle)
    {
        portENTER_CRITICAL(&m_moveMutex);
        if (m_moveCommand != StartMove && m_moveCommand != StartPidCalibration)
        {
            m_inTransition = false;
        }
        portEXIT_CRITICAL(&m_moveMutex);
    }
}

void Panto::updateHoming(const Vector2D handlePosition, const double dt)
{
    if (m_homing.startMoveNow())
    {
        // the sideways step, relative to where the handle got stuck: right even with wrong encoders
        m_targetX = NAN;
        m_targetY = NAN;
        startMove(m_homing.moveTarget(), c_homingMoveSpeed);
    }
    auto status = HandleMove::Idle;
    if (m_move.active())
    {
        status = m_move.update(handlePosition, dt);
        if (status == HandleMove::Running)
        {
            const auto reference = m_move.reference();
            m_filteredX = reference.x;
            m_filteredY = reference.y;
        }
    }
    m_homing.update(dt, handlePosition, status);
    if (!m_homing.active())
    {
        finishHoming(m_homing.status() == Homing::Homed ? Homed : HomingFailed);
        return;
    }
    if (m_homing.action() == Homing::Push)
    {
        // damped, so that the handle moves slowly and stops at a wall
        m_move.cancel();
        const auto force = m_homing.pushForce() - m_velocityEstimator.velocity() * c_homingDamping;
        m_isforceRendering = true;
        m_targetX = force.x;
        m_targetY = force.y;
    }
}

void Panto::updateGoHome(const Vector2D handlePosition, const double dt)
{
    if (m_goHome.startMoveNow())
    {
        m_targetX = NAN;
        m_targetY = NAN;
        startMove(m_goHome.approachTarget(), m_tweeningSpeed);
    }
    auto status = HandleMove::Idle;
    if (m_move.active())
    {
        status = m_move.update(handlePosition, dt);
        if (status == HandleMove::Running)
        {
            const auto reference = m_move.reference();
            m_filteredX = reference.x;
            m_filteredY = reference.y;
        }
    }
    m_goHome.update(dt, handlePosition, status);
    if (!m_goHome.active())
    {
        finishGoHome(m_goHome.result());
        return;
    }
    if (m_goHome.phase() == GoHome::Push)
    {
        // damped like the homing, so that the handle slides slowly into the gap and stops there
        m_move.cancel();
        const auto force = m_goHome.pushForce() - m_velocityEstimator.velocity() * c_homingDamping;
        m_isforceRendering = true;
        m_targetX = force.x;
        m_targetY = force.y;
    }
}

void Panto::finishGoHome(const GoHome::Result result)
{
    // the handle rests in the gap, the motors are released
    m_move.cancel();
    m_goHome.cancel();
    m_isforceRendering = false;
    m_targetX = NAN;
    m_targetY = NAN;
    m_targetAngle[c_localHandleIndex] = NAN;
    portENTER_CRITICAL(&m_moveMutex);
    m_moveResult =
        result == GoHome::Arrived ? HandleMove::Landed :
        result == GoHome::TimedOut ? HandleMove::TimedOut :
        HandleMove::Deviated;
    if (m_moveCommand == NoMoveCommand)
    {
        m_inTransition = false;
    }
    portEXIT_CRITICAL(&m_moveMutex);
}

void Panto::goHome()
{
    portENTER_CRITICAL(&m_moveMutex);
    m_moveCommand = StartGoHome;
    m_inTransition = true;
    portEXIT_CRITICAL(&m_moveMutex);
}

bool Panto::homeAngles(float& left, float& right) const
{
    return linkageAngles(Vector2D(homePosition[c_pantoIndex][0], homePosition[c_pantoIndex][1]), left, right);
}

void Panto::resetAngleOffset()
{
    m_angleOffset[c_localLeftIndex] = 0;
    m_angleOffset[c_localRightIndex] = 0;
    // the readings jump with the new zeros, that's no glitch
    m_jumpFilter[c_localLeftIndex].reset();
    m_jumpFilter[c_localRightIndex].reset();
}

void Panto::finishHoming(HomingResult result)
{
    m_move.cancel();
    m_isforceRendering = false;
    m_targetX = NAN;
    m_targetY = NAN;
    float correction[2] = {0, 0};
    const auto measured = m_homing.measured();
    if (result == Homed)
    {
        float realLeft;
        float realRight;
        float seenLeft;
        float seenRight;
        const auto real = Vector2D(homePosition[c_pantoIndex][0], homePosition[c_pantoIndex][1]);
        if (linkageAngles(real, realLeft, realRight) && linkageAngles(measured, seenLeft, seenRight))
        {
            correction[0] = realLeft - seenLeft;
            correction[1] = realRight - seenRight;
            for (auto& value : correction)
            {
                value = value > PI ? value - TWO_PI : value < -PI ? value + TWO_PI : value;
            }
        }
        else
        {
            result = HomingFailed;
        }
        if (fabs(correction[0]) > c_maxHomingCorrection || fabs(correction[1]) > c_maxHomingCorrection)
        {
            // that's not drift of the encoders, rather the handle wasn't in the gap
            result = HomingFailed;
        }
        if (result == Homed)
        {
            m_angleOffset[c_localLeftIndex] += correction[0];
            m_angleOffset[c_localRightIndex] += correction[1];
        }
    }
    m_homing.cancel();
    portENTER_CRITICAL(&m_moveMutex);
    m_homingResult = result;
    m_homingMeasured = measured;
    m_homingCorrection[0] = correction[0];
    m_homingCorrection[1] = correction[1];
    if (m_moveCommand == NoMoveCommand)
    {
        m_inTransition = false;
    }
    portEXIT_CRITICAL(&m_moveMutex);
}

void Panto::home()
{
    portENTER_CRITICAL(&m_moveMutex);
    m_moveCommand = StartHoming;
    m_inTransition = true;
    portEXIT_CRITICAL(&m_moveMutex);
}

Panto::HomingResult Panto::consumeHomingResult(Vector2D& measured, float& leftCorrection, float& rightCorrection)
{
    portENTER_CRITICAL(&m_moveMutex);
    const auto result = m_homingResult;
    measured = m_homingMeasured;
    leftCorrection = m_homingCorrection[0];
    rightCorrection = m_homingCorrection[1];
    m_homingResult = NoHomingResult;
    portEXIT_CRITICAL(&m_moveMutex);
    return result;
}

void Panto::inverseKinematics()
{
    const auto isMoving = m_move.active();
    if ((!isMoving && (isnan(m_targetX) || isnan(m_targetY))) ||
        (isMoving && m_move.resting() && !m_isforceRendering))
    {
        m_targetAngle[c_localLeftIndex] = NAN;
        m_targetAngle[c_localRightIndex] = NAN;
    }
    else if (m_isforceRendering)
    {
        // apply transformation J^T(-w), so that w is mirrored across x and y
        // forces in CCW direction
        auto forceL =
            m_jacobian[0][0] * -m_targetX +
            m_jacobian[1][0] * -m_targetY;

        auto forceR =
            m_jacobian[0][1] * -m_targetX +
            m_jacobian[1][1] * -m_targetY;

        // normalize to prevent clamping
        // max target force
        float m = max(abs(forceL), abs(forceR)) * forceFactor;
        // min allowed force
        float M = min(motor_powerLimitForce[c_globalIndexOffset + c_localLeftIndex], 
                     motor_powerLimitForce[c_globalIndexOffset + c_localRightIndex]);
        
        // Caution: m_targetAngle is a polar force vector, not actual angles
        if (m > M) {
            float s = M / m;
            m_targetAngle[c_localLeftIndex] = s * forceL;
            m_targetAngle[c_localRightIndex] = s * forceR;
        } else {
            m_targetAngle[c_localLeftIndex] = forceL;
            m_targetAngle[c_localRightIndex] = forceR;
        }
    }
    else
    {
        // position control
        const auto referenceX = isMoving ? m_filteredX : m_targetX;
        const auto referenceY = isMoving ? m_filteredY : m_targetY;
        float left;
        float right;
        linkageAngles(Vector2D(referenceX, referenceY), left, right);
        m_targetAngle[c_localLeftIndex] = left;
        m_targetAngle[c_localRightIndex] = right;
    }
};

bool Panto::linkageAngles(const Vector2D position, float& left, float& right) const
{
    const auto leftBaseToTargetX = position.x - c_leftBaseX;
    const auto leftBaseToTargetY = position.y - c_leftBaseY;
    const auto rightBaseToTargetX = position.x - c_rightBaseX;
    const auto rightBaseToTargetY = position.y - c_rightBaseY;
    const auto leftBaseToTargetSquared =
        leftBaseToTargetX * leftBaseToTargetX +
        leftBaseToTargetY * leftBaseToTargetY;
    const auto rightBaseToTargetSquared =
        rightBaseToTargetX * rightBaseToTargetX +
        rightBaseToTargetY * rightBaseToTargetY;
    const auto leftBaseToTargetLength =
        std::sqrt(leftBaseToTargetSquared);
    const auto rightBaseToTargetLength =
        std::sqrt(rightBaseToTargetSquared);

    const auto leftInnerAngleCos =
        (leftBaseToTargetSquared +
        c_leftInnerLengthSquaredMinusLeftOuterLengthSquared) /
        (c_leftInnerLengthDoubled * leftBaseToTargetLength);
    const auto rightInnerAngleCos =
        (rightBaseToTargetSquared +
        c_rightInnerLengthSquaredMinusRightOuterLengthSquared) /
        (c_rightInnerLengthDoubled * rightBaseToTargetLength);
    const auto leftInnerAngle = std::acos(leftInnerAngleCos);
    const auto rightInnerAngle = std::acos(rightInnerAngleCos);
    const auto leftOffsetAngle =
        std::atan2(leftBaseToTargetY, leftBaseToTargetX);
    const auto rightOffsetAngle =
        std::atan2(rightBaseToTargetY, rightBaseToTargetX);

    const auto leftAngle = leftOffsetAngle - leftInnerAngle;
    const auto rightAngle = rightOffsetAngle + rightInnerAngle;

    const float leftAngleInRange = ensureAngleRange(leftAngle);
    const float rightAngleInRange = ensureAngleRange(rightAngle);
    left = leftAngleInRange;
    right = rightAngleInRange;
    return !isnan(left) && !isnan(right);
}

void Panto::setMotor(
    const uint8_t& localIndex, const bool& dir, const float& power)
{
    const auto globalIndex = c_globalIndexOffset + localIndex;

    if(motorPwmPin[globalIndex] == dummyPin && motorPwmPinForwards[globalIndex] == dummyPin)
    {
        return;
    }

    const auto flippedDir = dir ^ motorFlipped[globalIndex];

    if(motorPwmPinForwards[globalIndex] != dummyPin)
    {
        if(!flippedDir) {
            ledcWrite(globalIndex+6, 0);//min(power, motorPowerLimit[globalIndex]) * PWM_MAX);
            ledcWrite(globalIndex, min(power,
            (m_isforceRendering) ? motor_powerLimitForce[globalIndex] : motorPowerLimit[globalIndex]) * PWM_MAX);
        }
        else {
            ledcWrite(globalIndex, 0);//min(power, motorPowerLimit[globalIndex]) * PWM_MAX);
            ledcWrite(globalIndex+6, min(power,
            (m_isforceRendering) ? motor_powerLimitForce[globalIndex] : motorPowerLimit[globalIndex]) * PWM_MAX);
        }
        return;
    }


    digitalWrite(motorDirAPin[globalIndex], flippedDir);
    digitalWrite(motorDirBPin[globalIndex], !flippedDir);
    ledcWrite(globalIndex, min(power, motorPowerLimit[globalIndex]) * PWM_MAX);
};

void Panto::readEncoders()
{
    #ifdef LINKAGE_ENCODER_USE_SPI
    for (auto localIndex = 0; localIndex < c_dofCount - 1; ++localIndex)
    {
        const auto globalIndex = c_globalIndexOffset + localIndex;

        // a raw 0 is treated as a failed read, keep the last value that wasn't 0
        const auto raw = m_angleAccessors[localIndex]();
        if (raw != 0)
        {
            m_actualAngleAccessors[localIndex] = raw;
        }

        // the homing corrects the angles of the encoders
        const float angle =
            encoderFlipped[globalIndex] * TWO_PI * m_actualAngleAccessors[localIndex] / encoderSteps[globalIndex] +
            m_angleOffset[localIndex];
        m_previousAngle[localIndex] = ensureAngleRange(angle);
        m_encoderRequestCount++;
        m_encoderRequestCounts[localIndex]++;

    }
    m_actuationAngle[c_localHandleIndex] =
        (m_encoder[c_localHandleIndex]) ?
        (encoderFlipped[c_globalHandleIndex] *
        (c_pantoIndex == 0 ? (handleEncodersInvertedUpper? -1 : 1) : (handleEncodersInvertedLower? -1 : 1))*
        TWO_PI * m_encoder[c_localHandleIndex]->read() /
        encoderSteps[c_globalHandleIndex]) :
        NAN;

    #else
    for (auto localIndex = 0; localIndex < c_dofCount; ++localIndex)
    {
        const auto globalIndex = c_globalIndexOffset + localIndex;
        m_actuationAngle[localIndex] =
            ensureAngleRange(
                (m_encoder[localIndex]) ?
                (encoderFlipped[globalIndex] *
                TWO_PI * m_encoder[localIndex]->read() /
                encoderSteps[globalIndex]) :
                NAN);
    }
    #endif



    m_previousAngle[c_localHandleIndex] = m_actuationAngle[c_localHandleIndex];
    m_actuationAngle[c_localHandleIndex] = fmod(m_actuationAngle[c_localHandleIndex], TWO_PI);
    for (auto localIndex = 0; localIndex < c_dofCount - 1; ++localIndex)
    {
        if(m_previousAngle[localIndex]==0)return;
    }
    // implausible jumps first, they can come in runs; then a sliding median, updated every frame: drops single
    // outliers while only delaying by one frame
    for (auto localIndex = 0; localIndex < c_dofCount - 1; ++localIndex)
    {
        const auto plausible = m_jumpFilter[localIndex].update(m_previousAngle[localIndex]);
        m_actuationAngle[localIndex] = m_angleFilter[localIndex].update(plausible);
    }
};

void Panto::actuateMotors()
{
    // once per frame: measured per motor, all but the first one would get a dt of almost 0
    unsigned long now = micros();
    float dt = max(static_cast<float>(now - m_prevTime), 1.0f);
    m_prevTime = now;
    for (auto localIndex = 0; localIndex < c_dofCount; ++localIndex)
    {
        if (isnan(m_targetAngle[localIndex]))
        {
            // free motor
            m_previousDiff[localIndex] = NAN;
            m_derivative[localIndex] = 0.0;
            setMotor(localIndex, false, 0);
        } else if (m_isforceRendering)
        {
            m_previousDiff[localIndex] = NAN;
            m_derivative[localIndex] = 0.0;
            setMotor(
                localIndex,
                m_targetAngle[localIndex] < 0,
                fabs(m_targetAngle[localIndex]) * forceFactor);
        } else
        {
            auto error =
                m_targetAngle[localIndex] - m_actuationAngle[localIndex];
            if (localIndex == c_localHandleIndex)
            {
                // Linkage offsets handle
                error -=
                    c_handleMountedOnRightArm ?
                    m_rightInnerAngle :
                    m_leftInnerAngle;
                if (error > PI)
                {
                    error -= TWO_PI;
                }
                else if (error < -PI)
                {
                    error += TWO_PI;
                }
                if(encoderFlipped[c_globalHandleIndex]==1) error*=-1;
            }
            // Power: PID. All terms are signed, so that the derivative can brake the handle
            m_integral[localIndex] = constrain(m_integral[localIndex] + error * dt, -0.5f, 0.5f);
            // no derivative kick when the motor just got engaged
            const auto previousError = isnan(m_previousDiff[localIndex]) ? error : m_previousDiff[localIndex];
            m_derivative[localIndex] += c_derivativeFilter * ((error - previousError) / dt - m_derivative[localIndex]);
            m_previousDiff[localIndex] = error;
            const auto globalIndex = c_globalIndexOffset + localIndex;
            const auto& pid = pidFactor[globalIndex];
            const auto power =
                pid[0] * error +
                pid[1] * m_integral[localIndex] +
                pid[2] * m_derivative[localIndex];
            setMotor(localIndex, power < 0, fabs(power));
        }
    }
};

void Panto::disengageMotors()
{
    for (auto localIndex = 0; localIndex < c_dofCount; ++localIndex)
    {
        m_targetAngle[localIndex] = NAN;
        setMotor(localIndex, false, 0);
    }
    m_targetX = NAN;
    m_targetY = NAN;
};

Panto::Panto(uint8_t pantoIndex)
: c_pantoIndex(pantoIndex)
, c_globalIndexOffset(c_pantoIndex * c_dofCount)
, c_globalLeftIndex(c_globalIndexOffset + c_localLeftIndex)
, c_globalRightIndex(c_globalIndexOffset + c_localRightIndex)
, c_globalHandleIndex(c_globalIndexOffset + c_localHandleIndex)
, c_leftInnerLength(linkageInnerLength[c_globalLeftIndex])
, c_rightInnerLength(linkageInnerLength[c_globalRightIndex])
, c_leftOuterLength(linkageOuterLength[c_globalLeftIndex])
, c_rightOuterLength(linkageOuterLength[c_globalRightIndex])
, c_leftInnerLengthDoubled(2 * c_leftInnerLength)
, c_rightInnerLengthDoubled(2 * c_rightInnerLength)
, c_leftInnerLengthSquared(c_leftInnerLength * c_leftInnerLength)
, c_rightInnerLengthSquared(c_rightInnerLength * c_rightInnerLength)
, c_leftOuterLengthSquared(c_leftOuterLength * c_leftOuterLength)
, c_rightOuterLengthSquared(c_rightOuterLength * c_rightOuterLength)
, c_leftInnerLengthSquaredMinusLeftOuterLengthSquared(
    c_leftInnerLengthSquared - c_leftOuterLengthSquared)
, c_rightInnerLengthSquaredMinusRightOuterLengthSquared(
    c_rightInnerLengthSquared - c_rightOuterLengthSquared)
, c_leftOuterLengthSquaredMinusRightOuterLengthSquared(
    c_leftOuterLengthSquared - c_rightOuterLengthSquared)
, c_handleMountedOnRightArm(linkageHandleMount[c_globalHandleIndex] == 1)
, c_leftBaseX(linkageBaseX[c_globalLeftIndex])
, c_leftBaseY(linkageBaseY[c_globalLeftIndex])
, c_rightBaseX(linkageBaseX[c_globalRightIndex])
, c_rightBaseY(linkageBaseY[c_globalRightIndex])
{
    m_targetX = NAN;
    m_targetY = NAN;
    std::copy(std::begin(encoderStepsFallback), std::end(encoderStepsFallback), encoderSteps);




    for (auto localIndex = 0; localIndex < c_dofCount; ++localIndex)
    {
        const auto globalIndex = c_globalIndexOffset + localIndex;
        m_actuationAngle[localIndex] = setupAngle[globalIndex] * TWO_PI;
        m_targetAngle[localIndex] = NAN;
        m_previousDiff[localIndex] = NAN;
        m_derivative[localIndex] = 0.0;
        m_integral[localIndex] = 0.0;
        if (encoderAPin[globalIndex] != dummyPin &&
            encoderBPin[globalIndex] != dummyPin)
        {
            m_encoder[localIndex] = new Encoder(
                encoderAPin[globalIndex], encoderBPin[globalIndex]);
        }
        else
        {
            m_encoder[localIndex] = NULL;
        }

        // we don't need additional checks aroud these - if the dummyPin is set properly, the ESP lib will check this anyway
        pinMode(encoderIndexPin[globalIndex], INPUT);
        pinMode(motorDirAPin[globalIndex], OUTPUT);
        pinMode(motorDirBPin[globalIndex], OUTPUT);

        if(motorPwmPinForwards[globalIndex] == dummyPin) {
            pinMode(motorPwmPin[globalIndex], OUTPUT);

            ledcSetup(globalIndex, c_ledcFrequency, c_ledcResolution);
            ledcAttachPin(motorPwmPin[globalIndex], globalIndex);
        }

        if(motorPwmPin[globalIndex] == dummyPin && motorPwmPinForwards[globalIndex] != dummyPin) {
            pinMode(motorPwmPinForwards[globalIndex], OUTPUT);
            pinMode(motorPwmPinBackwards[globalIndex], OUTPUT);

            // TODO: initiate the PWM channels independent from globalIndex
            ledcSetup(globalIndex, c_ledcFrequency, c_ledcResolution);
            ledcSetup(globalIndex+6, c_ledcFrequency, c_ledcResolution);

            //DPSerial::sendInstantDebugLog("attaching gi %i to pwm %i and pwm %i\n", globalIndex, motorPwmPinForwards[globalIndex], motorPwmPinBackwards[globalIndex]);

            ledcAttachPin(motorPwmPinForwards[globalIndex], globalIndex);
            ledcAttachPin(motorPwmPinBackwards[globalIndex], globalIndex+6);

            ledcWrite(globalIndex, 0.1*PWM_MAX);
            delay(10);
            ledcWrite(globalIndex, 0);
            delay(10);
            ledcWrite(globalIndex+6, 0.1*PWM_MAX);
            delay(10);
            ledcWrite(globalIndex+6, 0);
            /*
            ledcWrite(globalIndex, 0.2*PWM_MAX);
            delay(2000);
            ledcWrite(globalIndex, 0);
            */

        }
        // TODO: Calibration
        // Use encoder index pin and actuate the motors to reach it
        setMotor(localIndex, false, 0);
    }
    //Kalman
    setKalman();
};

void Panto::setKalman() {
    // time evolution matrix (whatever... it will be updated inloop)
    K.F = {1.0, 0.0, 0.0,0.0,
           0.0, 1.0, 0.0, 0.0,
           0.0, 0.0, 1.0, 0.0,
           0.0, 0.0, 0.0, 1.0};

    // measurement matrix n the position (e.g. GPS) and acceleration (e.g. accelerometer)
    K.H = {1.0, 0.0, 0.0, 0.0,
           0.0, 1.0, 0.0, 0.0};
    // measurement covariance matrix
    K.R = {n_p*n_p,   0.0,
           0.0, n_a*n_a};
    // model covariance matrix
    K.Q = {1.0, 0.0, 0.0,0.0,
                0.0, 1.0, 0.0, 0.0,
                0.0, 0.0, 1.0, 0.0,
                0.0, 0.0, 0.0, 1.0};
    state.Fill(0.0);
    obs.Fill(0.0);

}

// void Panto::calibrateEncoders(){
//     #ifdef LINKAGE_ENCODER_USE_SPI
//     for (auto localIndex = 0; localIndex < c_dofCount - 1; ++localIndex)
//     {
//         //Write encoder values to EEPROM
//         EEPROM.writeInt((3*c_pantoIndex*sizeof(uint32_t)+localIndex*sizeof(uint32_t)),m_angleAccessors[localIndex]());
//     }
//     #endif
// }

void Panto::resetActuationAngle(){
   m_actuationAngle[c_localHandleIndex] = setupAngle[c_globalHandleIndex] * TWO_PI;
}

bool Panto::getCalibrationState(){
    return m_isCalibrating;
}

void Panto::calibratePanto(){
    m_isCalibrating = true;
}

void Panto::calibrationEnd()
{
    for (auto localIndex = 0; localIndex < 3; ++localIndex)
    {
        if (m_encoder[localIndex]) // only for handle encoders
        {
            const auto globalIndex = c_globalIndexOffset + localIndex;
            m_encoder[localIndex]->write(
                m_actuationAngle[localIndex] /
                (TWO_PI) *
                encoderSteps[globalIndex]);
        }
    }
    resetActuationAngle();
    m_isCalibrating = false;
};

float Panto::getActuationAngle(const uint8_t localIndex) const
{
    return m_actuationAngle[localIndex];
};

Vector2D Panto::getPosition() const
{
    return Vector2D(m_handleX, m_handleY);
};

Vector2D Panto::getVelocity() const
{
    return m_velocityEstimator.velocity();
};

float Panto::getRotation() const
{
    return m_pointingAngle;
};

void Panto::setAngleAccessor(
    const uint8_t localIndex,
    const AngleAccessor accessor)
{
    m_angleAccessors[localIndex] = accessor;
};

void Panto::setHandleEncoderParameters(
    const uint32_t handleEncoderStepsUpper,
    const uint32_t handleEncoderStepsLower,
    const bool isInvertedUpper,
    const bool isInvertedLower
)
{
    encoderSteps[2] = handleEncoderStepsUpper;
    encoderSteps[5] = handleEncoderStepsLower;
    handleEncodersInvertedUpper = isInvertedUpper;
    handleEncodersInvertedLower = isInvertedLower;
};

void Panto::setTarget(const Vector2D target, const bool isForceRendering)
{
    m_isforceRendering = isForceRendering;
    m_targetX = target.x;
    m_targetY = target.y;
    inverseKinematics();
};

void Panto::moveTo(const Vector2D target)
{
    portENTER_CRITICAL(&m_moveMutex);
    m_moveCommand = StartMove;
    m_moveCommandTarget = target;
    m_inTransition = true;
    portEXIT_CRITICAL(&m_moveMutex);
};

void Panto::stopMoveAtWall()
{
    if (!m_move.active() || m_tuner.active() || m_homing.active())
    {
        return;
    }
    // on the way home, the approach move ran into a wall: that ends the way home as well
    m_goHome.cancel();
    m_move.cancel();
    m_targetX = NAN;
    m_targetY = NAN;
    m_targetAngle[c_localHandleIndex] = NAN;
    portENTER_CRITICAL(&m_moveMutex);
    m_moveResult = HandleMove::Deviated;
    if (m_moveCommand == NoMoveCommand)
    {
        m_inTransition = false;
    }
    portEXIT_CRITICAL(&m_moveMutex);
}

void Panto::cancelMove()
{
    portENTER_CRITICAL(&m_moveMutex);
    m_moveCommand = CancelMove;
    m_inTransition = false;
    portEXIT_CRITICAL(&m_moveMutex);
};

void Panto::resumeMove()
{
    if (m_move.active() && m_moveCommand != CancelMove)
    {
        m_isforceRendering = false;
        inverseKinematics();
    }
};

void Panto::calibratePid()
{
    portENTER_CRITICAL(&m_moveMutex);
    m_moveCommand = StartPidCalibration;
    m_inTransition = true;
    portEXIT_CRITICAL(&m_moveMutex);
};

Panto::PidCalibrationResult Panto::consumePidCalibrationResult(
    PidTuner::Gains& gains, double& baselineScore, double& score, int& trials)
{
    portENTER_CRITICAL(&m_moveMutex);
    const auto result = m_pidCalibrationResult;
    gains = m_pidCalibrationGains;
    baselineScore = m_pidCalibrationBaseline;
    score = m_pidCalibrationScore;
    trials = m_pidCalibrationTrials;
    m_pidCalibrationResult = NoPidCalibrationResult;
    portEXIT_CRITICAL(&m_moveMutex);
    return result;
};

void Panto::setLinkagePid(const float p, const float i, const float d)
{
    setLinkageGains({p, i, d});
};

HandleMove::Status Panto::consumeMoveResult()
{
    portENTER_CRITICAL(&m_moveMutex);
    const auto result = m_moveResult;
    m_moveResult = HandleMove::Idle;
    portEXIT_CRITICAL(&m_moveMutex);
    return result;
};

void Panto::setSpeed(const float _speed){
    m_tweeningSpeed = _speed;
}

void Panto::setRotation(const float rotation)
{
    m_targetAngle[c_localHandleIndex] = rotation;
};

const JumpFilter& Panto::jumpFilter(const uint8_t localIndex) const
{
    return m_jumpFilter[localIndex];
}

uint32_t Panto::consumeRejectedJumps(const uint8_t localIndex)
{
    return m_jumpFilter[localIndex].consumeRejected();
}

int Panto::getEncoderErrorCount(){
    int res= m_encoderErrorCount;
    m_encoderErrorCount =0;
    return res;
}

int Panto::getEncoderErrorCounts(int i){
    int res= m_encoderErrorCounts[i];
    m_encoderErrorCounts[i] =0;
    return res;
}
int Panto::getEncoderRequests(){
    int res= m_encoderRequestCount;
    m_encoderRequestCount =0;
    return res;
}

int Panto::getEncoderRequestsCounts(int i){
    int res= m_encoderRequestCounts[i];
    m_encoderRequestCounts[i] =0;
    return res;
}

uint8_t Panto::getPantoIndex(){
    return c_pantoIndex;
}

void Panto::setInTransition(bool inTransition){
    m_inTransition = inTransition;
}

bool Panto::getInTransition(){
    return m_inTransition;
}

bool Panto::getIsFrozen(){
    return m_isFrozen;
}
void Panto::setIsFrozen(bool isFrozen){
    m_isFrozen = isFrozen;
}
