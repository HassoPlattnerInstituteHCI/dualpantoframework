#include "physicsMain.hpp"

#include "hardware/panto.hpp"
#include "hardware/spiEncoderChain.hpp"
#include "physics/pantoPhysics.hpp"
#include "tasks/taskRegistry.hpp"
#include "utils/performanceMonitor.hpp"
#include "utils/framerateLimiter.hpp"
#include "utils/serial.hpp"
#include "hardware/calibration.hpp"

FramerateLimiter spiErrorLimiter = FramerateLimiter::fromSeconds(1);

#ifdef LINKAGE_ENCODER_USE_SPI
SPIEncoderChain* spi;
#endif

#ifdef LINKAGE_ENCODER_USE_SPI
// 0xA5: the user holds both handles in the gap of their home position. The zeros of the linkage encoders are set so
// that the firmware sees them exactly at homePosition, and saved, so that they are used after a restart as well.
static void setHome()
{
    std::vector<uint16_t> positions(numberOfSpiEncoders, 0);
    for (auto i = 0; i < pantoCount; ++i)
    {
        float angles[2];
        if (!pantos[i].homeAngles(angles[0], angles[1]))
        {
            DPSerial::sendQueuedDebugLog("Set home: the home position of handle %i is out of reach, check homePosition", i);
            return;
        }
        for (auto j = 0; j < 2; ++j)
        {
            const auto globalIndex = i * 3 + j;
            const auto index = encoderSpiIndex[globalIndex];
            if (index >= numberOfSpiEncoders)
            {
                continue;
            }
            // the inverse of Panto::readEncoders
            const auto steps = (long)encoderStepsFallback[globalIndex];
            auto raw = lround(encoderFlipped[globalIndex] * angles[j] / TWO_PI * steps) % steps;
            if (raw < 0)
            {
                raw += steps;
            }
            // a raw 0 counts as a failed read, a step off doesn't matter
            positions[index] = raw == 0 ? 1 : raw;
        }
    }

    const auto zeros = spi->setPosition(positions);
    for (auto i = 0; i < pantoCount; ++i)
    {
        pantos[i].resetAngleOffset();
    }

    CalibrationData cd = calibrationDataExists() ?
        loadCalibrationData() :
        CalibrationData{0, 0, 0, 0, encoderStepsFallback[2], encoderStepsFallback[5], false, false};
    cd.zero_1 = zeros[0];
    cd.zero_2 = zeros[1];
    cd.zero_3 = zeros[2];
    cd.zero_4 = zeros[3];
    saveCalibrationData(cd);
    DPSerial::sendQueuedDebugLog("Home set and saved, encoder zeros %u %u %u %u",
        cd.zero_1, cd.zero_2, cd.zero_3, cd.zero_4);
}
#endif

void physicsSetup()
{
    #ifdef LINKAGE_ENCODER_USE_SPI
    spi = new SPIEncoderChain(numberOfSpiEncoders);
    #endif

    for (auto i = 0; i < pantoCount; ++i)
    {
        pantos.emplace_back(i);
    }
    delay(1000);

    xTaskNotifyGive(Tasks.at("I/O").getHandle());

    #ifdef LINKAGE_ENCODER_USE_SPI
    std::vector<uint16_t> startPositions(numberOfSpiEncoders);
    #endif
    EEPROM.begin(sizeof(uint32_t)*numberOfSpiEncoders); // is this needed?

    //calibrateEncoders; Comment if not needed
    // for (auto i = 0; i < pantoCount; ++i)
    // { pantos[i].calibrateEncoders(i);}

    CalibrationData cd = loadCalibrationData();

    for (auto i = 0; i < pantoCount; ++i)
    {
        pantos[i].calibrationEnd(); //calibrating only handle pulse encoder
        #ifdef LINKAGE_ENCODER_USE_SPI
        for (auto j = 0; j < 3; ++j) // three encoders
        {
            auto index = encoderSpiIndex[i * 3 + j];
            if(index != 0xffffffff) // excluding it / me handle.
            {
                startPositions[index] =
                ((uint16_t)(pantos[i].getActuationAngle(j) /
                (TWO_PI) *
                encoderStepsFallback[i * 3 + j]) & 0x3fff);
                pantos[i].setAngleAccessor(j, spi->getAngleAccessor(index));
            }
            if (calibrationDataExists())
            {
                pantos[i].setHandleEncoderParameters(cd.encoder_steps_upper, cd.encoder_steps_lower, cd.inversed_upper, cd.inversed_lower);
            } 
        }
        #endif
    }
    #ifdef LINKAGE_ENCODER_USE_SPI
    if (calibrationDataExists())
    {
        std::vector<uint16_t> zero_vector = {cd.zero_1, cd.zero_2, cd.zero_3, cd.zero_4};
        spi->setZero(zero_vector);
    }else
    {
        spi->setPosition(startPositions);
    }
    
    #endif

    for (auto i = 0; i < pantoCount; ++i)
    {
        PidCalibrationData pid;
        if (loadPidCalibrationData(i, pid))
        {
            pantos[i].setLinkagePid(pid.p, pid.i, pid.d);
            DPSerial::sendQueuedDebugLog("Using calibrated PID for handle %i: P %.3f, I %.3f, D %.1f", i, pid.p, pid.i, pid.d);
        }
    }

    for (unsigned char i = 0; i < pantoCount; ++i)
    {
        pantoPhysics.emplace_back(&pantos[i]);
        ContactCalibrationData contact;
        if (loadContactCalibrationData(i, contact))
        {
            pantoPhysics[i].godObject()->setContactParameters(contact.stiffness, contact.damping, -1);
            DPSerial::sendQueuedDebugLog("Using calibrated contact for handle %i: stiffness %.3f, damping %.5f",
                i, contact.stiffness, contact.damping);
        }
    }
}

void physicsLoop()
{
    PERFMON_START("[a] Read encoders");
    // PERFMON_START("[aa] Query SPI");
    #ifdef LINKAGE_ENCODER_USE_SPI
    spi->update();
    #endif
    // PERFMON_STOP("[aa] Query SPI");

    // PERFMON_START("[ab] Calculation loop");
    for (auto i = 0; i < pantoCount; ++i)
    {
        // PERFMON_START("[aba] Actually read");
        pantos[i].readEncoders();
        // PERFMON_STOP("[aba] Actually read");
        PERFMON_START("[abb] Calc fwd kinematics");
        pantos[i].forwardKinematics();
        PERFMON_STOP("[abb] Calc fwd kinematics");
    }
    // PERFMON_STOP("[ab] Calculation loop");
    PERFMON_STOP("[a] Read encoders");

    PERFMON_START("[b] Calculate physics");
    for (auto i = 0; i < pantoCount; ++i)
    {
        pantoPhysics[i].step();
    }
    PERFMON_STOP("[b] Calculate physics");

    PERFMON_START("[c] Actuate motors");
    for (auto i = 0; i < pantoCount; ++i)
    {
        pantos[i].actuateMotors();
    }
    PERFMON_STOP("[c] Actuate motors");

    if(spiErrorLimiter.step()) {
        #ifdef LINKAGE_ENCODER_USE_SPI
        // only when there were errors, so the log doesn't fill up
        if (spi->getErrors() > 0)
        {
            DPSerial::sendQueuedDebugLog(
                "SPI errors (rejected readings) per encoder in the last second, parity/flag of reads: "
                "0: %u/%u of %u, 1: %u/%u of %u, 2: %u/%u of %u, 3: %u/%u of %u",
                spi->getParityErrors(0), spi->getFlagErrors(0), spi->getReads(0),
                spi->getParityErrors(1), spi->getFlagErrors(1), spi->getReads(1),
                spi->getParityErrors(2), spi->getFlagErrors(2), spi->getReads(2),
                spi->getParityErrors(3), spi->getFlagErrors(3), spi->getReads(3));
        }
        spi->resetErrors();
        #endif
        uint32_t jumps[4] = {0, 0, 0, 0};
        uint32_t jumpCount = 0;
        auto worst = 0;
        for (auto i = 0; i < pantoCount && i < 2; ++i)
        {
            for (auto j = 0; j < 2; ++j)
            {
                jumps[i * 2 + j] = pantos[i].consumeRejectedJumps(j);
                jumpCount += jumps[i * 2 + j];
                worst = jumps[i * 2 + j] > jumps[worst] ? i * 2 + j : worst;
            }
        }
        if (jumpCount > 0)
        {
            const auto& filter = pantos[worst / 2].jumpFilter(worst % 2);
            DPSerial::sendQueuedDebugLog(
                "Implausible encoder jumps dropped in the last second, handle 0 left/right: %u/%u, handle 1: %u/%u. "
                "Last of handle %i %s: read %.4f rad instead of %.4f",
                jumps[0], jumps[1], jumps[2], jumps[3], worst / 2, worst % 2 == 0 ? "left" : "right",
                filter.lastRejected(), filter.lastRejectedAgainst());
        }
        // DPSerial::sendQueuedDebugLog("SPI Errors: %i out of %i requests", spi->getErrors(), spi->getRequests());
        // for(int i=0; i < 2; i++){
        // DPSerial::sendQueuedDebugLog("Encoder Errors panto[0][%i]: %i out of %i requests",i,
        //     pantos[0].getEncoderErrorCounts(i), pantos[0].getEncoderRequestsCounts(i));
        // }
        // for(int i=0; i < 2; i++){
        // DPSerial::sendQueuedDebugLog("Encoder Errors panto[1][%i]: %i out of %i requests",i,
        //     pantos[1].getEncoderErrorCounts(i), pantos[1].getEncoderRequestsCounts(i));
        // }
        // spi->resetErrors();
    }

    PERFMON_START("[d] Calibrate Pantos");
    bool flag = false;
    for(auto i = 0; i < pantoCount; ++i){
        if(pantos[i].getCalibrationState()){
            flag = true;
            break;
        }
    }
    if(flag){
        #ifdef LINKAGE_ENCODER_USE_SPI
        setHome();
        #endif
        for (auto i = 0; i < pantoCount; ++i)
        {
            pantos[i].calibrationEnd();
        }
    }
    PERFMON_STOP("[d] Calibrate Pantos");
}
