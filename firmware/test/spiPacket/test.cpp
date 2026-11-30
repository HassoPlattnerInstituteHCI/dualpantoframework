// Host test for the check of the encoder readings, it doesn't need a device. Run from the firmware directory:
// g++ -std=c++11 -Iinclude -Itest/hapticGraph test/spiPacket/test.cpp src/hardware/spiPacket.cpp -o /tmp/spiPacketTest && /tmp/spiPacketTest

#include <cstdio>
#include <initializer_list>

#include "hardware/spiPacket.hpp"

static int failures = 0;

#define CHECK(condition)                                                 \
    if (!(condition))                                                    \
    {                                                                    \
        printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
        failures++;                                                      \
    }

// the frame an AS5047 sends: even parity over all 16 bits, bit 14 the error flag, 14 bits of data
static uint16_t frame(uint16_t data, bool flag)
{
    uint16_t value = (data & 0x3FFF) | (flag ? 0x4000 : 0);
    auto ones = 0;
    for (auto i = 0; i < 15; ++i)
    {
        ones += (value >> i) & 1;
    }
    return value | ((ones % 2) ? 0x8000 : 0);
}

static void testValidReadingsAreAccepted()
{
    for (uint32_t data = 0; data <= 0x3FFF; data += 7)
    {
        const SPIPacket packet(frame(data, false));
        CHECK(packet.isValidResponse());
        CHECK(packet.m_data == data);
    }
}

static void testEveryFlippedBitIsRejected()
{
    for (uint16_t data : {0x0001, 0x1234, 0x2AAA, 0x3FFE})
    {
        const auto good = frame(data, false);
        for (auto bit = 0; bit < 16; ++bit)
        {
            const SPIPacket packet(good ^ (1 << bit));
            CHECK(!packet.isValidResponse());
        }
    }
}

static void testErrorFlagIsRejected()
{
    const SPIPacket packet(frame(0x1234, true));
    CHECK(packet.m_valid); // the parity is right
    CHECK(!packet.isValidResponse());
}

// MISO stuck high: the parity happens to be right, but the error flag is set. Without checking the flag
// this would be an angle of 359.98 degrees.
static void testStuckHighLineIsRejected()
{
    const SPIPacket packet(0xFFFF);
    CHECK(packet.m_valid);
    CHECK(!packet.isValidResponse());
}

static void testPacketsWeSendHaveTheRightParity()
{
    CHECK(SPIPacket(false, 0x1234).m_transmission == frame(0x1234, false));
    CHECK(SPIPacket(true, 0x3FFF).m_transmission == 0xFFFF); // the read angle command
    CHECK(SPIPacket(true, 0x0001).m_transmission == 0x4001); // the read error register command
}

int main()
{
    testValidReadingsAreAccepted();
    testEveryFlippedBitIsRejected();
    testErrorFlagIsRejected();
    testStuckHighLineIsRejected();
    testPacketsWeSendHaveTheRightParity();

    if (failures == 0)
    {
        printf("All tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
