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
        std::vector<uint16_t> startPositions(numberOfSpiEncoders);
        #endif
        for (auto i = 0; i < pantoCount; ++i)
        {
            pantos[i].calibrationEnd();
        }
    }
    PERFMON_STOP("[d] Calibrate Pantos");
}
