#pragma once

#include <atomic>

// Native player-bot service state for the GUI and diagnostics.
// R8: wrapper -> AISpawner -> reflection, one attempt per second, capped by
// BotCount, stops for the match after 5 consecutive failed attempts.
namespace NativeBots
{
    enum class EStatus : int
    {
        Disabled = 0,
        Unavailable = 1,
        Active = 2,
        Failed = 3,
    };

    inline std::atomic_int GStatus{ static_cast<int>(EStatus::Disabled) };
    inline std::atomic_int GAlive{ 0 };
    inline std::atomic_int GRequested{ 0 };
    inline std::atomic_int GSpawned{ 0 };
    inline std::atomic_int GFailed{ 0 };
    inline std::atomic_int GStreak{ 0 };

    inline const char* GetStatusText(int Status)
    {
        switch (Status)
        {
        case static_cast<int>(EStatus::Active):
            return "native bots active";
        case static_cast<int>(EStatus::Failed):
            return "native bots failed";
        case static_cast<int>(EStatus::Unavailable):
            return "native bots unavailable";
        default:
            return "native bots disabled";
        }
    }

    inline const char* GetStatusText()
    {
        return GetStatusText(GStatus.load(std::memory_order_acquire));
    }

    // Runs on the game thread. Implemented in FortGameMode.cpp.
    void GameThreadTick() noexcept;

    // Removes native AI bot controllers/states (not synthetic GUI bots), resets
    // the R8 spawn counters and returns the number of bots removed.
    int ClearNativeBotsOnGameThread() noexcept;
}
