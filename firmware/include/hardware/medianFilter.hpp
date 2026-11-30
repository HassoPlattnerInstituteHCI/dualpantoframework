#pragma once

#include <cstdint>

// Sliding median over the last 3 samples. It drops single outliers of an encoder
// while delaying the signal by only one sample, and gives a new value for every sample.
class MedianFilter
{
private:
    static const uint8_t c_length = 3;
    float m_history[c_length];
    uint8_t m_index = 0;
    bool m_filled = false;
public:
    // adds the sample and returns the median of the last 3 samples
    float update(float sample);
    // forgets the history, the next sample fills it
    void reset();
};
