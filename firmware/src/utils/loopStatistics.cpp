#include "utils/loopStatistics.hpp"

#include <algorithm>

void LoopStatistics::start(uint64_t now)
{
    m_lastLoopTime = now;
    take();
}

void LoopStatistics::loopEnded(uint64_t now)
{
    const auto period = now - m_lastLoopTime;
    const auto clamped = static_cast<uint32_t>(std::min<uint64_t>(period, UINT32_MAX));
    m_lastLoopTime = now;
    ++m_loops;
    m_periodSum += period;
    m_periodMin = std::min(m_periodMin, clamped);
    m_periodMax = std::max(m_periodMax, clamped);
}

LoopStatistics::Result LoopStatistics::take()
{
    Result result = {
        m_loops,
        m_loops == 0 ? 0 : m_periodMin,
        m_loops == 0 ? 0 : static_cast<uint32_t>(m_periodSum / m_loops),
        m_periodMax};
    m_loops = 0;
    m_periodSum = 0;
    m_periodMin = UINT32_MAX;
    m_periodMax = 0;
    return result;
}
