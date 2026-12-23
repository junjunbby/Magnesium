#pragma once

#include <atomic>

// Native player-bot service state for the GUI and diagnostics.
// The native spawn path is not implemented yet because the SDK lacks the
// Athena AI system/spawner classes; the tick reports "unavailable" safely.
namespace NativeBots
{
    enum class EStatus : int
    {
        Disabled = 0,
        Unavailable = 1,
    };

    inline std::atomic_int GStatus{ static_cast<int>(EStatus::Disabled) };
    inline std::atomic_int GAlive{ 0 };
    inline std::atomic_int GRequested{ 0 };
    inline std::atomic_int GSpawned{ 0 };
    inline std::atomic_int GFailed{ 0 };

    inline const char* GetStatusText(int Status)
    {
        return Status == static_cast<int>(EStatus::Unavailable)
            ? "native bots unavailable" : "native bots disabled";
    }

    inline const char* GetStatusText()
    {
        return GetStatusText(GStatus.load(std::memory_order_acquire));
    }

    // Runs on the game thread. Implemented in FortGameMode.cpp.
    void GameThreadTick() noexcept;
}
