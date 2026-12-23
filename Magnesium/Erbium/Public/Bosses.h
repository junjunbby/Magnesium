#pragma once

#include <atomic>

// R17 boss service state for the GUI and diagnostics.
// Bosses use the five Velora R6 spawner-data class paths, StaticLoadObject,
// CreateComponentListFromClass and UAthenaAIServicePlayerBots::SpawnAI.
// No boss event and no guessed asset path is used.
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
        BossClassMissing = 9,
        BossClassInvalid = 10,
        ComponentListFailed = 11,
        SpawnFailed = 12,
        VerifyFailed = 13,
        ServiceMissing = 14,
        LayoutMismatch = 15,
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
        case static_cast<int>(EReason::BossClassMissing):
            return "boss_class_missing";
        case static_cast<int>(EReason::BossClassInvalid):
            return "boss_class_invalid";
        case static_cast<int>(EReason::ComponentListFailed):
            return "component_list_failed";
        case static_cast<int>(EReason::SpawnFailed):
            return "spawn_failed";
        case static_cast<int>(EReason::VerifyFailed):
            return "verify_failed";
        case static_cast<int>(EReason::ServiceMissing):
            return "ai_service_missing";
        case static_cast<int>(EReason::LayoutMismatch):
            return "layout_mismatch";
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
