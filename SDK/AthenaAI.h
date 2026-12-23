#pragma once

// R7 native player-bot SDK wrappers.
// Evidence:
// - Velora SDK (FortniteGame headers/source in this workspace): class paths,
//   property names and method use.
// - Ralzify/Magnesium + plooshi/Erbium: existing UFortServerBotManagerAthena wrapper.
// - Public 21.00 and newer Dumper-7 dumps: property types, sizes and hierarchy.
// - R12: Public 28.30-CL-31511038 Dumper-7 SDK dump
//   (LuluProGameHacker1337/Fortnite-SDK, commit afa0e8f, dump dated 2024-02-22).
//   Exact evidence and trust levels are in SDK_28.30_SOURCES.md.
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
        // R12: UFortServerBotManagerAthena is not present in the public 28.30 SDK
        // dump, and no 28.30 source confirms SpawnBot or its parameter list. Keep
        // the raw UFunction lookup and the runtime-validated parameter buffer.
        DEFINE_FUNC(SpawnBot, AActor*);
        DEFINE_FUNC(AssignTeam, void);
        DEFINE_FUNC(SetBotBrainActivationTimer, void);
        DEFINE_FUNC(CheckForBotBrainActivation, void);

        UFunction* FindSpawnBotFunction() const { return GetFunction("SpawnBot"); }
        UFunction* FindAssignTeamFunction() const { return GetFunction("AssignTeam"); }
    };

    class UAISubsystem : public UObject
    {
    };

    class UAthenaAIService : public UObject
    {
    };

    class UAthenaAIServicePlayerBots : public UAthenaAIService
    {
    public:
        UCLASS_COMMON_MEMBERS(UAthenaAIServicePlayerBots);

        // R13: 28.30 dump, FortniteAI_classes.h Zeile 6065 ff.
        DEFINE_PROP(DefaultAISpawnerDataComponentList, UObject*);
        DEFINE_PROP(PlayerBots, TArray<UObject*>);
        DEFINE_PROP(NonAthenaParticipantBots, TArray<UObject*>);

        // R13: 28.30 dump, FortniteAI_classes.h Zeile 6205:
        // APawn* SpawnAI(FVector& InSpawnLocation, FRotator& InSpawnRotation,
        //     UFortAthenaAISpawnerDataComponentList* AISpawnerComponentList)
        DEFINE_FUNC(SpawnAI, AActor*);
    };

    class UAthenaAIServiceManager : public UAISubsystem
    {
    public:
        UCLASS_COMMON_MEMBERS(UAthenaAIServiceManager);

        // R13: 28.30 dump, FortniteAI_classes.h Zeile 6284.
        DEFINE_PROP(AIServices, TArray<UObject*>);
    };

    class UAthenaAISpawner : public UObject
    {
    public:
        UCLASS_COMMON_MEMBERS(UAthenaAISpawner);

        // R12: The 28.30 SDK dump confirms UAthenaAISpawner : UAISubsystem with
        // int32 RequestSpawn(UFortAthenaAISpawnerDataComponentList* AISpawnerComponentList,
        // FTransform& SpawnTransform, bool bUrgentRequest). There is no ForcedRequestID
        // parameter in 28.30. The parameter buffer matches these names and sizes exactly.
        // The dump shows only delegate padding fields; no other fields are declared.
        DEFINE_FUNC(RequestSpawn, int32);
    };

    class UFortAISystem : public UAISystem
    {
    public:
        UCLASS_COMMON_MEMBERS(UFortAISystem);

        // Confirmed by Velora UAthenaAISystem::GetAISpawner (property lookup on the
        // class chain) and 21.00/current dumps.
        DEFINE_PROP(AISpawner, UAthenaAISpawner*);

        // R13: 28.30 dump, FortniteAI_classes.h Zeile 990.
        DEFINE_PROP(AIServiceManager, UObject*);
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
        // R12: ExpectedOffset values are taken from the public 28.30-CL-31511038
        // dump where the property exists there. A value of 0 means no 28.30 evidence;
        // the runtime check then validates size, alignment and class bounds only.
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
            // UFortServerBotManagerAthena: class is absent from the 28.30 dump, so no
            // expected offsets are set here (runtime check only).
            { "UFortServerBotManagerAthena", "CachedGameState", 0, 0x8, 8, false },
            { "UFortServerBotManagerAthena", "CachedGameMode", 0, 0x8, 8, false },
            { "UFortServerBotManagerAthena", "CachedBotMutator", 0, 0x8, 8, true },
            { "UFortServerBotManagerAthena", "CachedAIPopulationTracker", 0, 0x8, 8, true },
            { "UFortServerBotManagerAthena", "PlayerBots", 0, 0x10, 8, true },
            { "UFortServerBotManagerAthena", "NoneAthenaParticipantBots", 0, 0x10, 8, true },
            { "UFortServerBotManagerAthena", "NonAthenaParticipantBots", 0, 0x10, 8, true },
            { "UFortServerBotManagerAthena", "OnNoAIAlive", 0, 0x10, 8, true },
            { "UFortServerBotManagerAthena", "OnBotController", 0, 0x10, 8, true },

            // UAthenaAISystem / UFortAISystem (28.30 dump). PlayerBotManager is not
            // present in the 28.30 dump, so it stays runtime-only.
            { "UAthenaAISystem", "PerceptionManager", 0x218, 0x8, 8, false },
            { "UAthenaAISystem", "AIPopulationTracker", 0x228, 0x8, 8, false },
            // R13: PlayerBotManager is absent from the 28.30 dump; stay runtime-only.
            { "UAthenaAISystem", "PlayerBotManager", 0, 0x8, 8, true },
            { "UFortAISystem", "AISpawner", 0x208, 0x8, 8, false },

            // R13: UAthenaAIServicePlayerBots via AISystem -> AIServiceManager -> AIServices
            // (28.30 dump, FortniteAI_classes.h Zeilen 990, 6065, 6282-6285, 6205).
            { "UFortAISystem", "AIServiceManager", 0x210, 0x8, 8, false },
            { "UAthenaAIServiceManager", "AIServices", 0x50, 0x10, 8, false },
            { "UAthenaAIServicePlayerBots", "DefaultAISpawnerDataComponentList", 0x110, 0x8, 8, true },
            { "UAthenaAIServicePlayerBots", "PlayerBots", 0xcf8, 0x10, 8, true },
            { "UAthenaAIServicePlayerBots", "NonAthenaParticipantBots", 0xd08, 0x10, 8, true },

            // AFortAthenaAIBotController base fields and bot/team path (28.30 dump).
            // PlayerState/Pawn are inherited from AController; CachedBotManager is not
            // present in the 28.30 dump, so it stays runtime-only.
            { "AFortAthenaAIBotController", "PlayerState", 0x298, 0x8, 8, false },
            { "AFortAthenaAIBotController", "Pawn", 0x2d0, 0x8, 8, false },
            { "AFortAthenaAIBotController", "PlayerBotPawn", 0x888, 0x8, 8, false },
            { "AFortAthenaAIBotController", "bIsAnAthenaGameParticipant", 0x591, 0x1, 1, false },
            { "AFortAthenaAIBotController", "OnTeamSetDelegate", 0x408, 0x10, 8, true },
            { "AFortAthenaAIBotController", "CachedBotManager", 0, 0x8, 8, true },
            { "AFortAthenaAIBotController", "CachedAIServicePlayerBots", 0x890, 0x8, 8, true },

            // Team / bIsABot path through the player state (28.30 dump).
            // PlayerNamePrivate and bIsABot are inherited from APlayerState.
            { "AFortPlayerStateAthena", "TeamIndex", 0x10f1, 0x1, 1, false },
            { "AFortPlayerStateAthena", "SquadId", 0x125c, 0x1, 1, false },
            { "AFortPlayerStateAthena", "bIsABot", 0x29a, 0x1, 1, false },
            { "AFortPlayerStateAthena", "PlayerNamePrivate", 0x328, 0x10, 8, false },

            // World -> AISystem -> AISpawner chain used by R8 (28.30 dump).
            { "UWorld", "AISystem", 0x160, 0x8, 8, false },
        };

        inline constexpr int32 GFieldCount =
            static_cast<int32>(sizeof(GFields) / sizeof(GFields[0]));
    }
}
