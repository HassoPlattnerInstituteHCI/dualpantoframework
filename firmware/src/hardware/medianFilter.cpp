#include "hardware/medianFilter.hpp"

#include <algorithm>

float MedianFilter::update(float sample)
{
    if (!m_filled)
    {
        // the first sample fills the history, so that the filter doesn't start from garbage
        std::fill(m_history, m_history + c_length, sample);
        m_filled = true;
    }
    m_history[m_index] = sample;
    m_index = (m_index + 1) % c_length;

    const auto a = m_history[0];
    const auto b = m_history[1];
    const auto c = m_history[2];
    return std::max(std::min(a, b), std::min(std::max(a, b), c));
}

void MedianFilter::reset()
{
    m_index = 0;
    m_filled = false;
}
