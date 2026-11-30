#pragma once

#include <Arduino.h>
#include <map>
#include <mutex>

#include "utils/framerateLimiter.hpp"
#include "utils/loopStatistics.hpp"
#include "tasks/taskFunction.hpp"

class Task
{
private:
    // default values
    static const uint32_t c_defaultStackDepth = 8192;
    static const uint32_t c_defaultPriority = 1;
    static const uint32_t c_defaultFpsInterval = 1000;

    // task data
    TaskFunction m_setupFunc;
    TaskFunction m_loopFunc;
    const char* m_name;
    uint32_t m_stackDepth;
    uint32_t m_priority;
    TaskHandle_t m_handle;
    int m_core;

    // task function
    static void taskLoop(void* parameters);

    // fps counter data
    uint32_t m_fpsInterval;
    FramerateLimiter m_fpsCalcLimiter;
    LoopStatistics m_loopStatistics;
    struct LoopStats
    {
        uint32_t fps;
        uint32_t periodMin;
        uint32_t periodAvg;
        uint32_t periodMax;
    };
    // written by every task, read by the logging one
    static std::map<const char*, LoopStats> s_statsMap;
    static std::mutex s_statsMutex;
    bool m_logFps = false;

    // fps counter funcs
    inline void initFps();
    inline void checkFps();
public:
    Task(
        TaskFunction setupFunc,
        TaskFunction loopFunc,
        const char* name,
        int core);
    void run();
    void setLogFps(bool logFps = true);
    TaskHandle_t getHandle();
};
