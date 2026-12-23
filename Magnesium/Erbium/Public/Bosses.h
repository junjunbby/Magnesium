#pragma once

#include <atomic>

// R11 Living World boss service state for the GUI and diagnostics.
// Discovery is cautious: the spawn path is attempted only when the
// LivingWorld manager class, boss spawner data classes and AI spawner
// functions are confirmed at runtime. Otherwise bosses report unavailable
// and no spawn attempts are made.
namespace Bosses
{
    enum class EStatus : int
    {
        Disabled = 0,
        Unavailable = 1,
        Active = 2,
        Failed = 3,
    };

    inline std::atomic_int GStatus{ static_cast<int>(EStatus::Disabled) };
    inline std::atomic_int GRequested{ 0 };
    inline std::atomic_int GSpawned{ 0 };
    inline std::atomic_int GFailed{ 0 };
    inline std::atomic_int GStreak{ 0 };

    inline const char* GetStatusText(int Status)
    {
        switch (Status)
        {
        case static_cast<int>(EStatus::Active):
            return "living world bosses active";
        case static_cast<int>(EStatus::Failed):
            return "living world bosses failed";
        case static_cast<int>(EStatus::Unavailable):
            return "living world bosses unavailable";
        default:
            return "living world bosses disabled";
        }
    }

    inline const char* GetStatusText()
    {
        return GetStatusText(GStatus.load(std::memory_order_acquire));
    }

    // Runs on the game thread. Implemented in FortGameMode.cpp.
    void GameThreadTick() noexcept;
}
