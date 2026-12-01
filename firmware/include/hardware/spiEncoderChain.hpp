#pragma once

#include <SPI.h>
#include <vector>

#include "hardware/angleAccessor.hpp"
#include "hardware/spiEncoder.hpp"

class SPIEncoderChain
{
private:
    // Hz, the most the AS5047 allows. 2 MHz gave about 5 times more corrupted readings next to the running motors,
    // the longer transfer catches more of their switching.
    static constexpr uint32_t c_clock = 10000000;
    SPISettings m_settings;
    SPIClass m_spi;
    uint32_t m_numberOfEncoders;
    std::vector<SPIEncoder> m_encoders;
    std::vector<uint16_t> m_values;
    std::vector<uint16_t> m_zeros;
    uint32_t errors = 0;
    uint32_t requests = 0;
    uint8_t m_maxTries = 4;
    // per encoder, since the last resetErrors()
    uint32_t m_reads[4] = {0, 0, 0, 0};
    uint32_t m_parityErrors[4] = {0, 0, 0, 0};
    uint32_t m_flagErrors[4] = {0, 0, 0, 0};
    // the encoders keep their error flag until the error register is read
    void clearErrorFlags(int channel);
    uint8_t m_currentTry = 0;
    // static const uint32_t c_hspiSsPin = 15;

    static const uint32_t c_hspiSsPin1 = 15;
    static const uint32_t c_hspiSsPin2 = 5;
    static const uint16_t c_nop = 0x0;
    static const uint16_t c_clearError = 0x4001;
    static const uint16_t c_readAngle = 0xFFFF;
    static const uint16_t c_dataMask = 0x3FFF;

    void begin();
    void end();
    std::vector<uint16_t> getZero();
    void transfer(uint16_t transmission);
public:
    SPIEncoderChain(uint32_t numberOfEncoders);
    void update(int channel);
    void update();
    void clearError();
    void setZero();
    bool needsZero();
    void wakeUp();
    void __setZeros();
    // sets the zeros of the encoders so that they read positions now, returns the new zeros
    std::vector<uint16_t> setPosition(std::vector<uint16_t> positions);
    uint32_t getErrors();
    uint32_t getRequests();
    uint32_t getReads(uint32_t index);
    uint32_t getParityErrors(uint32_t index);
    uint32_t getFlagErrors(uint32_t index);
    void resetErrors();
    AngleAccessor getAngleAccessor(uint32_t index);
    void setZero(std::vector<uint16_t> newZero);
};