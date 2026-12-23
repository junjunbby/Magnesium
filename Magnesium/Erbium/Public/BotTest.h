#pragma once

#include <atomic>
#include <mutex>
#include <string>

// GUI test buttons queue work for the game thread and read only the short result.
namespace BotTest
{
    inline std::atomic_bool GSpawnOneRequested{ false };
    inline std::atomic_bool GClearRequested{ false };

    inline std::mutex GResultMutex;
    inline std::string GPendingResult;
    inline std::atomic_bool GHasResult{ false };

    // Implemented in FortPlayerControllerAthena.cpp. Runs on the game thread.
    void GameThreadTick() noexcept;

    inline void RequestSpawnOne()
    {
        GSpawnOneRequested.store(true, std::memory_order_release);
    }

    inline void RequestClear()
    {
        GClearRequested.store(true, std::memory_order_release);
    }

    inline void PublishResult(const std::string& Result)
    {
        std::lock_guard<std::mutex> Lock(GResultMutex);
        GPendingResult = Result;
        GHasResult.store(true, std::memory_order_release);
    }

    inline bool TakeResult(std::string& OutResult)
    {
        if (!GHasResult.exchange(false, std::memory_order_acq_rel))
            return false;

        std::lock_guard<std::mutex> Lock(GResultMutex);
        OutResult = GPendingResult;
        return true;
    }
}
