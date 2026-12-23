#pragma once

#include <atomic>

// R16 Living World boss service state for the GUI and diagnostics.
// The 28.30 dump confirms UFortAthenaLivingWorldManager, GetLivingWorldManager,
// TrySpawnEvent and OnActorSpawned, but no boss event row or boss class.
// Bosses therefore report unavailable reason=no_boss_event until a boss event
// is confirmed. No spawn path is guessed.
namespace Bosses
{
    enum class EStatus : int
    {
        Disabled = 0,
        Unavailable = 1,
        Active = 2,
        Failed = 3,
        Spawning = 4,
        Ok = 5,
    };

    enum class EReason : int
    {
        None = 0,
        NoBossEvent = 1,
        LivingWorldClassMissing = 2,
        LivingWorldManagerMissing = 3,
        LivingWorldLayoutMismatch = 4,
        NoGroundHit = 5,
        Exception = 6,
        StreakLimit = 7,
        Unknown = 8,
    };

    inline std::atomic_int GStatus{ static_cast<int>(EStatus::Disabled) };
    inline std::atomic_int GStatusReason{ static_cast<int>(EReason::None) };
    inline std::atomic_int GRequested{ 0 };
    inline std::atomic_int GSpawned{ 0 };
    inline std::atomic_int GFailed{ 0 };
    inline std::atomic_int GStreak{ 0 };

    inline const char* GetReasonText(int Reason)
    {
        switch (Reason)
        {
        case static_cast<int>(EReason::NoBossEvent):
            return "no_boss_event";
        case static_cast<int>(EReason::LivingWorldClassMissing):
            return "livingworld_class_missing";
        case static_cast<int>(EReason::LivingWorldManagerMissing):
            return "livingworld_manager_missing";
        case static_cast<int>(EReason::LivingWorldLayoutMismatch):
            return "livingworld_layout_mismatch";
        case static_cast<int>(EReason::NoGroundHit):
            return "no_ground_hit";
        case static_cast<int>(EReason::Exception):
            return "exception";
        case static_cast<int>(EReason::StreakLimit):
            return "streak_limit";
        case static_cast<int>(EReason::Unknown):
            return "unknown";
        default:
            return "none";
        }
    }

    inline const char* GetStatusText(int Status)
    {
        switch (Status)
        {
        case static_cast<int>(EStatus::Active):
            return "active";
        case static_cast<int>(EStatus::Failed):
            return "failed";
        case static_cast<int>(EStatus::Unavailable):
            return "unavailable";
        case static_cast<int>(EStatus::Spawning):
            return "spawning";
        case static_cast<int>(EStatus::Ok):
            return "ok";
        default:
            return "disabled";
        }
    }

    inline const char* GetStatusText()
    {
        return GetStatusText(GStatus.load(std::memory_order_acquire));
    }

    // Runs on the game thread. Implemented in FortGameMode.cpp.
    void GameThreadTick() noexcept;
}
