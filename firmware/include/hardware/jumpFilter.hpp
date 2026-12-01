#pragma once

#include <cstdint>

// Drops readings of an arm encoder that jump further than the arm can turn in one frame. Corrupted SPI readings can
// pass the parity check (it only catches an odd number of flipped bits), and while the motors run they come in runs
// of several frames, which the median of 3 lets through. Some even stay at the same wrong value for a few frames.
// After the encoder zeros were set, the filter is reset. Should a real jump get here anyway, it is taken once
// c_confirmCount readings in a row agree with each other.
class JumpFilter
{
public:
    static constexpr float c_maxStep = 0.05f; // rad per frame, about 3 degrees; at 1 to 2 ms per frame far above
                                              // what the arms can do
    static constexpr int c_confirmCount = 20; // frames, about 30 ms

private:
    float m_accepted = 0;
    float m_candidate = 0;
    int m_count = 0;
    bool m_filled = false;
    uint32_t m_rejected = 0;
    float m_lastRejected = 0;
    float m_lastRejectedAgainst = 0;

public:
    // angle in rad, returns the last plausible one
    float update(float angle);
    void reset();
    // readings dropped since the last call
    uint32_t consumeRejected();
    // the last dropped reading and the plausible one it was compared to, in rad
    float lastRejected() const;
    float lastRejectedAgainst() const;
};
