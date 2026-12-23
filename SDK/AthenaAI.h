#pragma once

// R7 native player-bot SDK wrappers.
// Evidence:
// - Velora SDK (FortniteGame headers/source in this workspace): class paths,
//   property names and method use.
// - Ralzify/Magnesium + plooshi/Erbium: existing UFortServerBotManagerAthena wrapper.
// - Public 21.00 and newer Dumper-7 dumps: property types, sizes and hierarchy.
// No public 28.30 offset dump exists, so no numeric offset is hardcoded here.
// DEFINE_PROP/DEFINE_FUNC resolve everything by name at runtime. Unconfirmed
// fields are omitted and named in comments; layout checks are in FortGameMode.cpp.

namespace SDK
{
    // Hierarchy placeholders only. They add no data members and no layout assumptions.
    class AAIController : public AActor
    {
    };

    class UAISystem : public UObject
    {
    };

    class AFortAthenaAIBotController : public AAIController
    {
    public:
        UCLASS_COMMON_MEMBERS(AFortAthenaAIBotController);

        // Inherited AController properties (Velora GetPlayerState/GetPawn; 21.00/current dumps).
        DEFINE_PROP(PlayerState, AActor*);
        DEFINE_PROP(Pawn, AActor*);

        // Confirmed by Velora GetPlayerBotPawn and 21.00/current dumps.
        DEFINE_PROP(PlayerBotPawn, AActor*);

        // Confirmed by Velora IsAnAthenaGameParticipant and the 21.00 dump.
        DEFINE_BITFIELD_PROP(bIsAnAthenaGameParticipant);

        // Confirmed by 21.00/current dumps; exact delegate signature is unconfirmed.
        DEFINE_PROP(OnTeamSetDelegate, TMulticastInlineDelegate<void()>);

        // Velora looks up CachedBotManager optionally; exact type is unconfirmed -> UObject*.
        DEFINE_PROP(CachedBotManager, UObject*);

        // Confirmed by Velora WouldItemFitInBotInventory / dumps.
        DEFINE_PROP(CachedAIServicePlayerBots, UObject*);

        // Team: no own confirmed property for the target build. The confirmed path is
        // PlayerState->TeamIndex / PlayerState->SquadId (plus OnTeamSetDelegate above).
        // bIsABot: no own confirmed field; path is PlayerState->bIsABot or
        // bIsAnAthenaGameParticipant above. Both PlayerState fields are in BotSdkLayout.
    };

    // Velora: UFortServerBotManagerAthena::GetPlayerBots/GetNoneAthenaParticipantBots.
    struct FFortServerBotInfo
    {
    public:
        USCRIPTSTRUCT_COMMON_MEMBERS(FFortServerBotInfo);

        // Confirmed by Velora FFortServerBotInfo::GetBotController.
        DEFINE_STRUCT_PROP(BotController, AFortAthenaAIBotController*);
    };

    class UAthenaAIPopulationTracker;

    class UFortServerBotManagerAthena : public UObject
    {
    public:
        UCLASS_COMMON_MEMBERS(UFortServerBotManagerAthena);

        // Existing Ralzify/Erbium wrapper plus Velora GetCachedGameState/GetCachedGameMode.
        DEFINE_PROP(CachedGameState, AActor*);
        DEFINE_PROP(CachedGameMode, AActor*);
        DEFINE_PROP(CachedBotMutator, AActor*);

        // Confirmed by Velora GetCachedAIPopulationTracker.
        DEFINE_PROP(CachedAIPopulationTracker, UObject*);

        // Confirmed by Velora GetPlayerBots/GetNoneAthenaParticipantBots; Velora
        // also handles both NoneAthenaParticipantBots and NonAthenaParticipantBots.
        DEFINE_PROP(PlayerBots, TArray<FFortServerBotInfo>);
        DEFINE_PROP(NoneAthenaParticipantBots, TArray<FFortServerBotInfo>);
        DEFINE_PROP(NonAthenaParticipantBots, TArray<FFortServerBotInfo>);

        // Confirmed by Velora GetOnNoAIAlive/GetOnBotController.
        DEFINE_PROP(OnNoAIAlive, TMulticastInlineDelegate<void()>);
        DEFINE_PROP(OnBotController, TMulticastInlineDelegate<void(AFortAthenaAIBotController*)>);

        // CanStartBrain: Velora locates the byte via a code pattern, not by property
        // name -> property name unconfirmed, omitted.
        // SpawnBot/AssignTeam signatures are not fully confirmed for 28.30; keep typed
        // wrappers minimal and expose raw UFunction lookup for R8 parameter buffers.
        DEFINE_FUNC(SpawnBot, AActor*);
        DEFINE_FUNC(AssignTeam, void);
        DEFINE_FUNC(SetBotBrainActivationTimer, void);
        DEFINE_FUNC(CheckForBotBrainActivation, void);

        UFunction* FindSpawnBotFunction() const { return GetFunction("SpawnBot"); }
        UFunction* FindAssignTeamFunction() const { return GetFunction("AssignTeam"); }
    };

    class UAthenaAISpawner : public UObject
    {
    public:
        UCLASS_COMMON_MEMBERS(UAthenaAISpawner);

        // Velora uses two RequestSpawn forms (component list/class + transform + callback);
        // the newer dump has (component list, transform, bool, int32). Only the request
        // entry point is wrapped. No fields are confirmed for the target build, so none
        // are declared (delegate fields in the newer dump are not 28.30-confirmed).
        DEFINE_FUNC(RequestSpawn, int32);
    };

    class UFortAISystem : public UAISystem
    {
    public:
        UCLASS_COMMON_MEMBERS(UFortAISystem);

        // Confirmed by Velora UAthenaAISystem::GetAISpawner (property lookup on the
        // class chain) and 21.00/current dumps.
        DEFINE_PROP(AISpawner, UAthenaAISpawner*);
    };

    class UAthenaAISystem : public UFortAISystem
    {
    public:
        UCLASS_COMMON_MEMBERS(UAthenaAISystem);

        // Confirmed by Velora GetPerceptionManager/GetAIPopulationTracker.
        DEFINE_PROP(PerceptionManager, UObject*);
        DEFINE_PROP(AIPopulationTracker, UObject*);

        // Confirmed by Velora GetPlayerBotManager.
        DEFINE_PROP(PlayerBotManager, UFortServerBotManagerAthena*);

        // Spawner/SpawnerComponent: no confirmed property names for the target build.
        // AISpawner lives on UFortAISystem above; SpawnerComponent is omitted.
    };

    // Confirmed by Velora World.cpp (FindPropertyByName("AISystem")) and current dumps.
    inline UAthenaAISystem* GetWorldAthenaAISystem(UWorld* World)
    {
        if (!World)
            return nullptr;
        static uint32 Offset = World->GetOffset("AISystem");
        if (Offset == static_cast<uint32>(-1))
            return nullptr;
        return GetFromOffset<UAthenaAISystem*>(World, Offset);
    }

    namespace BotSdkLayout
    {
        // ExpectedOffset is 0 because no public 28.30 offset dump exists. The runtime
        // check validates the resolved property size, alignment and class bounds.
        // A non-zero ExpectedOffset is checked as soon as a 28.30 dump confirms it.
        struct FFieldAssertion
        {
            const char* ClassName;
            const char* FieldName;
            uint32 ExpectedOffset;
            uint32 ExpectedSize;
            uint32 Alignment;
            bool bOptional;
        };

        inline constexpr FFieldAssertion GFields[] =
        {
            // UFortServerBotManagerAthena (Velora property names; sizes from type/dumps).
            { "UFortServerBotManagerAthena", "CachedGameState", 0, 0x8, 8, false },
            { "UFortServerBotManagerAthena", "CachedGameMode", 0, 0x8, 8, false },
            { "UFortServerBotManagerAthena", "CachedBotMutator", 0, 0x8, 8, true },
            { "UFortServerBotManagerAthena", "CachedAIPopulationTracker", 0, 0x8, 8, true },
            { "UFortServerBotManagerAthena", "PlayerBots", 0, 0x10, 8, true },
            { "UFortServerBotManagerAthena", "NoneAthenaParticipantBots", 0, 0x10, 8, true },
            { "UFortServerBotManagerAthena", "NonAthenaParticipantBots", 0, 0x10, 8, true },
            { "UFortServerBotManagerAthena", "OnNoAIAlive", 0, 0x10, 8, true },
            { "UFortServerBotManagerAthena", "OnBotController", 0, 0x10, 8, true },

            // UAthenaAISystem / UFortAISystem.
            { "UAthenaAISystem", "PerceptionManager", 0, 0x8, 8, false },
            { "UAthenaAISystem", "AIPopulationTracker", 0, 0x8, 8, false },
            { "UAthenaAISystem", "PlayerBotManager", 0, 0x8, 8, false },
            { "UFortAISystem", "AISpawner", 0, 0x8, 8, false },

            // AFortAthenaAIBotController base fields and bot/team path.
            { "AFortAthenaAIBotController", "PlayerState", 0, 0x8, 8, false },
            { "AFortAthenaAIBotController", "Pawn", 0, 0x8, 8, false },
            { "AFortAthenaAIBotController", "PlayerBotPawn", 0, 0x8, 8, false },
            { "AFortAthenaAIBotController", "bIsAnAthenaGameParticipant", 0, 0x1, 1, false },
            { "AFortAthenaAIBotController", "OnTeamSetDelegate", 0, 0x10, 8, true },
            { "AFortAthenaAIBotController", "CachedBotManager", 0, 0x8, 8, true },
            { "AFortAthenaAIBotController", "CachedAIServicePlayerBots", 0, 0x8, 8, true },

            // Team / bIsABot path through the player state.
            { "AFortPlayerStateAthena", "TeamIndex", 0, 0x1, 1, false },
            { "AFortPlayerStateAthena", "SquadId", 0, 0x1, 1, false },
            { "AFortPlayerStateAthena", "bIsABot", 0, 0x1, 1, false },

            // World -> AISystem -> AISpawner chain used by R8.
            { "UWorld", "AISystem", 0, 0x8, 8, false },
        };

        inline constexpr int32 GFieldCount =
            static_cast<int32>(sizeof(GFields) / sizeof(GFields[0]));
    }
}
