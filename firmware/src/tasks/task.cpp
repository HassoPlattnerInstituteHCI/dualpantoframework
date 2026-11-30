#include "tasks/task.hpp"

#include <soc/timer_group_reg.h>
#include <soc/timer_group_struct.h>

#include "utils/framerateLimiter.hpp"
#include "utils/performanceMonitor.hpp"
#include "utils/serial.hpp"

std::map<const char*, Task::LoopStats> Task::s_statsMap;
std::mutex Task::s_statsMutex;
FramerateLimiter loggingLimiter = FramerateLimiter::fromSeconds(1);

void Task::taskLoop(void* parameters)
{
    Task* task = reinterpret_cast<Task*>(parameters);

#ifdef ENABLE_FPS
    task->initFps();
#endif

    task->m_setupFunc();

loopLabel:
    task->m_loopFunc();

#ifdef ENABLE_FPS
    task->checkFps();
#endif

    TIMERG0.wdt_wprotect=TIMG_WDT_WKEY_VALUE;
    TIMERG0.wdt_feed=1;
    TIMERG0.wdt_wprotect=0;
    goto loopLabel;
};

inline void Task::initFps()
{
    m_fpsCalcLimiter.reset();
    m_loopStatistics.start(FramerateLimiter::now());
};

inline void Task::checkFps()
{
    m_loopStatistics.loopEnded(FramerateLimiter::now());

    if (m_fpsCalcLimiter.step())
    {
        const auto result = m_loopStatistics.take();
        const LoopStats stats = {
            result.loops * 1000 / m_fpsInterval,
            result.periodMin,
            result.periodAvg,
            result.periodMax};

        std::map<const char*, LoopStats> allStats;
        {
            std::lock_guard<std::mutex> lock(s_statsMutex);
            s_statsMap[m_name] = stats;
            if (m_logFps)
            {
                allStats = s_statsMap;
            }
        }

        if(m_logFps && loggingLimiter.step())
        {
            for(const auto& entry : allStats)
            {
                DPSerial::sendQueuedDebugLog(
                    "Task %s: fps: %u, loop period us min/avg/max: %u/%u/%u",
                    entry.first,
                    entry.second.fps,
                    entry.second.periodMin,
                    entry.second.periodAvg,
                    entry.second.periodMax);
            }

            if(ESP.getHeapSize() != 0){
                DPSerial::sendQueuedDebugLog("Free heap: %i of %i (%.3f %%). Largest block: %i", ESP.getFreeHeap(), ESP.getHeapSize(), 100*ESP.getFreeHeap()/(float)ESP.getHeapSize(), ESP.getMaxAllocHeap());
            }

            #ifdef ENABLE_PERFMON
            for(const auto& entry : PerfMon.getResults())
            {
                DPSerial::sendQueuedDebugLog(entry.c_str());
            }
            #endif
        }
    }
};

Task::Task(
        TaskFunction setupFunc,
        TaskFunction loopFunc,
        const char* name,
        int core)
    : m_setupFunc(setupFunc),
      m_loopFunc(loopFunc),
      m_name(name),
      m_stackDepth(c_defaultStackDepth),
      m_priority(c_defaultPriority),
      m_core(core),
      m_fpsInterval(c_defaultFpsInterval),
      m_fpsCalcLimiter(FramerateLimiter::fromMilliseconds(m_fpsInterval)){};

void Task::run()
{
    xTaskCreatePinnedToCore(
        taskLoop,
        m_name,
        m_stackDepth,
        this,
        m_priority,
        &m_handle,
        m_core);
    DPSerial::sendInstantDebugLog("Started task \"%s\" on core %i.", m_name, m_core);
};

void Task::setLogFps(bool logFps)
{
    m_logFps = logFps;
}

TaskHandle_t Task::getHandle()
{
    return m_handle;
}
