#include "pch.h"
#include "../Public/FortGameMode.h"
#include "../Public/CustomSafeZoneRuntime.h"
#include "../Public/LevelStreamingDynamic.h"
#include "../../Erbium/Public/Finders.h"
#include "../../Engine/Public/NetDriver.h"
#include "../../Engine/Public/AbilitySystemComponent.h"
#include "../Public/FortPlayerControllerAthena.h"
#include "../Public/FortKismetLibrary.h"
#include "../../Engine/Public/CurveTable.h"
#include "../Public/FortSafeZoneIndicator.h"
#include "../../Engine/Public/DataTableFunctionLibrary.h"
#include "../../Erbium/Public/Calendar.h"
#include "../../Erbium/Public/ArenaTelemetry.h"
#include "../../Erbium/Public/Configuration.h"
#include "../../Erbium/Public/DiagLog.h"
#include "../../Erbium/Public/NativeBots.h"
#include "../../Erbium/Public/Bosses.h"
#include "../../Erbium/Support/Public/VersionFeatureAdapter.h"
#include "../Public/FortLootPackage.h"
#include "../Public/BuildingFoundation.h"
#include "../../Erbium/Public/LateGame.h"
#include "../Public/BuildingItemCollectorActor.h"
#include "../../Erbium/Public/GUI.h"
#include <random>
#include "../../Erbium/Public/Misc.h"
#include "../../Erbium/Public/Events.h"
#include "../Public/BattleRoyaleGamePhaseLogic.h"
#include "../Public/FortAthenaCreativePortal.h"
#include "../Public/FortAthenaMutator.h"
#include "../Public/FortPhysicsPawn.h"
#include "../Public/FortVehicleMods.h"

#include <sstream>
#include <fstream>
#include <array>
#include <cmath>
#include <limits>
#include <vector>
#include <unordered_set>
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>

void ShowFoundation(const ABuildingFoundation* Foundation)
{
    if (!Foundation) return;

    Foundation->SetDynamicFoundationEnabled(true);
}

bool bIsLargeTeamGame = false;
uint64_t NotifyGameMemberAdded_ = 0;

namespace
{
    struct FLateSeasonHumanTeamState
    {
        AFortGameMode* GameMode = nullptr;
        UWorld* World = nullptr;
        const UFortPlaylistAthena* Playlist = nullptr;
        uint8 FirstTeam = 3;
        uint8 NextTeam = 3;
        int32 PlayersOnTeam = 0;

        struct FAssignment
        {
            AFortPlayerStateAthena* PlayerState = nullptr;
            uint8 Team = 3;
        };

        std::unordered_map<AFortPlayerControllerAthena*, FAssignment> AssignedTeams;
    };

    FLateSeasonHumanTeamState GLateSeasonHumanTeams;

    bool IsSaneObject(UObject* Object)
    {
        if (!Object || !SDK::MemReadable(Object, sizeof(UObject)))
            return false;

        const int32 ObjectIndex = Object->Index;
        if (ObjectIndex < 0 || ObjectIndex >= TUObjectArray::Num())
            return false;

        auto Item = TUObjectArray::GetItemByIndex(ObjectIndex);
        constexpr int32 InvalidObjectFlags = 0x20;
        return Item && Item->GetObject() == Object && !(Item->GetFlags() & InvalidObjectFlags) &&
            Object->Class && SDK::MemReadable(Object->Class, sizeof(UClass));
    }

    bool IsSanePlaylist(const UFortPlaylistAthena* Playlist)
    {
        auto MutablePlaylist = const_cast<UFortPlaylistAthena*>(Playlist);
        auto PlaylistClass = UFortPlaylistAthena::StaticClass();
        return IsSaneObject(MutablePlaylist) && PlaylistClass &&
            MutablePlaylist->IsA(PlaylistClass);
    }

    bool ShouldRepairLateSeasonTeams()
    {
        return VersionInfo.FortniteVersion >= 17.0 && VersionInfo.FortniteVersion < 19.0;
    }

    uint8 GetPlaylistFirstTeam(const UFortPlaylistAthena* Playlist)
    {
        if (IsSanePlaylist(Playlist))
        {
            const int32 Offset = (int32)Playlist->GetOffset("DefaultFirstTeam");
            if (Offset >= 0 && SDK::MemReadable((const uint8*)Playlist + Offset, sizeof(uint8)))
            {
                const uint8 FirstTeam = GetFromOffset<uint8>(Playlist, Offset);
                if (FirstTeam >= 3 && FirstTeam < 250)
                    return FirstTeam;
            }
        }

        return 3;
    }

    void ResetLateSeasonHumanTeams(AFortGameMode* GameMode, const UFortPlaylistAthena* Playlist)
    {
        const uint8 FirstTeam = GetPlaylistFirstTeam(Playlist);

        GLateSeasonHumanTeams.GameMode = GameMode;
        GLateSeasonHumanTeams.World = UWorld::GetWorld();
        GLateSeasonHumanTeams.Playlist = Playlist;
        GLateSeasonHumanTeams.FirstTeam = FirstTeam;
        GLateSeasonHumanTeams.NextTeam = FirstTeam;
        GLateSeasonHumanTeams.PlayersOnTeam = 0;
        GLateSeasonHumanTeams.AssignedTeams.clear();

        AFortGameMode::CurrentTeam = FirstTeam;
        AFortGameMode::PlayersOnCurTeam = 0;
    }

    uint8 ReserveLateSeasonHumanTeam(AFortGameMode* GameMode,
        AFortPlayerControllerAthena* Controller, AFortPlayerStateAthena* PlayerState,
        const UFortPlaylistAthena* Playlist)
    {
        if (GLateSeasonHumanTeams.GameMode != GameMode ||
            GLateSeasonHumanTeams.World != UWorld::GetWorld() ||
            GLateSeasonHumanTeams.Playlist != Playlist)
        {
            ResetLateSeasonHumanTeams(GameMode, Playlist);
        }

        if (auto Existing = GLateSeasonHumanTeams.AssignedTeams.find(Controller);
            Existing != GLateSeasonHumanTeams.AssignedTeams.end())
        {
            if (Existing->second.PlayerState == PlayerState)
            {
                AFortGameMode::CurrentTeam = GLateSeasonHumanTeams.NextTeam;
                AFortGameMode::PlayersOnCurTeam = GLateSeasonHumanTeams.PlayersOnTeam;
                return Existing->second.Team;
            }

            GLateSeasonHumanTeams.AssignedTeams.erase(Existing);
        }

        const uint8 AssignedTeam = GLateSeasonHumanTeams.NextTeam;
        GLateSeasonHumanTeams.AssignedTeams.emplace(Controller,
            FLateSeasonHumanTeamState::FAssignment{ PlayerState, AssignedTeam });

        if (Playlist && Playlist->HasbIsLargeTeamGame() && Playlist->bIsLargeTeamGame)
        {
            GLateSeasonHumanTeams.NextTeam = AssignedTeam == GLateSeasonHumanTeams.FirstTeam
                ? (uint8)(GLateSeasonHumanTeams.FirstTeam + 1) : GLateSeasonHumanTeams.FirstTeam;
        }
        else
        {
            int32 SquadSize = Playlist && Playlist->HasMaxSquadSize() ? Playlist->MaxSquadSize : 1;
            if (SquadSize < 1)
                SquadSize = 1;
            else if (SquadSize > 100)
                SquadSize = 100;

            if (++GLateSeasonHumanTeams.PlayersOnTeam >= SquadSize)
            {
                GLateSeasonHumanTeams.NextTeam++;
                GLateSeasonHumanTeams.PlayersOnTeam = 0;
            }
        }

        AFortGameMode::CurrentTeam = GLateSeasonHumanTeams.NextTeam;
        AFortGameMode::PlayersOnCurTeam = GLateSeasonHumanTeams.PlayersOnTeam;

        return AssignedTeam;
    }

    UObject* GetLiveObjectByIndex(int32 ObjectIndex)
    {
        auto Item = TUObjectArray::GetItemByIndex(ObjectIndex);
        constexpr int32 InvalidObjectFlags = 0x20;
        if (!Item || (Item->GetFlags() & InvalidObjectFlags))
            return nullptr;

        auto Object = const_cast<UObject*>(Item->GetObject());
        return Object && Object->Class ? Object : nullptr;
    }

    int32 GetLateSeasonIntProperty(const UObject* Object, const char* Name, int32 Fallback)
    {
        if (!IsSaneObject(const_cast<UObject*>(Object)))
            return Fallback;

        const int32 Offset = (int32)Object->GetOffset(Name);
        if (Offset < 0 || !SDK::MemReadable((const uint8*)Object + Offset, sizeof(int32)))
        {
            return Fallback;
        }

        return GetFromOffset<int32>(Object, Offset);
    }

    bool SetLateSeasonIntProperty(UObject* Object, const char* Name, int32 Value)
    {
        if (!IsSaneObject(Object))
            return false;

        const int32 Offset = (int32)Object->GetOffset(Name);
        if (Offset < 0 || !SDK::MemReadable((uint8*)Object + Offset, sizeof(int32)))
        {
            return false;
        }

        GetFromOffset<int32>(Object, Offset) = Value;
        return true;
    }

    void SyncPlaylistTeamSettings(AFortGameMode* GameMode, AFortGameStateAthena* GameState,
        const UFortPlaylistAthena* Playlist)
    {
        if (!IsSaneObject(GameMode) || !IsSaneObject(GameState) || !Playlist)
            return;

        int32 MaxSquadSize = Playlist->HasMaxSquadSize() ? Playlist->MaxSquadSize : 1;
        if (MaxSquadSize < 1)
            MaxSquadSize = 1;

        int32 MaxTeamSize = GetLateSeasonIntProperty(Playlist, "MaxTeamSize", MaxSquadSize);
        if (MaxTeamSize < 1)
            MaxTeamSize = MaxSquadSize;

        int32 MaxTeamCount = GetLateSeasonIntProperty(Playlist, "MaxTeamCount",
            (Playlist->MaxPlayers + MaxTeamSize - 1) / MaxTeamSize);
        if (MaxTeamCount < 1)
            MaxTeamCount = (Playlist->MaxPlayers + MaxTeamSize - 1) / MaxTeamSize;

        const bool bSetTeamSize = SetLateSeasonIntProperty(GameState, "TeamSize", MaxTeamSize);
        const bool bSetTeamCount = SetLateSeasonIntProperty(GameState, "TeamCount", MaxTeamCount);
        const bool bSetPartySize = GameMode->GameSession && SetLateSeasonIntProperty(
                GameMode->GameSession, "MaxPartySize", MaxSquadSize);

        SDK::DbgLog("[Teams] playlist team settings: "
            "TeamSize=%d(%d) TeamCount=%d(%d) "
            "MaxPartySize=%d(%d)\n", MaxTeamSize, bSetTeamSize ? 1 : 0, MaxTeamCount,
            bSetTeamCount ? 1 : 0, MaxSquadSize, bSetPartySize ? 1 : 0);
    }

    bool IsTeamPlaylist(const UFortPlaylistAthena* Playlist)
    {
        return Playlist && Playlist->HasMaxSquadSize() && Playlist->MaxSquadSize > 1;
    }

    bool DoesPlaylistAllowDBNO(const UFortPlaylistAthena* Playlist)
    {
        if (!Playlist)
            return false;

        const int32 DBNOTypeOffset = (int32)Playlist->GetOffset("DBNOType");
        if (DBNOTypeOffset < 0 || !SDK::MemReadable(
                (const uint8*)Playlist + DBNOTypeOffset, sizeof(uint8)))
        {
            // Older playlists use an inverse bit instead of DBNOType, so read the field mask rather than the containing byte.
            auto MutablePlaylist = const_cast<UFortPlaylistAthena*>(Playlist);
            auto NoDBNOProperty = MutablePlaylist->GetProperty("bNoDBNO", 0x20000);
            if (!NoDBNOProperty)
                return true;

            const uint32 NoDBNOOffset = GetFromOffset<uint32>(
                    NoDBNOProperty, Offsets::Offset_Internal);
            if (NoDBNOOffset == uint32(-1) || !SDK::MemReadable(
                    (const uint8*)Playlist + NoDBNOOffset, sizeof(uint8)))
            {
                return true;
            }

            const uint8 FieldMask = NoDBNOProperty->GetFieldMask();
            const uint8 Value = GetFromOffset<uint8>(Playlist, NoDBNOOffset);
            const bool bNoDBNO = FieldMask ? (Value & FieldMask) != 0 : Value != 0;
            return !bNoDBNO;
        }

        const uint8 DBNOType = GetFromOffset<uint8>(Playlist, DBNOTypeOffset);
        switch (DBNOType)
        {
        case 0: // EDBNOType::On
            return true;
        case 1: // EDBNOType::Off
            return false;
        case 2: // EDBNOType::NotWhenRespawning
        {
            const bool bRespawning = Playlist->HasRespawnType() ? Playlist->RespawnType > 0
                : FConfiguration::bForceRespawns.load();
            return !bRespawning;
        }
        default:
            return true;
        }
    }

    void SetDBNODeathEnabled(AFortGameStateAthena* GameState, bool bEnabled)
    {
        if (!GameState)
            return;

        auto Setter = GameState->GetFunction("SetIsDBNODeathEnabled");
        bool bCalledSetter = false;
        if (Setter)
        {
            const auto Params = Setter->GetParamsNamed();
            const auto* EnabledParam = Params.NameOffsetMap.size() == 1 ? &Params.NameOffsetMap[0]
                    : nullptr;
            constexpr uint64 CPF_Parm = 0x80;
            constexpr uint64 CPF_OutParm = 0x100;
            constexpr uint64 CPF_ReturnParm = 0x400;
            const bool bSchemaValid = Params.Size == sizeof(bool) &&
                Setter->GetPropertiesSize() == sizeof(bool) &&
                EnabledParam && EnabledParam->Offset == 0 &&
                EnabledParam->ElementSize == sizeof(bool) &&
                (EnabledParam->PropertyFlags & CPF_Parm) &&
                !(EnabledParam->PropertyFlags & CPF_OutParm) &&
                !(EnabledParam->PropertyFlags & CPF_ReturnParm);
            if (bSchemaValid)
            {
                bool ParamsValue = bEnabled;
                GameState->ProcessEvent(Setter, &ParamsValue);
                bCalledSetter = true;
            }
        }

        if (!bCalledSetter && GameState->HasbDBNODeathEnabled())
            GameState->bDBNODeathEnabled = bEnabled;
    }

    void ApplyLateSeasonDBNOSettings(AFortGameMode* GameMode, AFortGameStateAthena* GameState,
        const UFortPlaylistAthena* Playlist, const char* Stage)
    {
        if (!ShouldRepairLateSeasonTeams() || !IsSaneObject(GameMode) || !IsSaneObject(GameState))
        {
            return;
        }

        const bool bTeamMode = IsTeamPlaylist(Playlist);
        bool bDBNOEnabled = FConfiguration::bEnableDBNO && bTeamMode &&
            DoesPlaylistAllowDBNO(Playlist);

        if (GameMode->HasbEnableDBNO())
            GameMode->bEnableDBNO = bDBNOEnabled;
        if (GameMode->HasbDBNOEnabled())
            GameMode->bDBNOEnabled = bDBNOEnabled;
        if (GameMode->HasbAlwaysDBNO())
            GameMode->bAlwaysDBNO = false;
        if (GameState->HasbDBNOEnabledForGameMode())
            GameState->bDBNOEnabledForGameMode = bDBNOEnabled;
        SetDBNODeathEnabled(GameState, bDBNOEnabled);

        GameState->ForceNetUpdate();
        SDK::DbgLog("[Teams] FN17-18 DBNO %s: TeamMode=%d Enabled=%d\n", Stage, bTeamMode ? 1 : 0,
            bDBNOEnabled ? 1 : 0);
    }

    UObject* FindLateSeasonTeamInfo(AFortGameStateAthena* GameState, uint8 TeamIndex)
    {
        if (!GameState)
            return nullptr;

        const int32 TeamsOffset = (int32)GameState->GetOffset("Teams");
        if (TeamsOffset < 0 ||
            !SDK::MemReadable((const uint8*)GameState + TeamsOffset, sizeof(TArray<UObject*>)))
        {
            return nullptr;
        }

        auto& Teams = GetFromOffset<TArray<UObject*>>(GameState, TeamsOffset);
        const int32 TeamCount = Teams.Num();
        if (TeamCount <= 0 || TeamCount > 256 ||
            !SDK::MemReadable(Teams.GetData(), sizeof(UObject*) * TeamCount))
        {
            return nullptr;
        }

        for (int32 Index = 0; Index < TeamCount; Index++)
        {
            auto TeamInfo = Teams[Index];
            if (!IsSaneObject(TeamInfo))
                continue;

            const int32 TeamOffset = (int32)TeamInfo->GetOffset("Team");
            if (TeamOffset >= 0 &&
                SDK::MemReadable((const uint8*)TeamInfo + TeamOffset, sizeof(uint8)) &&
                GetFromOffset<uint8>(TeamInfo, TeamOffset) == TeamIndex)
            {
                return TeamInfo;
            }
        }

        return nullptr;
    }

    void EnsureLateSeasonTeamObjects(AFortGameMode* GameMode, AFortGameStateAthena* GameState,
        uint8 FirstTeam)
    {
        if (!IsSaneObject(GameMode) || !IsSaneObject(GameState) ||
            FindLateSeasonTeamInfo(GameState, FirstTeam))
        {
            return;
        }

        static int32 InitializeTeamsVftIndex = -2;
        if (InitializeTeamsVftIndex == -2)
        {
            InitializeTeamsVftIndex = -1;
            auto StringRef = Memcury::Scanner::FindStringRef(L"InitializeTeams()", false);
            const uintptr_t FunctionAddress = StringRef.IsValid()
                ? StringRef.FindFunctionBoundary(false).Get() : 0;

            if (FunctionAddress && GameMode->Vft)
            {
                for (int32 Index = 0; Index < 1024; Index++)
                {
                    if (!SDK::MemReadable(&GameMode->Vft[Index], sizeof(void*)))
                    {
                        break;
                    }

                    if ((uintptr_t)GameMode->Vft[Index] == FunctionAddress)
                    {
                        InitializeTeamsVftIndex = Index;
                        break;
                    }
                }
            }

            SDK::DbgLog("[Teams] FN17-18 InitializeTeams resolver: Address=%p VFT=%d\n",
                (void*)FunctionAddress, InitializeTeamsVftIndex);
        }

        if (InitializeTeamsVftIndex < 0 || !GameMode->Vft || !SDK::MemReadable(
                &GameMode->Vft[InitializeTeamsVftIndex], sizeof(void*)))
        {
            return;
        }

        auto InitializeTeams = (void(*)(AFortGameMode*))GameMode->Vft[InitializeTeamsVftIndex];
        if (!SDK::MemReadable((void*)InitializeTeams, 16))
            return;

        InitializeTeams(GameMode);
        SDK::DbgLog("[Teams] FN17-18 InitializeTeams invoked: FirstTeam=%u TeamInfo=%p\n",
            (unsigned)FirstTeam, (void*)FindLateSeasonTeamInfo(GameState, FirstTeam));
    }

    TArray<AActor*>* GetLateSeasonTeamMembers(UObject* TeamInfo)
    {
        if (!IsSaneObject(TeamInfo))
            return nullptr;

        const int32 Offset = (int32)TeamInfo->GetOffset("TeamMembers");
        if (Offset < 0 ||
            !SDK::MemReadable((const uint8*)TeamInfo + Offset, sizeof(TArray<AActor*>)))
        {
            return nullptr;
        }

        auto& Members = GetFromOffset<TArray<AActor*>>(TeamInfo, Offset);
        if (Members.Num() < 0 || Members.Num() > 256 ||
            Members.Max() < Members.Num() || Members.Max() > 4096)
        {
            return nullptr;
        }

        if (Members.Num() > 0 &&
            !SDK::MemReadable(Members.GetData(), sizeof(AActor*) * Members.Num()))
        {
            return nullptr;
        }

        return &Members;
    }

    void RemoveLateSeasonTeamMember(UObject* TeamInfo, AActor* Controller)
    {
        auto Members = GetLateSeasonTeamMembers(TeamInfo);
        if (!Members)
            return;

        for (int32 Index = Members->Num() - 1; Index >= 0; Index--)
        {
            if ((*Members)[Index] == Controller)
                Members->Remove(Index);
        }
    }

    void RemoveLateSeasonMemberFromOtherTeams(AFortGameStateAthena* GameState, UObject* DesiredTeam,
        AActor* Controller)
    {
        if (!IsSaneObject(GameState))
            return;

        const int32 TeamsOffset = (int32)GameState->GetOffset("Teams");
        if (TeamsOffset < 0 ||
            !SDK::MemReadable((const uint8*)GameState + TeamsOffset, sizeof(TArray<UObject*>)))
        {
            return;
        }

        auto& Teams = GetFromOffset<TArray<UObject*>>(GameState, TeamsOffset);
        if (Teams.Num() <= 0 || Teams.Num() > 256 ||
            !SDK::MemReadable(Teams.GetData(), sizeof(UObject*) * Teams.Num()))
        {
            return;
        }

        for (auto TeamInfo : Teams)
        {
            if (TeamInfo != DesiredTeam && IsSaneObject(TeamInfo))
                RemoveLateSeasonTeamMember(TeamInfo, Controller);
        }
    }

    bool ApplyLateSeasonHumanTeam(AFortGameStateAthena* GameState,
        AFortPlayerControllerAthena* Controller, AFortPlayerStateAthena* PlayerState,
        uint8 TeamIndex, uint8 FirstTeam, bool bNotify, const char* Stage)
    {
        if (!IsSaneObject(GameState) || !IsSaneObject(Controller) || !IsSaneObject(PlayerState) ||
            !PlayerState->HasTeamIndex())
        {
            return false;
        }

        UObject* TeamInfo = FindLateSeasonTeamInfo(GameState, TeamIndex);
        auto TeamMembers = GetLateSeasonTeamMembers(TeamInfo);
        const int32 PlayerTeamOffset = (int32)PlayerState->GetOffset("PlayerTeam");
        const int32 PlayerTeamPrivateOffset = (int32)PlayerState->GetOffset("PlayerTeamPrivate");
        const int32 PrivateInfoOffset = TeamInfo ? (int32)TeamInfo->GetOffset("PrivateInfo") : -1;

        if (!TeamInfo || !TeamMembers || PlayerTeamOffset < 0 || PlayerTeamPrivateOffset < 0 ||
            PrivateInfoOffset < 0 || !SDK::MemReadable((const uint8*)PlayerState + PlayerTeamOffset,
                sizeof(UObject*)) || !SDK::MemReadable(
                (const uint8*)PlayerState + PlayerTeamPrivateOffset, sizeof(UObject*)) ||
            !SDK::MemReadable((const uint8*)TeamInfo + PrivateInfoOffset, sizeof(UObject*)))
        {
            SDK::DbgLog(
                "[Teams] FN17-18 %s could not resolve complete TeamInfo graph for Team=%u (TeamInfo=%p Members=%p)\n",
                Stage, (unsigned)TeamIndex, (void*)TeamInfo, (void*)TeamMembers);
            return false;
        }

        auto PrivateInfo = GetFromOffset<UObject*>(TeamInfo, PrivateInfoOffset);
        if (!IsSaneObject(PrivateInfo))
        {
            SDK::DbgLog("[Teams] FN17-18 %s rejected invalid PrivateInfo=%p for Team=%u\n", Stage,
                (void*)PrivateInfo, (unsigned)TeamIndex);
            return false;
        }

        const uint8 OldTeamIndex = PlayerState->TeamIndex;
        uint8 SquadId = TeamIndex >= FirstTeam ? (uint8)(TeamIndex - FirstTeam) : 0;

        auto& PlayerTeam = GetFromOffset<UObject*>(PlayerState, PlayerTeamOffset);
        auto OldPlayerTeam = PlayerTeam;
        if (OldPlayerTeam != TeamInfo && IsSaneObject(OldPlayerTeam))
            RemoveLateSeasonTeamMember(OldPlayerTeam, Controller);
        if (bNotify)
            RemoveLateSeasonMemberFromOtherTeams(GameState, TeamInfo, Controller);

        PlayerState->TeamIndex = TeamIndex;
        if (PlayerState->HasSquadId())
            PlayerState->SquadId = SquadId;
        PlayerTeam = TeamInfo;
        GetFromOffset<UObject*>(PlayerState, PlayerTeamPrivateOffset) = PrivateInfo;

        if (!TeamMembers->Contains((AActor*)Controller))
            TeamMembers->Add((AActor*)Controller);
        const int32 TeamMemberCount = TeamMembers->Num();

        if (bNotify)
        {
            if (auto OnRepPlayerTeam = PlayerState->GetFunction("OnRep_PlayerTeam"))
            {
                PlayerState->Call<void>(OnRepPlayerTeam);
            }
            if (auto OnRepPlayerTeamPrivate = PlayerState->GetFunction("OnRep_PlayerTeamPrivate"))
            {
                PlayerState->Call<void>(OnRepPlayerTeamPrivate);
            }
            if (auto OnRepTeamIndex = PlayerState->GetFunction("OnRep_TeamIndex"))
            {
                PlayerState->Call<void>(OnRepTeamIndex, OldTeamIndex);
            }
            if (PlayerState->HasSquadId())
                PlayerState->OnRep_SquadId();

            PlayerState->ForceNetUpdate();
            Controller->ForceNetUpdate();
            GameState->ForceNetUpdate();
        }

        SDK::DbgLog("[Teams] FN17-18 %s PC=%p PS=%p Team=%u Squad=%u TeamInfo=%p Members=%d\n",
            Stage, (void*)Controller, (void*)PlayerState, (unsigned)TeamIndex, (unsigned)SquadId,
            (void*)TeamInfo, TeamMemberCount);
        return true;
    }

    bool IsLateSeasonUniqueIdValid(const FUniqueNetIdRepl& UniqueId)
    {
        static bool bValidFunctionInitialized = false;
        static UFunction* ValidFunction = nullptr;
        auto Library = UFortKismetLibrary::GetDefaultObj();
        if (Library)
        {
            if (!bValidFunctionInitialized)
            {
                bValidFunctionInitialized = true;
                ValidFunction = Library->GetFunction("IsValid_UniqueNetIdRepl");
            }

            if (ValidFunction)
                return Library->Call<bool>(ValidFunction, UniqueId);
        }

        if (FUniqueNetIdRepl::HasReplicationBytes())
        {
            const auto& Bytes = UniqueId.ReplicationBytes;
            return Bytes.Num() > 0 && Bytes.Num() <= 1024 &&
                SDK::MemReadable(Bytes.GetData(), Bytes.Num());
        }

        return true;
    }

    bool LateSeasonUniqueIdsMatch(const FUniqueNetIdRepl& Left, const FUniqueNetIdRepl& Right)
    {
        if (!IsLateSeasonUniqueIdValid(Left) || !IsLateSeasonUniqueIdValid(Right))
        {
            return false;
        }

        static bool bEqualFunctionInitialized = false;
        static UFunction* EqualFunction = nullptr;
        auto Library = UFortKismetLibrary::GetDefaultObj();
        if (Library)
        {
            if (!bEqualFunctionInitialized)
            {
                bEqualFunctionInitialized = true;
                EqualFunction = Library->GetFunction("EqualEqual_UniqueNetIdReplUniqueNetIdRepl");
            }

            if (EqualFunction)
                return Library->Call<bool>(EqualFunction, Left, Right);
        }

        if (FUniqueNetIdRepl::HasReplicationBytes())
        {
            const auto& LeftBytes = Left.ReplicationBytes;
            const auto& RightBytes = Right.ReplicationBytes;
            if (LeftBytes.Num() != RightBytes.Num())
                return false;
            if (LeftBytes.Num() > 0 && LeftBytes.Num() <= 1024 &&
                SDK::MemReadable(LeftBytes.GetData(), LeftBytes.Num()) &&
                SDK::MemReadable(RightBytes.GetData(), RightBytes.Num()))
            {
                return memcmp(LeftBytes.GetData(), RightBytes.GetData(), LeftBytes.Num()) == 0;
            }
        }

        int32 IdSize = FUniqueNetIdRepl::Size();
        if (IdSize <= 0)
            return false;
        if (IdSize > (int32)sizeof(FUniqueNetIdRepl))
            IdSize = sizeof(FUniqueNetIdRepl);

        return memcmp(&Left, &Right, IdSize) == 0;
    }

    void UpsertLateSeasonGameMemberInfo(AFortGameStateAthena* GameState,
        AFortPlayerStateAthena* PlayerState)
    {
        if (!IsSaneObject(GameState) || !IsSaneObject(PlayerState) ||
            !GameState->HasGameMemberInfoArray())
        {
            return;
        }

        auto& Members = GameState->GameMemberInfoArray.Members;
        const int32 MemberCount = Members.Num();
        const int32 MemberSize = FGameMemberInfo::Size();
        if (MemberCount < 0 || MemberCount > 256 || MemberSize <= 0 ||
            Members.Max() < MemberCount || Members.Max() > 4096 || (MemberCount > 0 &&
                !SDK::MemReadable(Members.GetData(), (size_t)MemberSize * MemberCount)))
        {
            return;
        }

        auto& PlayerUniqueId =
            PlayerState->HasUniqueID() ? PlayerState->UniqueID : PlayerState->UniqueId;
        int32 KeptIndex = -1;

        for (int32 Index = 0; Index < MemberCount; Index++)
        {
            auto& Member = Members.Get(Index, MemberSize);
            if (LateSeasonUniqueIdsMatch(Member.MemberUniqueId, PlayerUniqueId))
            {
                KeptIndex = Index;
                break;
            }
        }

        int32 RemovedDuplicates = 0;
        if (KeptIndex >= 0)
        {
            for (int32 Index = Members.Num() - 1; Index > KeptIndex; Index--)
            {
                auto& Member = Members.Get(Index, MemberSize);
                if (LateSeasonUniqueIdsMatch(Member.MemberUniqueId, PlayerUniqueId))
                {
                    Members.Remove(Index, MemberSize);
                    RemovedDuplicates++;
                }
            }
        }

        FGameMemberInfo* StoredMember = nullptr;
        if (KeptIndex >= 0)
        {
            StoredMember = &Members.Get(KeptIndex, MemberSize);
        }
        else
        {
            auto Member = (FGameMemberInfo*)malloc(MemberSize);
            if (!Member)
                return;

            memset(Member, 0, MemberSize);
            Member->MostRecentArrayReplicationKey = -1;
            Member->ReplicationID = -1;
            Member->ReplicationKey = -1;
            Member->MemberUniqueId = PlayerUniqueId;
            StoredMember = &Members.Add(*Member, MemberSize);
            free(Member);
        }

        StoredMember->TeamIndex = PlayerState->TeamIndex;
        StoredMember->SquadId = PlayerState->HasSquadId() ? PlayerState->SquadId : (uint8)0;
        GameState->GameMemberInfoArray.MarkItemDirty(*StoredMember);
        if (RemovedDuplicates > 0)
            GameState->GameMemberInfoArray.MarkArrayDirty();

        auto NotifyGameMemberAdded =
            (void(*)(AFortGameStateAthena*, uint8_t, uint8_t, FUniqueNetIdRepl*))
            NotifyGameMemberAdded_;
        if (KeptIndex < 0 && NotifyGameMemberAdded)
        {
            NotifyGameMemberAdded(GameState, StoredMember->SquadId, StoredMember->TeamIndex,
                &StoredMember->MemberUniqueId);
        }

        SDK::DbgLog(
            "[Teams] FN17-18 GameMemberInfo upsert Team=%u Squad=%u Existing=%d DuplicatesRemoved=%d\n",
            (unsigned)StoredMember->TeamIndex, (unsigned)StoredMember->SquadId,
            KeptIndex >= 0 ? 1 : 0, RemovedDuplicates);
    }

    using FHeistStartEndGamePhase = bool(*)(AFortGameModeAthena*, AFortPlayerControllerAthena*,
            AActor*, const UFortWeaponItemDefinition*, uint8);

    FHeistStartEndGamePhase GHeistStartEndGamePhaseOG = nullptr;

    struct FHeistTeamWinNotificationState
    {
        UWorld* World = nullptr;
        AFortGameModeAthena* GameMode = nullptr;
        AFortPlayerControllerAthena* WinningPlayer = nullptr;
        std::vector<AFortPlayerControllerAthena*> NotifiedControllers;
    };

    FHeistTeamWinNotificationState GHeistTeamWinNotifications;

    bool IsActiveHeistMatch(AFortGameModeAthena* GameMode)
    {
        if (!FFortAthenaHeistCompatibility::IsSupportedBuild() || !IsSaneObject(GameMode) ||
            !IsSaneObject(GameMode->GameState))
        {
            return false;
        }

        auto GameState = GameMode->GameState;
        if (GameState->HasCurrentPlaylistInfo() && FPlaylistPropertyArray::StaticStruct())
        {
            const UFortPlaylistAthena* OverridePlaylist =
                FPlaylistPropertyArray::HasOverridePlaylist()
                    ? GameState->CurrentPlaylistInfo.OverridePlaylist : nullptr;
            const UFortPlaylistAthena* BasePlaylist = FPlaylistPropertyArray::HasBasePlaylist()
                    ? GameState->CurrentPlaylistInfo.BasePlaylist : nullptr;
            if ((IsSaneObject(const_cast<UFortPlaylistAthena*>(OverridePlaylist)) &&
                    FFortAthenaHeistCompatibility::IsHeistPlaylist(OverridePlaylist)) ||
                (IsSaneObject(const_cast<UFortPlaylistAthena*>(BasePlaylist)) &&
                    FFortAthenaHeistCompatibility::IsHeistPlaylist(BasePlaylist)))
            {
                return true;
            }
        }

        if (GameState->HasCurrentPlaylistData())
        {
            const UFortPlaylistAthena* Playlist = GameState->CurrentPlaylistData;
            return IsSaneObject(const_cast<UFortPlaylistAthena*>(Playlist)) &&
                FFortAthenaHeistCompatibility::IsHeistPlaylist(Playlist);
        }

        return false;
    }

    std::vector<AFortPlayerControllerAthena*> CaptureConnectedHeistTeammates(
        AFortPlayerControllerAthena* WinningPlayer)
    {
        std::vector<AFortPlayerControllerAthena*> Teammates;
        if (!IsSaneObject(WinningPlayer) || !IsSaneObject(WinningPlayer->PlayerState))
        {
            return Teammates;
        }

        auto WinningPlayerState = static_cast<AFortPlayerStateAthena*>(WinningPlayer->PlayerState);
        if (!WinningPlayerState->HasTeamIndex() || WinningPlayerState->TeamIndex < 3 ||
            WinningPlayerState->TeamIndex >= 250)
        {
            return Teammates;
        }

        auto World = UWorld::GetWorld();
        if (!IsSaneObject(World))
            return Teammates;

        auto Driver = static_cast<UNetDriver*>(World->NetDriver);
        if (!IsSaneObject(Driver))
            return Teammates;

        auto& Connections = Driver->ClientConnections;
        if (Connections.Num() < 0 || Connections.Num() > 256 ||
            Connections.Max() < Connections.Num() || Connections.Max() > 4096 ||
            (Connections.Num() > 0 && !SDK::MemReadable(Connections.GetData(),
                    sizeof(UNetConnection*) * Connections.Num())))
        {
            return Teammates;
        }

        for (int32 Index = 0; Index < Connections.Num(); ++Index)
        {
            auto Connection = Connections[Index];
            if (!IsSaneObject(Connection))
                continue;

            auto Controller = Connection->PlayerController;
            if (Controller == WinningPlayer || !IsSaneObject(Controller) ||
                !IsSaneObject(Controller->PlayerState))
            {
                continue;
            }

            auto PlayerState = static_cast<AFortPlayerStateAthena*>(Controller->PlayerState);
            if (!PlayerState->HasTeamIndex() || PlayerState->TeamIndex !=
                    WinningPlayerState->TeamIndex)
            {
                continue;
            }

            if (std::find(Teammates.begin(), Teammates.end(), Controller) == Teammates.end())
            {
                Teammates.push_back(Controller);
            }
        }

        return Teammates;
    }

    bool NotifyHeistTeammateOfWin(AFortPlayerControllerAthena* Controller, AActor* FinisherPawn,
        const UFortWeaponItemDefinition* FinishingWeapon, uint8 DeathCause)
    {
        if (!IsSaneObject(Controller))
            return false;

        UFunction* Function = Controller->GetFunction("ClientNotifyTeamWon");
        if (!Function)
            return false;

        const auto Parameters = Function->GetParamsNamed();
        if (Parameters.Size == 0 || Parameters.Size > 0x100 || Parameters.NameOffsetMap.size() != 3)
        {
            return false;
        }

        constexpr uint64 CPF_Parm = 0x0000000000000080;
        constexpr uint64 CPF_ReturnParm = 0x0000000000000400;
        uint32 FinisherPawnOffset = uint32(-1);
        uint32 FinishingWeaponOffset = uint32(-1);
        uint32 DeathCauseOffset = uint32(-1);

        for (const auto& Parameter : Parameters.NameOffsetMap)
        {
            if (!(Parameter.PropertyFlags & CPF_Parm) || (Parameter.PropertyFlags & CPF_ReturnParm))
            {
                return false;
            }

            uint32 ExpectedSize = 0;
            uint32* DestinationOffset = nullptr;
            if (Parameter.Name == "FinisherPawn")
            {
                ExpectedSize = sizeof(AActor*);
                DestinationOffset = &FinisherPawnOffset;
            }
            else if (Parameter.Name == "FinishingWeapon")
            {
                ExpectedSize = sizeof(UFortWeaponItemDefinition*);
                DestinationOffset = &FinishingWeaponOffset;
            }
            else if (Parameter.Name == "DeathCause")
            {
                ExpectedSize = sizeof(uint8);
                DestinationOffset = &DeathCauseOffset;
            }
            else
            {
                return false;
            }

            if (*DestinationOffset != uint32(-1) || Parameter.ElementSize != ExpectedSize ||
                Parameter.Offset > Parameters.Size ||
                ExpectedSize > Parameters.Size - Parameter.Offset)
            {
                return false;
            }

            *DestinationOffset = Parameter.Offset;
        }

        if (FinisherPawnOffset == uint32(-1) || FinishingWeaponOffset == uint32(-1) ||
            DeathCauseOffset == uint32(-1))
        {
            return false;
        }

        void* Memory = FMemory::Malloc(Parameters.Size);
        if (!Memory)
            return false;

        memset(Memory, 0, Parameters.Size);
        auto MutableFinishingWeapon = const_cast<UFortWeaponItemDefinition*>(FinishingWeapon);
        memcpy(static_cast<uint8*>(Memory) + FinisherPawnOffset, &FinisherPawn,
            sizeof(FinisherPawn));
        memcpy(static_cast<uint8*>(Memory) + FinishingWeaponOffset, &MutableFinishingWeapon,
            sizeof(MutableFinishingWeapon));
        memcpy(static_cast<uint8*>(Memory) + DeathCauseOffset, &DeathCause, sizeof(DeathCause));

        Controller->ProcessEvent(Function, Memory);
        FMemory::Free(Memory);
        return true;
    }

    bool HeistStartEndGamePhase(AFortGameModeAthena* GameMode,
        AFortPlayerControllerAthena* WinningPlayer, AActor* FinisherPawn,
        const UFortWeaponItemDefinition* FinishingWeapon, uint8 DeathCause)
    {
        if (!GHeistStartEndGamePhaseOG)
            return false;

        const bool bActiveHeistMatch = IsActiveHeistMatch(GameMode);
        static const FName WaitingPostMatchState(L"WaitingPostMatch");
        const bool bBeginningEndGame = IsSaneObject(GameMode) && GameMode->HasMatchState() &&
            GameMode->MatchState != WaitingPostMatchState;
        auto MatchWorld = UWorld::GetWorld();
        auto Teammates = bActiveHeistMatch ? CaptureConnectedHeistTeammates(WinningPlayer)
            : std::vector<AFortPlayerControllerAthena*>{};

        const bool bResult = GHeistStartEndGamePhaseOG(GameMode, WinningPlayer, FinisherPawn,
            FinishingWeapon, DeathCause);

        if (!bActiveHeistMatch)
            return bResult;

        auto World = UWorld::GetWorld();
        if (World != MatchWorld || !IsSaneObject(World))
            return bResult;

        auto MarkControllerWon = [](AFortPlayerControllerAthena* Controller)
            {
                if (!IsSaneObject(Controller) || !IsSaneObject(Controller->PlayerState))
                {
                    return;
                }

                auto PlayerState = static_cast<AFortPlayerStateAthena*>(Controller->PlayerState);
                if (PlayerState->HasbHasWonAGame())
                {
                    PlayerState->bHasWonAGame = true;
                    PlayerState->ForceNetUpdate();
                }
            };

        MarkControllerWon(WinningPlayer);
        for (auto Controller : Teammates)
            MarkControllerWon(Controller);

        if (Teammates.empty())
            return bResult;

        if (GHeistTeamWinNotifications.World != World ||
            GHeistTeamWinNotifications.GameMode != GameMode ||
            GHeistTeamWinNotifications.WinningPlayer != WinningPlayer || bBeginningEndGame)
        {
            GHeistTeamWinNotifications.World = World;
            GHeistTeamWinNotifications.GameMode = GameMode;
            GHeistTeamWinNotifications.WinningPlayer = WinningPlayer;
            GHeistTeamWinNotifications.NotifiedControllers.clear();
        }

        int32 NotifiedCount = 0;
        for (auto Controller : Teammates)
        {
            if (!IsSaneObject(Controller) || !IsSaneObject(Controller->PlayerState) || std::find(
                    GHeistTeamWinNotifications.NotifiedControllers.begin(),
                    GHeistTeamWinNotifications.NotifiedControllers.end(), Controller) !=
                    GHeistTeamWinNotifications.NotifiedControllers.end())
            {
                continue;
            }

            if (NotifyHeistTeammateOfWin(Controller, FinisherPawn, FinishingWeapon, DeathCause))
            {
                GHeistTeamWinNotifications.NotifiedControllers.push_back(Controller);
                ++NotifiedCount;
            }
        }

        SDK::DbgLog("[Heist] StartEndGamePhase notified %d/%d connected teammate(s)\n",
            NotifiedCount, static_cast<int32>(Teammates.size()));
        return bResult;
    }

    struct FHeistUnwindInfoHeader
    {
        uint8 VersionAndFlags;
        uint8 PrologSize;
        uint8 CodeCount;
        uint8 FrameRegisterAndOffset;
    };

    static_assert(sizeof(FHeistUnwindInfoHeader) == 4, "Unexpected x64 unwind header size");

    uintptr_t FindHeistRuntimeFunctionStart(uintptr_t ControlPc, uintptr_t TextStart,
        uintptr_t TextEnd)
    {
        if (!ControlPc || ControlPc < TextStart || ControlPc >= TextEnd)
            return 0;

        DWORD64 RuntimeImageBase = 0;
        PRUNTIME_FUNCTION Entry = RtlLookupFunctionEntry(static_cast<DWORD64>(ControlPc),
            &RuntimeImageBase, nullptr);
        const uintptr_t ExpectedImageBase = Memcury::PE::GetModuleBase();
        if (!Entry || !RuntimeImageBase || static_cast<uintptr_t>(RuntimeImageBase) !=
                ExpectedImageBase)
        {
            return 0;
        }

        constexpr uint8 UnwindFlagChainInfo = 0x4;
        struct FRuntimeFunctionIdentity
        {
            DWORD BeginAddress;
            DWORD EndAddress;
            DWORD UnwindData;
        };
        FRuntimeFunctionIdentity VisitedEntries[16]{};
        int32 VisitedEntryCount = 0;

        for (int32 Depth = 0; Depth < 16; ++Depth)
        {
            if (!SDK::MemReadable(Entry, sizeof(*Entry)))
                return 0;

            const FRuntimeFunctionIdentity Identity{
                Entry->BeginAddress, Entry->EndAddress, Entry->UnwindData
            };
            for (int32 Index = 0; Index < VisitedEntryCount; ++Index)
            {
                const auto& Visited = VisitedEntries[Index];
                if (Visited.BeginAddress == Identity.BeginAddress &&
                    Visited.EndAddress == Identity.EndAddress &&
                    Visited.UnwindData == Identity.UnwindData)
                {
                    return 0;
                }
            }
            VisitedEntries[VisitedEntryCount++] = Identity;

            if (Identity.BeginAddress >= Identity.EndAddress)
                return 0;

            const uintptr_t BeginAddress = ExpectedImageBase + Identity.BeginAddress;
            const uintptr_t EndAddress = ExpectedImageBase + Identity.EndAddress;
            if (BeginAddress < ExpectedImageBase || EndAddress < ExpectedImageBase ||
                BeginAddress < TextStart || EndAddress > TextEnd)
            {
                return 0;
            }

            const uintptr_t UnwindInfoAddress = ExpectedImageBase + Identity.UnwindData;
            if (UnwindInfoAddress < ExpectedImageBase)
                return 0;

            auto UnwindInfo = reinterpret_cast<const FHeistUnwindInfoHeader*>(UnwindInfoAddress);
            if (!SDK::MemReadable(UnwindInfo, sizeof(FHeistUnwindInfoHeader)) ||
                (UnwindInfo->VersionAndFlags & 0x7) != 1)
            {
                return 0;
            }

            const uint8 Flags = UnwindInfo->VersionAndFlags >> 3;
            if (!(Flags & UnwindFlagChainInfo))
                return BeginAddress;
            if (Flags != UnwindFlagChainInfo)
                return 0;

            const size_t AlignedCodeCount = (static_cast<size_t>(UnwindInfo->CodeCount) + 1u) &
                ~size_t(1);
            const uintptr_t ChainedEntryAddress = UnwindInfoAddress +
                sizeof(FHeistUnwindInfoHeader) + AlignedCodeCount * sizeof(uint16);
            if (ChainedEntryAddress < UnwindInfoAddress)
                return 0;

            auto ChainedEntry = reinterpret_cast<PRUNTIME_FUNCTION>(ChainedEntryAddress);
            if (!SDK::MemReadable(ChainedEntry, sizeof(*ChainedEntry)))
            {
                return 0;
            }

            Entry = ChainedEntry;
        }

        return 0;
    }

    uintptr_t FindHeistStartEndGamePhase()
    {
        if (!FFortAthenaHeistCompatibility::IsSupportedBuild())
            return 0;

        auto StringReference = Memcury::Scanner::FindStringRef(
            L"FortGameModeAthena: %s won the match!", false);
        if (!StringReference.IsValid())
            return 0;

        const uintptr_t ReferenceAddress = StringReference.Get();
        auto TextSection = Memcury::PE::Section::GetSection(".text");
        const uintptr_t TextStart = TextSection.GetSectionStart().Get();
        const uintptr_t TextEnd = TextSection.GetSectionEnd().Get();
        if (!ReferenceAddress || ReferenceAddress < TextStart || ReferenceAddress >= TextEnd ||
            !SDK::MemReadable((void*)ReferenceAddress, 7))
        {
            return 0;
        }

        const uintptr_t FunctionAddress = FindHeistRuntimeFunctionStart(
                ReferenceAddress, TextStart, TextEnd);
        const uintptr_t ValidatedFunctionAddress = FunctionAddress ? FindHeistRuntimeFunctionStart(
                      FunctionAddress, TextStart, TextEnd) : 0;

        constexpr uintptr_t MaxFunctionSpan = 0x10000;
        if (!FunctionAddress || ValidatedFunctionAddress != FunctionAddress ||
            FunctionAddress < TextStart || FunctionAddress >= TextEnd ||
            FunctionAddress > ReferenceAddress ||
            ReferenceAddress - FunctionAddress > MaxFunctionSpan ||
            FunctionAddress + 16 > TextEnd || !SDK::MemReadable((void*)FunctionAddress, 16))
        {
            SDK::DbgLog(
                "[Heist] rejected StartEndGamePhase resolver ref=%p function=%p text=[%p,%p)\n",
                (void*)ReferenceAddress, (void*)FunctionAddress, (void*)TextStart, (void*)TextEnd);
            return 0;
        }

        return FunctionAddress;
    }

    void InstallHeistStartEndGamePhaseHook()
    {
        if (!FFortAthenaHeistCompatibility::IsSupportedBuild())
            return;

        const uintptr_t Address = FindHeistStartEndGamePhase();
        if (!Address)
        {
            SDK::DbgLog(
                "[Heist] StartEndGamePhase resolver unavailable; team-win bridge disabled\n");
            return;
        }

        Utils::Hook(Address, HeistStartEndGamePhase, GHeistStartEndGamePhaseOG);
        SDK::DbgLog("[Heist] StartEndGamePhase team-win bridge installed at %p original=%p\n",
            (void*)Address, (void*)GHeistStartEndGamePhaseOG);
    }

    bool IsCarminePlaylist(const UFortPlaylistAthena* Playlist)
    {
        if (VersionInfo.FortniteVersion != 4.20 || !Playlist)
            return false;

        static const FName CarminePlaylistName(L"Playlist_Carmine");
        return Playlist->Name == CarminePlaylistName;
    }

    uintptr_t ValidateCarminePlaylistFunction(uintptr_t Address)
    {
        if (!Address)
            return 0;

        auto TextSection = Memcury::PE::Section::GetSection(".text");
        const uintptr_t TextStart = TextSection.GetSectionStart().Get();
        const uintptr_t TextEnd = TextSection.GetSectionEnd().Get();
        if (!TextStart || TextEnd <= TextStart || Address < TextStart || Address >= TextEnd)
        {
            return 0;
        }

        return FindHeistRuntimeFunctionStart(Address, TextStart, TextEnd) == Address &&
                SDK::MemReadable((void*)Address, 16) ? Address : 0;
    }

    uintptr_t FindCarminePlaylistDataLoader()
    {
        static bool bInitialized = false;
        static uintptr_t Address = 0;
        if (bInitialized)
            return Address;

        bInitialized = true;
        if (VersionInfo.FortniteVersion != 4.20)
            return 0;

        auto StringReference = Memcury::Scanner::FindStringRef(
                L"PLAYLIST: Playlist Object is loading its assets in "
                L"AFortGameStateAthena::LoadCurrentPlaylistData(), "
                L"PlaylistName is %s (Server Side)", false);
        if (!StringReference.IsValid())
        {
            StringReference = Memcury::Scanner::FindStringRef(
                    L"PLAYLIST: Playlist Object is loading its assets in "
                    L"AFortGameStateAthena::LoadCurrentPlaylistData(), "
                    L"PlaylistName is %s (Client Side)", false);
        }

        if (StringReference.IsValid())
        {
            auto TextSection = Memcury::PE::Section::GetSection(".text");
            Address = FindHeistRuntimeFunctionStart(StringReference.Get(),
                TextSection.GetSectionStart().Get(), TextSection.GetSectionEnd().Get());
            Address = ValidateCarminePlaylistFunction(Address);
        }

        SDK::DbgLog("[Carmine] LoadCurrentPlaylistData resolver=%p\n", (void*)Address);
        return Address;
    }

    uintptr_t FindCarminePlaylistDataInitializer()
    {
        static bool bInitialized = false;
        static uintptr_t Address = 0;
        if (bInitialized)
            return Address;

        bInitialized = true;
        if (VersionInfo.FortniteVersion != 4.20)
            return 0;

        Address = Memcury::Scanner::FindPattern("40 53 48 83 EC ? 48 8B D9 48 8B 89 ? ? ? ? "
                "48 85 C9 74 ? 80 BB", false).Get();
        Address = ValidateCarminePlaylistFunction(Address);

        SDK::DbgLog("[Carmine] InitializePlaylistDataPreDataLoad resolver=%p\n", (void*)Address);
        return Address;
    }

    void LoadCarminePlaylistData(AFortGameStateAthena* GameState,
        const UFortPlaylistAthena* Playlist)
    {
        if (!IsCarminePlaylist(Playlist) || !IsSaneObject(GameState))
        {
            return;
        }

        if (auto OnRepCurrentPlaylistId = GameState->GetFunction("OnRep_CurrentPlaylistId"))
        {
            GameState->ProcessEvent(OnRepCurrentPlaylistId, nullptr);
        }
        else
        {
            SDK::DbgLog("[Carmine] OnRep_CurrentPlaylistId unavailable; "
                "playlist data load skipped\n");
            return;
        }

        if (!GameState->HasbPlaylistDataIsLoaded() ||
            !GameState->HasbPlaylistDataIsActivelyLoading())
        {
            SDK::DbgLog("[Carmine] playlist load-state properties unavailable; "
                "native data load skipped\n");
            return;
        }

        if (GameState->bPlaylistDataIsLoaded || GameState->bPlaylistDataIsActivelyLoading)
        {
            SDK::DbgLog("[Carmine] playlist data already loaded/loading\n");
            return;
        }

        auto ReflectedInitialize = GameState->GetFunction("InitializePlaylistDataPreDataLoad");
        auto ReflectedLoad = GameState->GetFunction("LoadCurrentPlaylistData");
        if (ReflectedInitialize && ReflectedLoad)
        {
            auto MatchWorld = UWorld::GetWorld();
            GameState->ProcessEvent(ReflectedInitialize, nullptr);
            if (UWorld::GetWorld() != MatchWorld || !IsSaneObject(GameState))
            {
                return;
            }

            GameState->ProcessEvent(ReflectedLoad, nullptr);
            SDK::DbgLog("[Carmine] reflected playlist-data load requested\n");
            return;
        }

        const uintptr_t InitializeAddress = FindCarminePlaylistDataInitializer();
        const uintptr_t LoadAddress = FindCarminePlaylistDataLoader();
        if (!InitializeAddress || !LoadAddress)
        {
            SDK::DbgLog("[Carmine] native playlist-data pipeline unresolved; "
                "load skipped\n");
            return;
        }

        auto MatchWorld = UWorld::GetWorld();
        auto InitializePlaylistData = reinterpret_cast<void(*)(AFortGameStateAthena*)>(
                InitializeAddress);
        auto LoadCurrentPlaylistData = reinterpret_cast<void(*)(AFortGameStateAthena*)>(
                LoadAddress);

        InitializePlaylistData(GameState);
        if (UWorld::GetWorld() != MatchWorld || !IsSaneObject(GameState))
        {
            return;
        }

        LoadCurrentPlaylistData(GameState);
        SDK::DbgLog("[Carmine] native playlist-data load requested\n");
    }

    struct FNative1040PlaylistPublishState
    {
        UWorld* World = nullptr;
        AFortGameStateAthena* GameState = nullptr;
        const UFortPlaylistAthena* Playlist = nullptr;
        bool bPublished = false;
    };

    FNative1040PlaylistPublishState
        GNative1040PlaylistPublishState;

    void RefreshPlaylistReflectionCache(AFortGameStateAthena* GameState)
    {
        if (!GameState || !GameState->Class)
            return;

        const int32 PreviousInfoOffset = AFortGameStateAthena::CurrentPlaylistInfo__Offset;
        const int32 PreviousDataOffset = AFortGameStateAthena::CurrentPlaylistData__Offset;

        AFortGameStateAthena::CurrentPlaylistInfo__Offset = static_cast<int32>(
                GameState->GetOffset("CurrentPlaylistInfo"));
        AFortGameStateAthena::CurrentPlaylistData__Offset = static_cast<int32>(
                GameState->GetOffset("CurrentPlaylistData"));

        const auto PlaylistInfoStruct = FindStruct("PlaylistPropertyArray");
        if (PlaylistInfoStruct)
        {
            FPlaylistPropertyArray::BasePlaylist__Offset = static_cast<int32>(
                    PlaylistInfoStruct->GetOffset("BasePlaylist"));
            FPlaylistPropertyArray::OverridePlaylist__Offset = static_cast<int32>(
                    PlaylistInfoStruct->GetOffset("OverridePlaylist"));
            FPlaylistPropertyArray::PlaylistReplicationKey__Offset = static_cast<int32>(
                    PlaylistInfoStruct->GetOffset("PlaylistReplicationKey"));
        }
        else
        {
            FPlaylistPropertyArray::BasePlaylist__Offset = -1;
            FPlaylistPropertyArray::OverridePlaylist__Offset = -1;
            FPlaylistPropertyArray::PlaylistReplicationKey__Offset = -1;
        }

        const auto ClassName = GameState->Class->Name.ToString();
        SDK::DbgLog("[Playlist] reflection refresh class=%s previousInfo=%d "
            "previousData=%d info=%d data=%d struct=%p base=%d "
            "override=%d key=%d FN=%.2f UE=%.2f\n", ClassName.c_str(), PreviousInfoOffset,
            PreviousDataOffset, AFortGameStateAthena::CurrentPlaylistInfo__Offset,
            AFortGameStateAthena::CurrentPlaylistData__Offset, (void*)PlaylistInfoStruct,
            FPlaylistPropertyArray::BasePlaylist__Offset,
            FPlaylistPropertyArray::OverridePlaylist__Offset,
            FPlaylistPropertyArray::PlaylistReplicationKey__Offset, VersionInfo.FortniteVersion,
            VersionInfo.EngineVersion);
    }

    const UFortPlaylistAthena* GetPublishedPlaylist(AFortGameStateAthena* GameState)
    {
        if (!IsSaneObject(GameState))
            return nullptr;

        const bool bHasPlaylistInfo = GameState->HasCurrentPlaylistInfo();
        const bool bHasBasePlaylist = FPlaylistPropertyArray::BasePlaylist__Offset >= 0;
        const bool bHasOverridePlaylist = FPlaylistPropertyArray::OverridePlaylist__Offset >= 0;

        if (VersionInfo.EngineVersion < 4.24 && bHasPlaylistInfo && bHasBasePlaylist)
        {
            const auto BasePlaylist = GameState->CurrentPlaylistInfo.BasePlaylist;
            if (IsSanePlaylist(BasePlaylist))
                return BasePlaylist;
        }

        if (bHasPlaylistInfo && (bHasBasePlaylist || bHasOverridePlaylist))
        {
            if (bHasOverridePlaylist)
            {
                if (const auto OverridePlaylist = GameState->CurrentPlaylistInfo.OverridePlaylist)
                {
                    if (IsSanePlaylist(OverridePlaylist))
                        return OverridePlaylist;
                }
            }
            if (bHasBasePlaylist)
            {
                const auto BasePlaylist = GameState->CurrentPlaylistInfo.BasePlaylist;
                if (IsSanePlaylist(BasePlaylist))
                    return BasePlaylist;
            }
        }

        if (GameState->HasCurrentPlaylistData())
        {
            const auto Playlist = GameState->CurrentPlaylistData;
            if (IsSanePlaylist(Playlist))
                return Playlist;
        }

        return nullptr;
    }

    const UFortPlaylistAthena* ResolveActivePlaylist(AFortGameStateAthena* GameState)
    {
        if (const auto Published = GetPublishedPlaylist(GameState))
            return Published;

        // Several event builds (18.40) expose CurrentPlaylistInfo without a readable BasePlaylist and omit CurrentPlaylistData.
        auto Configured = FindObject<UFortPlaylistAthena>(FConfiguration::Playlist);
        if (IsSanePlaylist(Configured))
            return Configured;

        auto DefaultPlaylist = FindObject<UFortPlaylistAthena>(L"/Game/Athena/Playlists/"
            L"Playlist_DefaultSolo.Playlist_DefaultSolo");
        return IsSanePlaylist(DefaultPlaylist) ? DefaultPlaylist : nullptr;
    }

    bool PublishNative1040Playlist(AFortGameStateAthena* GameState,
        const UFortPlaylistAthena* Playlist)
    {
        if (!IsSaneObject(GameState) || !FFortAthenaNativeLTMCompatibility::
                IsTargetPlaylist(Playlist))
        {
            return false;
        }

        UWorld* World = UWorld::GetWorld();
        auto& State = GNative1040PlaylistPublishState;
        if (State.World != World || State.GameState != GameState || State.Playlist != Playlist)
        {
            State = {};
            State.World = World;
            State.GameState = GameState;
            State.Playlist = Playlist;
        }
        if (State.bPublished)
            return true;

        if (GameState->HasMapInfo() && !GameState->MapInfo)
            return false;

        State.bPublished = true;
        FFortAthenaNativeLTMCompatibility::BeginPlaylistPublication(GameState, Playlist);
        GameState->OnRep_CurrentPlaylistId();
        GameState->OnRep_CurrentPlaylistInfo();
        FFortAthenaNativeLTMCompatibility::EndPlaylistPublication(GameState, Playlist);

        SDK::DbgLog("[NativeLTM] published 10.40 playlist once after MapInfo "
            "(id=%d name=%s)\n", Playlist->PlaylistId, Playlist->Name.ToString().c_str());
        FFortAthenaNativeLTMCompatibility::PreparePlaylist(GameState, Playlist);
        return true;
    }
}

const UFortPlaylistAthena* AFortGameMode::GetActivePlaylist(AFortGameStateAthena* GameState)
{
    return ResolveActivePlaylist(GameState);
}

void SetupPlaylist(AFortGameMode* GameMode, AFortGameStateAthena* GameState)
{
    auto Playlist = FindObject<UFortPlaylistAthena>(FConfiguration::Playlist);

    if (!Playlist)
        Playlist = FindObject<UFortPlaylistAthena>(L"/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");

    if (Playlist)
    {
        RefreshPlaylistReflectionCache(GameState);

        AFortPlayerControllerAthena::ApplyConfiguredRespawnPolicy();

        const bool bIsCarminePlaylist = IsCarminePlaylist(Playlist);
        const bool bIsNative1040LTM = FFortAthenaNativeLTMCompatibility::IsTargetPlaylist(Playlist);
        const bool bIsOriginalFoodFight = FFortAthenaNativeLTMCompatibility::
                IsOriginalFoodFightPlaylist(Playlist);

        if (FConfiguration::bForceRespawns)
        {
            if (Playlist->HasbRespawnInAir())
                Playlist->bRespawnInAir = true;
            if (Playlist->HasRespawnHeight())
            {
                Playlist->RespawnHeight.Curve.CurveTable = nullptr;
                Playlist->RespawnHeight.Curve.RowName = FName();
                Playlist->RespawnHeight.Value = FConfiguration::RespawnHeight;
            }
            if (Playlist->HasRespawnTime())
            {
                Playlist->RespawnTime.Curve.CurveTable = nullptr;
                Playlist->RespawnTime.Curve.RowName = FName();
                Playlist->RespawnTime.Value = FConfiguration::RespawnTime;
            }

            if (Playlist->HasRespawnType())
            {
                if (FConfiguration::PermanentRespawn)
                    Playlist->RespawnType = 1; // InfiniteRespawn
                else
                    Playlist->RespawnType = 2; // InfiniteRespawnExceptStorm
            }
        }
        if ((FConfiguration::bForceRespawns || FConfiguration::bJoinInProgress))
        {
            if (Playlist->HasbAllowJoinInProgress())
                Playlist->bAllowJoinInProgress = true;
            if (Playlist->HasJoinInProgressMatchType())
                Playlist->JoinInProgressMatchType = UKismetTextLibrary::Conv_StringToText(FString(L"Creative"));
        }
        {
            if (Playlist->HasGarbageCollectionFrequency())
                Playlist->GarbageCollectionFrequency = 9999999999999999.f; // easier than hooking collectgarbage
            if (GameMode->HasPlaylistHotfixOriginalGCFrequency())
                GameMode->PlaylistHotfixOriginalGCFrequency = 9999999999999999.f;
            if (GameMode->HasbDisableGCOnServerDuringMatch())
                GameMode->bDisableGCOnServerDuringMatch = true;
            if (GameMode->HasbPlaylistHotfixChangedGCDisabling())
                GameMode->bPlaylistHotfixChangedGCDisabling = true;
        }
        const bool bHasCurrentPlaylistInfo = GameState->HasCurrentPlaylistInfo();
        const bool bHasPlaylistInfoLayout = bHasCurrentPlaylistInfo &&
            FPlaylistPropertyArray::BasePlaylist__Offset >= 0 &&
            FPlaylistPropertyArray::PlaylistReplicationKey__Offset >= 0;
        const bool bUseLegacyPlaylistInfo = VersionInfo.EngineVersion < 4.24 &&
            bHasPlaylistInfoLayout;
        SDK::DbgLog("[Playlist] setup gameState=%p playlist=%p name=%s "
            "hasInfo=%d hasData=%d infoOffset=%d dataOffset=%d "
            "baseOffset=%d keyOffset=%d legacy=%d FN=%.2f UE=%.2f\n", (void*)GameState,
            (void*)Playlist, Playlist->Name.ToString().c_str(), (int)bHasCurrentPlaylistInfo,
            (int)GameState->HasCurrentPlaylistData(),
            AFortGameStateAthena::CurrentPlaylistInfo__Offset,
            AFortGameStateAthena::CurrentPlaylistData__Offset,
            FPlaylistPropertyArray::BasePlaylist__Offset,
            FPlaylistPropertyArray::PlaylistReplicationKey__Offset, (int)bUseLegacyPlaylistInfo,
            VersionInfo.FortniteVersion, VersionInfo.EngineVersion);
        if (bUseLegacyPlaylistInfo)
        {
            GameState->CurrentPlaylistInfo.BasePlaylist = Playlist;
            if ((ShouldRepairLateSeasonTeams() || FFortAthenaHeistCompatibility::IsHeistPlaylist(
                        Playlist) || bIsNative1040LTM || bIsOriginalFoodFight ||
                    bIsCarminePlaylist) && FPlaylistPropertyArray::HasOverridePlaylist())
            {
                GameState->CurrentPlaylistInfo.OverridePlaylist = Playlist;
            }
            GameState->CurrentPlaylistInfo.PlaylistReplicationKey++;
            GameState->CurrentPlaylistInfo.MarkArrayDirty();
            if (!bIsNative1040LTM)
                GameState->OnRep_CurrentPlaylistInfo();

            SDK::DbgLog("[Playlist] legacy publication gameState=%p playlist=%p "
                "name=%s key=%d FN=%.2f UE=%.2f\n", (void*)GameState, (void*)Playlist,
                Playlist->Name.ToString().c_str(),
                GameState->CurrentPlaylistInfo.PlaylistReplicationKey, VersionInfo.FortniteVersion,
                VersionInfo.EngineVersion);
        }
        else
        {
            const bool bUseReflectedPlaylistInfo = bHasPlaylistInfoLayout;
            if (bUseReflectedPlaylistInfo)
            {
                GameState->CurrentPlaylistInfo.BasePlaylist = Playlist;
                if ((ShouldRepairLateSeasonTeams() ||
                        FFortAthenaHeistCompatibility::IsHeistPlaylist(Playlist) ||
                        bIsNative1040LTM || bIsOriginalFoodFight || bIsCarminePlaylist) &&
                    FPlaylistPropertyArray::HasOverridePlaylist())
                {
                    GameState->CurrentPlaylistInfo.OverridePlaylist = Playlist;
                }
                GameState->CurrentPlaylistInfo.PlaylistReplicationKey++;
                GameState->CurrentPlaylistInfo.MarkArrayDirty();
                if (!bIsNative1040LTM)
                    GameState->OnRep_CurrentPlaylistInfo();
            }
            else if (GameState->HasCurrentPlaylistData())
            {
                GameState->CurrentPlaylistData = Playlist;
                GameState->OnRep_CurrentPlaylistData();
            }
        }

        GameMode->CurrentPlaylistId = Playlist->PlaylistId;
        if (GameState->HasCurrentPlaylistId())
        {
            GameState->CurrentPlaylistId = Playlist->PlaylistId;
            if (bIsCarminePlaylist)
            {
                LoadCarminePlaylistData(GameState, Playlist);
            }
        }
        if (GameMode->HasCurrentPlaylistName())
            GameMode->CurrentPlaylistName = Playlist->PlaylistName;

        if (GameMode->GameSession->HasMaxPlayers())
            GameMode->GameSession->MaxPlayers = Playlist->MaxPlayers;

        if (GameState->HasAirCraftBehavior() && Playlist->HasAirCraftBehavior())
            GameState->AirCraftBehavior = Playlist->AirCraftBehavior;
        if (GameState->HasCachedSafeZoneStartUp() && Playlist->HasSafeZoneStartUp())
            GameState->CachedSafeZoneStartUp = Playlist->SafeZoneStartUp;

        const bool bIsHeistPlaylist = FFortAthenaHeistCompatibility::IsHeistPlaylist(Playlist);
        if (bIsHeistPlaylist || bIsNative1040LTM || bIsOriginalFoodFight ||
            ShouldRepairLateSeasonTeams())
        {
            SyncPlaylistTeamSettings(GameMode, GameState, Playlist);
        }

        // Never force DBNO in solo: some builds (15.30) take the downed branch without a valid transition and leave a pawn alive at zero health.
        bool bDBNOOn = FConfiguration::bEnableDBNO && IsTeamPlaylist(Playlist) &&
            DoesPlaylistAllowDBNO(Playlist);
        bool bAlwaysDBNO = false;
        if (GameMode->HasbEnableDBNO())
            GameMode->bEnableDBNO = bDBNOOn;
        if (GameMode->HasbDBNOEnabled())
            GameMode->bDBNOEnabled = bDBNOOn;
        if (GameState->HasbDBNOEnabledForGameMode())
            GameState->bDBNOEnabledForGameMode = bDBNOOn;
        SetDBNODeathEnabled(GameState, bDBNOOn);
        if (GameMode->HasbAlwaysDBNO())
            GameMode->bAlwaysDBNO = bAlwaysDBNO;

        bIsLargeTeamGame = Playlist->bIsLargeTeamGame;

        if (ShouldRepairLateSeasonTeams())
        {
            EnsureLateSeasonTeamObjects(GameMode, GameState, GetPlaylistFirstTeam(Playlist));
            ApplyLateSeasonDBNOSettings(GameMode, GameState, Playlist, "playlist");
            if (GLateSeasonHumanTeams.GameMode != GameMode ||
                GLateSeasonHumanTeams.World != UWorld::GetWorld() ||
                GLateSeasonHumanTeams.Playlist != Playlist)
            {
                ResetLateSeasonHumanTeams(GameMode, Playlist);
            }
            SDK::DbgLog(
                "[Teams] FN17-18 allocator reset: FirstTeam=%u MaxSquadSize=%d LargeTeam=%d\n",
                (unsigned)GLateSeasonHumanTeams.FirstTeam,
                Playlist->HasMaxSquadSize() ? Playlist->MaxSquadSize : 1,
                Playlist->HasbIsLargeTeamGame() ? (int)Playlist->bIsLargeTeamGame : 0);
        }

        FFortAthenaHeistCompatibility::PreparePlaylist(GameState, Playlist);
        FFortAthenaScoreRoyaleCompatibility::PreparePlaylist(GameState, Playlist);
        FFortAthenaTournamentStatsCompatibility::PreparePlaylist(
            GameState, Playlist);
        if (bIsNative1040LTM)
            PublishNative1040Playlist(GameState, Playlist);
        FFortAthenaNativeLTMCompatibility::PreparePlaylist(GameState, Playlist);
    }
    else
    {
        GameState->CurrentPlaylistId = GameMode->CurrentPlaylistId = 0;

        if (GameMode->GameSession->HasMaxPlayers())
            GameMode->GameSession->MaxPlayers = 100;
    }
}

static bool FindLegacyLateGameSafeZoneCenter(FVector& OutCenter)
{
    TArray<ABuildingFoundation*> Foundations;
    Utils::GetAll<ABuildingFoundation>(Foundations);

    const int FoundationCount = Foundations.Num();
    if (FoundationCount <= 0)
    {
        Foundations.Free();
        return false;
    }

    const int StartIndex = rand() % FoundationCount;
    bool bFound = false;
    for (int Offset = 0; Offset < FoundationCount; Offset++)
    {
        auto Foundation = Foundations[(StartIndex + Offset) % FoundationCount];
        if (!Foundation)
            continue;

        auto Candidate = Foundation->K2_GetActorLocation();
        if (!std::isfinite(Candidate.X) || !std::isfinite(Candidate.Y) || Candidate.IsZero())
            continue;

        OutCenter = Candidate;
        bFound = true;
        break;
    }

    Foundations.Free();
    return bFound;
}

static const UFortPlaylistAthena* GetLegacySafeZonePlaylist(AFortGameMode* GameMode)
{
    if (GameMode && GameMode->GameState && VersionInfo.FortniteVersion >= 3.5 &&
        GameMode->HasWarmupRequiredPlayerCount())
    {
        auto GameState = (AFortGameStateAthena*)GameMode->GameState;
        if (GameState->HasCurrentPlaylistInfo())
            return GameState->CurrentPlaylistInfo.BasePlaylist;
        if (GameState->HasCurrentPlaylistData())
            return GameState->CurrentPlaylistData;
    }

    auto Playlist = FindObject<UFortPlaylistAthena>(FConfiguration::Playlist);
    return Playlist ? Playlist : FindObject<UFortPlaylistAthena>(
        L"/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");
}

static const UFortPlaylistAthena* GetConfiguredSafeZonePlaylist()
{
    auto Playlist = FindObject<UFortPlaylistAthena>(FConfiguration::Playlist);
    return Playlist ? Playlist : FindObject<UFortPlaylistAthena>(
        L"/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");
}

static int GetLegacySafeZoneLocationCount(AFortGameMode* GameMode)
{
    int RequiredLocationCount = 0;
    auto Playlist = GetLegacySafeZonePlaylist(GameMode);
    if (Playlist && Playlist->HasLastSafeZoneIndex() && Playlist->LastSafeZoneIndex >= 0 &&
        Playlist->LastSafeZoneIndex < 32)
    {
        RequiredLocationCount = Playlist->LastSafeZoneIndex + 1;
    }

    auto GameState = GameMode ? (AFortGameStateAthena*)GameMode->GameState : nullptr;
    auto MapInfo = GameState && GameState->HasMapInfo() ? GameState->MapInfo : nullptr;
    if (RequiredLocationCount <= 0 && MapInfo)
    {
        if (MapInfo->HasSafeZoneDefinitions() && MapInfo->SafeZoneDefinitions.Num() > 0)
            RequiredLocationCount = MapInfo->SafeZoneDefinitions.Num();
        else if (MapInfo->HasSafeZoneDefinition() && FFortSafeZoneDefinition::HasCount())
            RequiredLocationCount = (int)MapInfo->SafeZoneDefinition.Count.Evaluate(0.0f);
    }

    if (RequiredLocationCount <= 0 || RequiredLocationCount > 32)
        RequiredLocationCount = 12;

    const int MinimumLocationCount = FConfiguration::LateGameZone + 1;
    if (RequiredLocationCount < MinimumLocationCount)
        RequiredLocationCount = MinimumLocationCount;
    return RequiredLocationCount;
}

TArray<FFortSafeZonePhaseInfo> Phases;
static TWeakObjectPtr<UWorld> GManagedSafeZonePhasesWorld;
static TWeakObjectPtr<AFortAthenaMapInfo> GManagedSafeZonePhasesMapInfo;

int32 AFortGameMode::ResolveMovingSafeZonePreflightCapacity(AFortGameMode* GameMode,
    AFortAthenaMapInfo* MapInfo)
{
    int32 Capacity = CustomSafeZoneRuntime::ResolveNativePhaseCapacity(MapInfo);

    if (VersionInfo.FortniteVersion < 21.10f && GameMode && GameMode->HasSafeZoneLocations() &&
        GameMode->SafeZoneLocations.IsValid())
    {
        const int32 LocationCount = GameMode->SafeZoneLocations.Num();
        if (LocationCount > 0 && LocationCount <= 64)
        {
            Capacity = Capacity > 0 ? (std::min)(Capacity, LocationCount) : LocationCount;
        }
    }

    const auto Playlist = GetConfiguredSafeZonePlaylist();
    if (Playlist && Playlist->HasLastSafeZoneIndex() && Playlist->LastSafeZoneIndex >= 0 &&
        Playlist->LastSafeZoneIndex < 64)
    {
        const int32 PlaylistCapacity = Playlist->LastSafeZoneIndex + 1;
        Capacity = Capacity > 0 ? (std::min)(Capacity, PlaylistCapacity) : PlaylistCapacity;
    }

    auto TightenToPopulatedArray = [&](const int32 Count)
    {
        if (Count <= 0 || Count > 64)
            return;
        Capacity = Capacity > 0 ? (std::min)(Capacity, Count) : Count;
    };

    AFortSafeZoneIndicator* Indicator = nullptr;
    if (VersionInfo.FortniteVersion >= 25.20f)
    {
        auto PhaseLogic = CustomSafeZoneRuntime::ResolveLiveComponentPhaseLogic(UWorld::GetWorld());
        if (PhaseLogic && PhaseLogic->HasSafeZoneIndicator())
            Indicator = PhaseLogic->SafeZoneIndicator;
    }
    else if (GameMode && GameMode->HasSafeZoneIndicator())
    {
        Indicator = GameMode->SafeZoneIndicator;
    }

    if (Indicator && Indicator->HasSafeZonePhases() && Indicator->SafeZonePhases.IsValid())
    {
        TightenToPopulatedArray(Indicator->SafeZonePhases.Num());
    }
    else if (VersionInfo.FortniteVersion >= 21.10f &&
        VersionInfo.FortniteVersion < 25.20f && Phases.IsValid() &&
        GManagedSafeZonePhasesWorld.Get() == UWorld::GetWorld() &&
        GManagedSafeZonePhasesMapInfo.Get() == MapInfo)
    {
        TightenToPopulatedArray(Phases.Num());
    }

    return Capacity;
}

static float GetLegacySafeZonePhaseRadius(AFortGameMode* GameMode, int PhaseIndex)
{
    constexpr static std::array<float, 13> FallbackRadii{
        150000.f, 120000.f, 95000.f, 70000.f, 55000.f, 32500.f, 20000.f, 10000.f, 5000.f, 2500.f,
        1650.f, 1090.f, 0.f,
    };

    if (PhaseIndex < 0)
        return 0.f;

    auto GameState = GameMode && GameMode->GameState ? (AFortGameStateAthena*)GameMode->GameState
            : nullptr;
    auto MapInfo = GameState && GameState->HasMapInfo() ? GameState->MapInfo : nullptr;
    if (MapInfo && MapInfo->HasSafeZoneDefinition() && FFortSafeZoneDefinition::HasRadius())
    {
        auto& RadiusDefinition = MapInfo->SafeZoneDefinition.Radius;
        const float Radius = RadiusDefinition.Evaluate((float)PhaseIndex);
        const bool bHasAuthoredRadius = RadiusDefinition.Value > 0.f ||
            (RadiusDefinition.Curve.CurveTable && RadiusDefinition.Curve.RowName.IsValid());
        const int LastPhase = GetLegacySafeZoneLocationCount(GameMode) - 1;
        if (bHasAuthoredRadius && std::isfinite(Radius) && (Radius > 0.f ||
                (Radius == 0.f && PhaseIndex >= LastPhase)))
        {
            return Radius;
        }
    }

    if (PhaseIndex < (int)FallbackRadii.size())
        return FallbackRadii[PhaseIndex];

    return 0.f;
}

static FVector GenerateContainedLegacySafeZoneCenter(AFortGameMode* GameMode,
    const FVector& PreviousCenter, int PreviousPhase, int NextPhase)
{
    const float PreviousRadius = GetLegacySafeZonePhaseRadius(GameMode, PreviousPhase);
    const float NextRadius = GetLegacySafeZonePhaseRadius(GameMode, NextPhase);
    if (!std::isfinite(PreviousRadius) || !std::isfinite(NextRadius) || PreviousRadius <= 0.f ||
        NextRadius < 0.f || NextRadius >= PreviousRadius)
    {
        return PreviousCenter;
    }

    const float MaximumOffset = (std::min)(PreviousRadius - NextRadius, PreviousRadius * 0.4f);
    if (!std::isfinite(MaximumOffset) || MaximumOffset <= KINDA_SMALL_NUMBER)
    {
        return PreviousCenter;
    }

    static std::mt19937 Generator(std::random_device{}());
    static std::uniform_real_distribution<float> Unit(0.f, 1.f);
    constexpr float TwoPi = 6.28318530717958647692f;
    const float Angle = Unit(Generator) * TwoPi;
    const float Distance = std::sqrt(Unit(Generator)) * MaximumOffset;

    FVector Center = PreviousCenter;
    Center.X += std::cos(Angle) * Distance;
    Center.Y += std::sin(Angle) * Distance;
    return std::isfinite(Center.X) && std::isfinite(Center.Y) ? Center : PreviousCenter;
}

static void ClampLegacySafeZoneCenterToContainment(const FVector& PreviousCenter,
    FVector& NextCenter, float PreviousRadius, float NextRadius)
{
    if (!std::isfinite(PreviousRadius) || !std::isfinite(NextRadius) || PreviousRadius <= 0.f ||
        NextRadius < 0.f || NextRadius > PreviousRadius)
    {
        return;
    }

    if (NextRadius == PreviousRadius)
    {
        NextCenter.X = PreviousCenter.X;
        NextCenter.Y = PreviousCenter.Y;
        NextCenter.Z = PreviousCenter.Z;
        return;
    }

    const double DeltaX = NextCenter.X - PreviousCenter.X;
    const double DeltaY = NextCenter.Y - PreviousCenter.Y;
    const double Distance = std::hypot(DeltaX, DeltaY);
    const double MaximumOffset = (double)PreviousRadius - (double)NextRadius;
    if (!std::isfinite(Distance))
    {
        NextCenter.X = PreviousCenter.X;
        NextCenter.Y = PreviousCenter.Y;
        NextCenter.Z = PreviousCenter.Z;
        return;
    }

    if (Distance <= MaximumOffset)
        return;

    if (Distance <= KINDA_SMALL_NUMBER || MaximumOffset <= KINDA_SMALL_NUMBER)
    {
        NextCenter.X = PreviousCenter.X;
        NextCenter.Y = PreviousCenter.Y;
        NextCenter.Z = PreviousCenter.Z;
        return;
    }

    const double Scale = MaximumOffset * 0.98 / Distance;
    NextCenter.X = PreviousCenter.X + DeltaX * Scale;
    NextCenter.Y = PreviousCenter.Y + DeltaY * Scale;
    NextCenter.Z = PreviousCenter.Z;
}

struct FLegacyFallbackSafeZonePlan
{
    UWorld* World = nullptr;
    AFortGameMode* GameMode = nullptr;
    int AnchorIndex = -1;
    int LastLoggedPhase = -1;
    std::vector<FVector> Centers;
};

static FLegacyFallbackSafeZonePlan
    GLegacyFallbackSafeZonePlan;

static void ResetLegacyFallbackSafeZonePlan()
{
    GLegacyFallbackSafeZonePlan = FLegacyFallbackSafeZonePlan{};
}

static void BuildLegacyFallbackSafeZonePlan(AFortGameMode* GameMode, const FVector& Anchor)
{
    ResetLegacyFallbackSafeZonePlan();
    if (!GameMode || FConfiguration::bCustomSafeZone || !std::isfinite(Anchor.X) ||
        !std::isfinite(Anchor.Y) || !std::isfinite(Anchor.Z) || Anchor.IsZero())
    {
        return;
    }

    auto World = UWorld::GetWorld();
    const int CenterCount = GetLegacySafeZoneLocationCount(GameMode);
    if (!World || CenterCount <= 0 || CenterCount > 32)
        return;

    auto& Plan = GLegacyFallbackSafeZonePlan;
    Plan.World = World;
    Plan.GameMode = GameMode;
    Plan.AnchorIndex = std::clamp(FConfiguration::LateGameZone.load() - 1, 0, CenterCount - 1);
    Plan.Centers.clear();
    Plan.Centers.reserve(CenterCount);
    for (int Index = 0; Index < CenterCount; ++Index)
        Plan.Centers.push_back(Anchor);

    for (int Index = Plan.AnchorIndex + 1;
        Index < CenterCount;
        ++Index)
    {
        Plan.Centers[Index] = GenerateContainedLegacySafeZoneCenter(
                GameMode, Plan.Centers[Index - 1], Index - 1, Index);
    }

    const int PreviewIndex = (std::min)(Plan.AnchorIndex + 1, CenterCount - 1);
    const FVector& Preview = Plan.Centers[PreviewIndex];
    SDK::DbgLog(
        "[SafeZone] built fallback center plan phase=%d anchor=(%.1f, %.1f, %.1f) preview=(%.1f, %.1f, %.1f) offset=%.1f\n",
        Plan.AnchorIndex + 1, Anchor.X, Anchor.Y, Anchor.Z, Preview.X, Preview.Y, Preview.Z,
        (float)std::hypot(Preview.X - Anchor.X, Preview.Y - Anchor.Y));
}

static bool ApplyLegacyFallbackSafeZonePlan(AFortGameMode* GameMode, int SafeZonePhase)
{
    auto& Plan = GLegacyFallbackSafeZonePlan;
    auto World = UWorld::GetWorld();
    auto Indicator = GameMode && GameMode->HasSafeZoneIndicator() ? GameMode->SafeZoneIndicator
            : nullptr;
    if (!World || !GameMode || !Indicator || FConfiguration::bCustomSafeZone ||
        Plan.World != World || Plan.GameMode != GameMode || Plan.Centers.empty())
    {
        return false;
    }

    const int LastIndex = static_cast<int>(Plan.Centers.size()) - 1;
    const int CurrentIndex = std::clamp(SafeZonePhase - 1, 0, LastIndex);
    const int NextIndex = std::clamp(SafeZonePhase, 0, LastIndex);
    const int NextNextIndex = std::clamp(SafeZonePhase + 1, 0, LastIndex);

    float CurrentRadius = GetLegacySafeZonePhaseRadius(GameMode, CurrentIndex);
    float NextRadius = GetLegacySafeZonePhaseRadius(GameMode, NextIndex);
    bool bUsedLiveRadii = false;
    float LiveCurrentRadius = -1.f;
    if (Indicator->HasRadius() && std::isfinite(Indicator->Radius) && Indicator->Radius > 0.f)
    {
        LiveCurrentRadius = Indicator->Radius;
    }
    else if (Indicator->HasLastRadius() && std::isfinite(Indicator->LastRadius) &&
        Indicator->LastRadius > 0.f)
    {
        LiveCurrentRadius = Indicator->LastRadius;
    }

    if (Indicator->HasNextRadius() && std::isfinite(Indicator->NextRadius) &&
        LiveCurrentRadius > 0.f && Indicator->NextRadius >= 0.f &&
        Indicator->NextRadius <= LiveCurrentRadius)
    {
        CurrentRadius = LiveCurrentRadius;
        NextRadius = Indicator->NextRadius;
        bUsedLiveRadii = true;
    }

    if (CurrentIndex != NextIndex)
    {
        ClampLegacySafeZoneCenterToContainment(Plan.Centers[CurrentIndex], Plan.Centers[NextIndex],
            CurrentRadius, NextRadius);
    }

    if (NextIndex != NextNextIndex)
    {
        float NextNextRadius = GetLegacySafeZonePhaseRadius(GameMode, NextNextIndex);
        if (Indicator->HasNextNextRadius() && std::isfinite(Indicator->NextNextRadius) &&
            Indicator->NextNextRadius >= 0.f && Indicator->NextNextRadius <= NextRadius)
        {
            NextNextRadius = Indicator->NextNextRadius;
        }
        else if (Indicator->HasFutureReplicator() && Indicator->FutureReplicator &&
            Indicator->FutureReplicator->HasNextNextRadius() && std::isfinite(
                Indicator->FutureReplicator->NextNextRadius) &&
            Indicator->FutureReplicator->NextNextRadius >= 0.f &&
            Indicator->FutureReplicator->NextNextRadius <= NextRadius)
        {
            NextNextRadius = Indicator->FutureReplicator->NextNextRadius;
        }

        ClampLegacySafeZoneCenterToContainment(Plan.Centers[NextIndex], Plan.Centers[NextNextIndex],
            NextRadius, NextNextRadius);
    }

    if (Indicator->HasLastCenter())
        Indicator->LastCenter = Plan.Centers[CurrentIndex];
    if (Indicator->HasNextCenter())
        Indicator->NextCenter = Plan.Centers[NextIndex];
    if (Indicator->HasNextNextCenter())
        Indicator->NextNextCenter = Plan.Centers[NextNextIndex];
    if (Indicator->HasFutureReplicator() && Indicator->FutureReplicator &&
        Indicator->FutureReplicator->HasNextNextCenter())
    {
        Indicator->FutureReplicator->NextNextCenter = Plan.Centers[NextNextIndex];
    }

    Indicator->ForceNetUpdate();

    if (Plan.LastLoggedPhase != SafeZonePhase)
    {
        Plan.LastLoggedPhase = SafeZonePhase;
        const FVector& Current = Plan.Centers[CurrentIndex];
        const FVector& Next = Plan.Centers[NextIndex];
        SDK::DbgLog(
            "[SafeZone] applied fallback centers phase=%d currentIndex=%d nextIndex=%d offset=%.1f radii=%.1f->%.1f live=%d contained=%d\n",
            SafeZonePhase, CurrentIndex, NextIndex, (float)std::hypot(Next.X - Current.X,
                Next.Y - Current.Y), CurrentRadius, NextRadius, (int)bUsedLiveRadii,
            (int)(CurrentRadius >= NextRadius + std::hypot(Next.X - Current.X,
                    Next.Y - Current.Y)));
    }

    return true;
}

static bool UsesLegacySafeZoneLocFallback()
{
    return VersionInfo.FortniteVersion == 1.10 || VersionInfo.FortniteVersion == 1.72 ||
        VersionInfo.FortniteVersion == 2.50;
}

static void EnsureLegacySafeZoneDamageEffect(AFortGameMode* GameMode)
{
    if (!GameMode || VersionInfo.FortniteVersion >= 7.00 || !FConfiguration::bLateGame)
        return;

    static UClass* OutsideSafeZoneEffect = nullptr;
    if (!OutsideSafeZoneEffect)
        OutsideSafeZoneEffect = const_cast<UClass*>(FindObject<UClass>(
            L"/Game/Athena/SafeZone/GE_OutsideSafeZoneDamage.GE_OutsideSafeZoneDamage_C"));

    if (!OutsideSafeZoneEffect)
        return;

    bool bAssigned = false;
    if (GameMode->HasGE_OutsideSafeZone() && !GameMode->GE_OutsideSafeZone)
    {
        GameMode->GE_OutsideSafeZone = OutsideSafeZoneEffect;
        bAssigned = true;
    }

    auto DefaultGameMode = GameMode->Class ? (AFortGameMode*)GameMode->Class->GetDefaultObj()
        : nullptr;
    if (DefaultGameMode && DefaultGameMode->HasGE_OutsideSafeZone() &&
        !DefaultGameMode->GE_OutsideSafeZone)
    {
        DefaultGameMode->GE_OutsideSafeZone = OutsideSafeZoneEffect;
        bAssigned = true;
    }

    if (bAssigned)
        SDK::DbgLog("[SafeZone] assigned legacy native outside effect actor=%p cdo=%p effect=%p\n",
            (void*)GameMode, (void*)DefaultGameMode, (void*)OutsideSafeZoneEffect);
}

static bool GHasNativeLateGameSafeZonePhaseHook = false;
static bool GHasManagedMovingSafeZonePhaseHooks = false;

static bool HasNativeMovingSafeZonePhasePublisher()
{
    return GHasNativeLateGameSafeZonePhaseHook || VersionInfo.FortniteVersion == 2.50 ||
        VersionInfo.FortniteVersion == 7.30;
}

bool AFortGameMode::ProbeMovingSafeZonePhasePublisher()
{
    static double CachedVersion = -1.0;
    static bool bCachedAvailable = false;
    if (CachedVersion == VersionInfo.FortniteVersion)
        return bCachedAvailable;

    CachedVersion = VersionInfo.FortniteVersion;
    if (VersionInfo.FortniteVersion >= 25.20)
    {
        bCachedAvailable = true;
    }
    else if (VersionInfo.FortniteVersion >= 21.10)
    {
        bCachedAvailable = FindSpawnInitialSafeZone() != 0 && FindUpdateSafeZonesPhase() != 0;
    }
    else
    {
        bCachedAvailable = VersionInfo.FortniteVersion == 2.50 ||
            VersionInfo.FortniteVersion == 7.30 || FindHandlePostSafeZonePhaseChanged() != 0;
    }
    return bCachedAvailable;
}

static void EnsureLegacyLateGameSafeZoneLocations(AFortGameMode* GameMode)
{
    if (!GameMode || VersionInfo.FortniteVersion >= 7.00 || !FConfiguration::bLateGame)
        return;

    EnsureLegacySafeZoneDamageEffect(GameMode);

    if (!UFortGameStateComponent_BattleRoyaleGamePhaseLogic::bEnableZones ||
        !GameMode->HasSafeZoneLocations())
        return;

    const bool bUseCustomCenter = FConfiguration::bCustomSafeZone;
    if (bUseCustomCenter)
    {
        auto GameState = GameMode->GameState ? (AFortGameStateAthena*)GameMode->GameState : nullptr;
        if (GameState && GameState->HasMapInfo() && GameState->MapInfo)
            GUI::ResolveCustomSafeZoneForMap(GameState->MapInfo);
    }
    const auto LegacyCustomZone = FConfiguration::GetLegacyCustomSafeZoneNodeSnapshot();

    if (bUseCustomCenter && CustomSafeZoneRuntime::IsMovingModeRequested())
    {
        auto GameState = GameMode->GameState ? (AFortGameStateAthena*)GameMode->GameState : nullptr;
        const int RequiredLocationCount = GetLegacySafeZoneLocationCount(GameMode);
        if (CustomSafeZoneRuntime::ApplyToLegacyLocations(GameMode,
                GameState && GameState->HasMapInfo() ? GameState->MapInfo : nullptr,
                RequiredLocationCount, HasNativeMovingSafeZonePhasePublisher()))
        {
            AFortGameMode::SafeZoneLoc = FVector{};
            return;
        }
    }

    if (VersionInfo.FortniteVersion >= 6.00 && !bUseCustomCenter)
        return;

    // 1.10, 1.7.2 and 2.50 only build their real indicator location after aircraft exit.
    if (UsesLegacySafeZoneLocFallback() && !bUseCustomCenter)
        return;

    const int RequiredLocationCount = GetLegacySafeZoneLocationCount(GameMode);
    const int ExistingLocationCount = GameMode->SafeZoneLocations.Num();
    const int AnchorIndex = std::clamp(FConfiguration::LateGameZone.load() - 1,
        0, RequiredLocationCount - 1);
    FVector Center;
    bool bHasCenter = false;

    if (bUseCustomCenter)
    {
        Center = FVector(LegacyCustomZone.Center);
        bHasCenter = std::isfinite(Center.X) && std::isfinite(Center.Y) && std::isfinite(Center.Z);
    }

    for (int Index = ExistingLocationCount - 1; !bHasCenter && Index >= 0; Index--)
    {
        auto Candidate = GameMode->SafeZoneLocations.Get(Index, FVector::Size());
        if (std::isfinite(Candidate.X) && std::isfinite(Candidate.Y) && !Candidate.IsZero())
        {
            Center = Candidate;
            bHasCenter = true;
            break;
        }
    }

    if (!bHasCenter && !FindLegacyLateGameSafeZoneCenter(Center))
    {
        SDK::DbgLog("[SafeZone] pre-S6 location setup deferred: no loaded foundation\n");
        return;
    }

    if (!std::isfinite(Center.X) || !std::isfinite(Center.Y) ||
        (!bUseCustomCenter && Center.IsZero()))
        return;

    FVector PreviousCenter = Center;
    for (int Index = 0; Index < ExistingLocationCount; Index++)
    {
        auto& ExistingCenter = GameMode->SafeZoneLocations.Get(Index, FVector::Size());
        const bool bInvalidCenter = !std::isfinite(ExistingCenter.X) ||
            !std::isfinite(ExistingCenter.Y) || ExistingCenter.IsZero();
        if (bUseCustomCenter)
        {
            ExistingCenter = Center;
        }
        else if (bInvalidCenter)
        {
            ExistingCenter = Index > AnchorIndex && Index > 0
                    ? GenerateContainedLegacySafeZoneCenter(GameMode, PreviousCenter,
                        Index - 1, Index) : PreviousCenter;
        }

        PreviousCenter = ExistingCenter;
    }

    for (int Index = ExistingLocationCount; Index < RequiredLocationCount; Index++)
    {
        FVector NextCenter = PreviousCenter;
        if (!bUseCustomCenter && Index > AnchorIndex && Index > 0)
        {
            NextCenter = GenerateContainedLegacySafeZoneCenter(GameMode, PreviousCenter,
                    Index - 1, Index);
        }

        GameMode->SafeZoneLocations.Add(NextCenter, FVector::Size());
        PreviousCenter = NextCenter;
    }

    if (GameMode->HasbSafeZoneLocationsInitialized())
        GameMode->bSafeZoneLocationsInitialized = true;

    AFortGameMode::SafeZoneLoc = FVector{};

    if (bUseCustomCenter)
        SDK::DbgLog("[SafeZoneMap] initialized lower native custom locations %d -> %d at (%.1f, %.1f, %.1f) radius=%.1f\n",
            ExistingLocationCount, GameMode->SafeZoneLocations.Num(), Center.X, Center.Y, Center.Z,
            LegacyCustomZone.RadiusCm);
    else if (ExistingLocationCount < RequiredLocationCount)
    {
        const int CurrentIndex = (std::min)(AnchorIndex, GameMode->SafeZoneLocations.Num() - 1);
        const int PreviewIndex = (std::min)(AnchorIndex + 1, GameMode->SafeZoneLocations.Num() - 1);
        const FVector& CurrentCenter = GameMode->SafeZoneLocations.Get(
                CurrentIndex, FVector::Size());
        const FVector& PreviewCenter = GameMode->SafeZoneLocations.Get(
                PreviewIndex, FVector::Size());
        SDK::DbgLog(
            "[SafeZone] initialized pre-S6 native locations %d -> %d current=(%.1f, %.1f, %.1f) preview=(%.1f, %.1f, %.1f) offset=%.1f\n",
            ExistingLocationCount, GameMode->SafeZoneLocations.Num(),
            CurrentCenter.X, CurrentCenter.Y, CurrentCenter.Z,
            PreviewCenter.X, PreviewCenter.Y, PreviewCenter.Z, (float)std::hypot(
                PreviewCenter.X - CurrentCenter.X, PreviewCenter.Y - CurrentCenter.Y));
    }
}

void (*VendWobble__FinishedFuncOG)(UObject* Context, FFrame& Stack);
void VendWobble__FinishedFunc(UObject* Context, FFrame& Stack)
{
    auto CollectorActor = (ABuildingItemCollectorActor*)Context;
    auto PlayerController = CollectorActor->ControllingPlayer;

    if (!PlayerController)
        return VendWobble__FinishedFuncOG(Context, Stack);

    auto Collection = CollectorActor->ItemCollections.Search([&](FCollectorUnitInfo& Coll)
        {
            return Coll.InputItem == CollectorActor->ClientPausedActiveInputItem;
        }, FCollectorUnitInfo::Size());

    if (!Collection)
        return VendWobble__FinishedFuncOG(Context, Stack);

    CollectorActor->ClientPausedActiveInputItem = nullptr;

    float Cost = Collection->InputCount.Evaluate();

    auto VMLoc = CollectorActor->K2_GetActorLocation();
    auto& SpawnLocation = CollectorActor->LootSpawnLocation;
    auto Loc = VMLoc + (CollectorActor->GetActorForwardVector() * SpawnLocation.X) + (CollectorActor->GetActorRightVector() * SpawnLocation.Y) + (CollectorActor->GetActorUpVector() * SpawnLocation.Z);

    for (int i = 0; i < Collection->OutputItemEntry.Num(); i++)
    {
        auto& Item = Collection->OutputItemEntry.Get(i, FFortItemEntry::Size());

        AFortInventory::SpawnPickup(Loc, Item);
        if (CollectorActor->HasPickupSpawned())
            CollectorActor->PickupSpawned.Process();
    }

    return VendWobble__FinishedFuncOG(Context, Stack);
}

std::unordered_map<int, float> WeightMap;
float Sum = 0;
float Weight;
float TotalWeight;

class AFortAthenaLivingWorldStaticPointProvider : public AActor
{
public:
    UCLASS_COMMON_MEMBERS(AFortAthenaLivingWorldStaticPointProvider);

    DEFINE_PROP(FiltersTags, FGameplayTagContainer);
    DEFINE_PROP(SpawnPoints, TArray<FTransform>);
    DEFINE_PROP(bStartEnabled, bool);
    DEFINE_PROP(bRandomizeStartPoint, bool);
    DEFINE_PROP(bRandomizePointRotation, bool);
};

class UFortVehicleItemDefinition : public UObject
{
public:
    UCLASS_COMMON_MEMBERS(UFortVehicleItemDefinition);

    DEFINE_PROP(VehicleMinSpawnPercent, FScalableFloat);
    DEFINE_PROP(VehicleMaxSpawnPercent, FScalableFloat);
};

class AFortAthenaVehicleSpawner : public AActor
{
public:
    UCLASS_COMMON_MEMBERS(AFortAthenaVehicleSpawner);

    DEFINE_PROP(CachedFortVehicleItemDef, UFortVehicleItemDefinition*);
    DEFINE_PROP(bForceSpawnAlways, bool);

    DEFINE_FUNC(GetVehicleClass, UClass*);
};

class AFortAthenaMutator_SupplyDrop : public AActor
{
public:
    UCLASS_COMMON_MEMBERS(AFortAthenaMutator_SupplyDrop);

    DEFINE_PROP(SafeZoneMutatorData, FSupplyDropSpawnDataArrayHeader);
};

namespace
{
    struct FSupplyDropSuppressionState
    {
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<UFortPlaylistAthena> Playlist;
        TWeakObjectPtr<UFortGameStateComponent_BattleRoyaleGamePhaseLogic> GamePhaseLogic;
        TWeakObjectPtr<AFortAthenaMutator_SupplyDrop> SupplyDropMutator;
        ULONGLONG NextPlaylistResolveTimeMs = 0;
        ULONGLONG NextGamePhaseLogicResolveTimeMs = 0;
        ULONGLONG NextSupplyDropMutatorResolveTimeMs = 0;
        bool bOriginalUseDefaultSupplyDrops = true;
        bool bHasPlaylistSupplyDropFlag = false;
        bool bLockedForMatch = false;
        bool bApplied = false;
        bool bLoggedEnabled = false;
        bool bLoggedNativeDeliveryPreserved = false;
    };

    FSupplyDropSuppressionState GSupplyDropSuppressionState{};

    bool IsSaneSupplyDropArrayHeader(const FSupplyDropSpawnDataArrayHeader& Header)
    {
        if (Header.NumElements < 0 || Header.MaxElements < Header.NumElements ||
            Header.MaxElements > 100000)
        {
            return false;
        }

        return Header.NumElements == 0 || (Header.Data && SDK::MemReadable(Header.Data, 1));
    }

    bool IsOffsetWithinStruct(int32 Offset, int32 ValueSize, int32 StructSize)
    {
        return Offset >= 0 && ValueSize > 0 && StructSize > 0 && Offset <= StructSize - ValueSize;
    }

    struct FSupplyDropRuntimeLayout
    {
        int32 EntrySize = 0;
        int32 ZoneDataOffset = -1;
        int32 ZoneDataSize = 0;
        int32 DropsRemainingOffset = -1;
        int32 NextWaveTimeOffset = -1;
        int32 ZoneNextSpawnTimeOffset = -1;
        int32 ItemDataOffset = -1;
        int32 ItemDataSize = 0;
        int32 ItemsToDeliverOffset = -1;
        int32 QueuedTimesOffset = -1;
        int32 ItemNextSpawnTimeOffset = -1;
        int32 InitialSpawnsOffset = -1;
        ULONGLONG NextResolveTimeMs = 0;
        bool bValid = false;
    };

    FSupplyDropRuntimeLayout GSupplyDropRuntimeLayout{};

    bool ResolveSupplyDropRuntimeLayout()
    {
        auto& Layout = GSupplyDropRuntimeLayout;
        if (Layout.bValid)
            return true;

        const ULONGLONG CurrentTimeMs = GetTickCount64();
        if (CurrentTimeMs < Layout.NextResolveTimeMs)
            return false;
        Layout.NextResolveTimeMs = CurrentTimeMs + 1000ULL;

        auto EntryStruct = FindStruct("SupplyDropSpawnData");
        auto ZoneStruct = FindStruct("SupplyDropZoneBasedSpawnData");
        auto ItemStruct = FindStruct("SupplyDropItemDeliverySpawnData");
        if (!EntryStruct || !ZoneStruct || !ItemStruct)
            return false;

        FSupplyDropRuntimeLayout Candidate{};
        Candidate.EntrySize = EntryStruct->GetPropertiesSize();
        Candidate.ZoneDataOffset = (int32)EntryStruct->GetOffset("ZoneBasedData");
        Candidate.ZoneDataSize = ZoneStruct->GetPropertiesSize();
        Candidate.DropsRemainingOffset = (int32)
            ZoneStruct->GetOffset("NumDropsRemainingInWave", 0x80);
        Candidate.NextWaveTimeOffset = (int32)
            ZoneStruct->GetOffset("NextWaveSpawnTime", 0x100);
        Candidate.ZoneNextSpawnTimeOffset = (int32)
            ZoneStruct->GetOffset("NextSpawnTime", 0x100);
        Candidate.ItemDataOffset = (int32)EntryStruct->GetOffset("ItemDeliveryData");
        Candidate.ItemDataSize = ItemStruct->GetPropertiesSize();
        Candidate.ItemsToDeliverOffset = (int32)
            ItemStruct->GetOffset("NumItemsToDeliver", 0x80);
        Candidate.QueuedTimesOffset = (int32)ItemStruct->GetOffset("QueuedSpawnTimes");
        Candidate.ItemNextSpawnTimeOffset = (int32)
            ItemStruct->GetOffset("NextSpawnTime", 0x100);
        Candidate.InitialSpawnsOffset = (int32)
            ItemStruct->GetOffset("NumInitialSpawns", 0x80);

        if (Candidate.EntrySize <= 0 || Candidate.EntrySize > 0x400 ||
            Candidate.ZoneDataSize <= 0 || Candidate.ZoneDataSize > 0x200 ||
            Candidate.ItemDataSize <= 0 || Candidate.ItemDataSize > 0x200 || !IsOffsetWithinStruct(
                Candidate.ZoneDataOffset, Candidate.ZoneDataSize, Candidate.EntrySize) ||
            !IsOffsetWithinStruct(Candidate.DropsRemainingOffset, sizeof(int32),
                Candidate.ZoneDataSize) || !IsOffsetWithinStruct(Candidate.NextWaveTimeOffset,
                sizeof(float), Candidate.ZoneDataSize) || !IsOffsetWithinStruct(
                Candidate.ZoneNextSpawnTimeOffset, sizeof(float), Candidate.ZoneDataSize) ||
            !IsOffsetWithinStruct(Candidate.ItemDataOffset, Candidate.ItemDataSize,
                Candidate.EntrySize) || !IsOffsetWithinStruct(Candidate.ItemsToDeliverOffset,
                sizeof(int32), Candidate.ItemDataSize) || !IsOffsetWithinStruct(
                Candidate.QueuedTimesOffset, sizeof(FSupplyDropSpawnDataArrayHeader),
                Candidate.ItemDataSize) || !IsOffsetWithinStruct(Candidate.ItemNextSpawnTimeOffset,
                sizeof(float), Candidate.ItemDataSize) || !IsOffsetWithinStruct(
                Candidate.InitialSpawnsOffset, sizeof(int32), Candidate.ItemDataSize))
        {
            return false;
        }

        Candidate.bValid = true;
        Layout = Candidate;
        return true;
    }

    void RestoreSupplyDropSuppressionState()
    {
        auto& State = GSupplyDropSuppressionState;

        auto Playlist = State.Playlist.Get();
        if (IsSaneObject(Playlist) && State.bHasPlaylistSupplyDropFlag &&
            Playlist->HasbUseDefaultSupplyDrops() && !Playlist->bUseDefaultSupplyDrops)
        {
            Playlist->bUseDefaultSupplyDrops = State.bOriginalUseDefaultSupplyDrops;
        }

        if (State.bApplied)
        {
            SDK::DbgLog("[SupplyDrops] suppression state released\n");
        }

        State = FSupplyDropSuppressionState{};
    }

    template <typename TOwner> bool SuppressSupplyDropRuntimeArray(
        TOwner* Owner, int32& SuppressedEntryCount)
    {
        if (!IsSaneObject(Owner) || !Owner->HasSupplyDropSpawnDataList() ||
            !ResolveSupplyDropRuntimeLayout())
        {
            return false;
        }

        auto& Header = Owner->GetSupplyDropSpawnDataList();
        if (!IsSaneSupplyDropArrayHeader(Header))
            return false;

        const auto& Layout = GSupplyDropRuntimeLayout;
        const size_t EntryBytes = (size_t)Header.NumElements * (size_t)Layout.EntrySize;
        if (Header.NumElements > 0 && (!Header.Data || !SDK::MemReadable(Header.Data, EntryBytes)))
        {
            return false;
        }

        constexpr float NeverSpawn = (std::numeric_limits<float>::max)();
        for (int32 Index = 0; Index < Header.NumElements; ++Index)
        {
            auto Entry = (uint8*)Header.Data + (size_t)Index * (size_t)Layout.EntrySize;
            auto ZoneData = Entry + Layout.ZoneDataOffset;
            GetFromOffset<int32>(ZoneData, Layout.DropsRemainingOffset) = 0;
            GetFromOffset<float>(ZoneData, Layout.NextWaveTimeOffset) = NeverSpawn;
            GetFromOffset<float>(ZoneData, Layout.ZoneNextSpawnTimeOffset) = NeverSpawn;

            auto ItemData = Entry + Layout.ItemDataOffset;
            GetFromOffset<int32>(ItemData, Layout.ItemsToDeliverOffset) = 0;
            GetFromOffset<float>(ItemData, Layout.ItemNextSpawnTimeOffset) = NeverSpawn;
            GetFromOffset<int32>(ItemData, Layout.InitialSpawnsOffset) = 0;

            auto& QueuedTimes = GetFromOffset<FSupplyDropSpawnDataArrayHeader>(ItemData,
                    Layout.QueuedTimesOffset);
            if (!IsSaneSupplyDropArrayHeader(QueuedTimes))
                continue;

            const size_t QueuedTimeBytes = (size_t)QueuedTimes.NumElements * sizeof(float);
            if (QueuedTimes.NumElements > 0 && (!QueuedTimes.Data || !SDK::MemReadable(
                        QueuedTimes.Data, QueuedTimeBytes)))
            {
                continue;
            }

            auto Times = (float*)QueuedTimes.Data;
            for (int32 TimeIndex = 0;
                TimeIndex < QueuedTimes.NumElements;
                ++TimeIndex)
            {
                Times[TimeIndex] = NeverSpawn;
            }
        }

        SuppressedEntryCount += Header.NumElements;
        return true;
    }

    UFortPlaylistAthena* ResolveSupplyDropPlaylist(UWorld* World)
    {
        if (World && IsSaneObject(World->GameState))
        {
            auto GameState = static_cast<AFortGameStateAthena*>(World->GameState);
            auto CurrentPlaylist = const_cast<UFortPlaylistAthena*>(
                    GetPublishedPlaylist(GameState));
            if (IsSaneObject(CurrentPlaylist))
                return CurrentPlaylist;
        }

        auto& State = GSupplyDropSuppressionState;
        if (auto CachedPlaylist = State.Playlist.Get())
        {
            if (IsSaneObject(CachedPlaylist))
                return CachedPlaylist;

            State.Playlist = {};
            State.bHasPlaylistSupplyDropFlag = false;
        }

        const ULONGLONG CurrentTimeMs = GetTickCount64();
        if (CurrentTimeMs < State.NextPlaylistResolveTimeMs)
            return nullptr;
        State.NextPlaylistResolveTimeMs = CurrentTimeMs + 1000ULL;

        auto Playlist = const_cast<UFortPlaylistAthena*>(FindObject<UFortPlaylistAthena>(
                FConfiguration::Playlist));
        if (!Playlist)
        {
            Playlist = const_cast<UFortPlaylistAthena*>(FindObject<UFortPlaylistAthena>(
                    L"/Game/Athena/Playlists/"
                    L"Playlist_DefaultSolo.Playlist_DefaultSolo"));
        }
        return Playlist;
    }

    bool IsNativeSupplyDeliveryPlaylist(const UFortPlaylistAthena* Playlist)
    {
        if (!FFortAthenaNativeLTMCompatibility::IsTargetPlaylist(Playlist))
        {
            return false;
        }

        const auto ObjectName = Playlist->Name.ToWString();
        return ObjectName == L"Playlist_Bling_Solo" || ObjectName == L"Playlist_Bling_Duos" ||
            ObjectName == L"Playlist_Bling_Squads" || ObjectName == L"Playlist_Barrier" ||
            ObjectName == L"Playlist_Barrier_16_B_Lava";
    }

    const UFortPlaylistAthena* ResolveNativeSupplyDeliveryPlaylist(UWorld* World,
            const UFortPlaylistAthena* ResolvedPlaylist)
    {
        if (World && IsSaneObject(World->GameState))
        {
            auto GameState = static_cast<AFortGameStateAthena*>(World->GameState);
            if (GameState->HasCurrentPlaylistInfo() && FPlaylistPropertyArray::StaticStruct())
            {
                if (FPlaylistPropertyArray::HasOverridePlaylist())
                {
                    auto OverridePlaylist = GameState->CurrentPlaylistInfo.OverridePlaylist;
                    if (IsNativeSupplyDeliveryPlaylist(OverridePlaylist))
                    {
                        return OverridePlaylist;
                    }
                }

                if (FPlaylistPropertyArray::HasBasePlaylist())
                {
                    auto BasePlaylist = GameState->CurrentPlaylistInfo.BasePlaylist;
                    if (IsNativeSupplyDeliveryPlaylist(BasePlaylist))
                        return BasePlaylist;
                }
            }

            if (GameState->HasCurrentPlaylistData())
            {
                auto CurrentPlaylist = GameState->CurrentPlaylistData;
                if (IsNativeSupplyDeliveryPlaylist(CurrentPlaylist))
                    return CurrentPlaylist;
            }
        }

        return IsNativeSupplyDeliveryPlaylist(ResolvedPlaylist) ? ResolvedPlaylist : nullptr;
    }

    bool IsOwnedByCurrentGameState(const UObject* Object, UWorld* World)
    {
        if (!Object || !World || !World->GameState)
            return false;

        auto Outer = Object->Outer;
        for (int32 Depth = 0; Outer && Depth < 16; ++Depth)
        {
            if (Outer == World->GameState)
                return true;
            Outer = Outer->Outer;
        }

        return false;
    }

    bool IsOwnedByWorld(const UObject* Object, UWorld* World)
    {
        if (!Object || !World)
            return false;

        auto Outer = Object;
        for (int32 Depth = 0; Outer && Depth < 32; ++Depth)
        {
            if (Outer == World)
                return true;
            Outer = Outer->Outer;
        }

        return false;
    }

    UFortGameStateComponent_BattleRoyaleGamePhaseLogic* ResolveCurrentGamePhaseLogic(
            UWorld* World, bool bForceDiscovery)
    {
        if (VersionInfo.FortniteVersion < 25.20)
            return nullptr;

        auto& State = GSupplyDropSuppressionState;
        auto Cached = State.GamePhaseLogic.Get();
        if (IsSaneObject(Cached) && IsOwnedByCurrentGameState(Cached, World))
            return Cached;

        State.GamePhaseLogic = {};
        const ULONGLONG CurrentTimeMs = GetTickCount64();
        if (!bForceDiscovery && CurrentTimeMs <State.NextGamePhaseLogicResolveTimeMs)
        {
            return nullptr;
        }
        State.NextGamePhaseLogicResolveTimeMs = CurrentTimeMs + 1000ULL;

        const UClass* ComponentClass = FindClass(
                "FortGameStateComponent_BattleRoyaleGamePhaseLogic");
        auto GameState = World && IsSaneObject(World->GameState)
            ? static_cast<AFortGameStateAthena*>(World->GameState) : nullptr;
        if (!ComponentClass || !GameState)
            return nullptr;

        auto Component = UFortGameStateComponent_BattleRoyaleGamePhaseLogic::Get(World);
        if ((!IsSaneObject(Component) || !IsOwnedByCurrentGameState(Component, World)) &&
            IsSaneObject(GameState))
        {
            Component = reinterpret_cast<UFortGameStateComponent_BattleRoyaleGamePhaseLogic*>(
                    GameState->GetComponentByClass(ComponentClass));
        }
        if (IsSaneObject(Component) && !Component->IsDefaultObject() &&
            IsOwnedByCurrentGameState(Component, World))
        {
            State.GamePhaseLogic = TWeakObjectPtr<
                UFortGameStateComponent_BattleRoyaleGamePhaseLogic>(Component);
            return Component;
        }

        return nullptr;
    }

    struct FSupplyDropMutatorLayout
    {
        int32 MutatorDataSize = 0;
        int32 ItemDeliveryArrayOffset = -1;
        int32 ItemDeliveryDataSize = 0;
        int32 ShouldApplyOffset = -1;
        ULONGLONG NextResolveTimeMs = 0;
        bool bValid = false;
    };

    FSupplyDropMutatorLayout GSupplyDropMutatorLayout{};

    bool ResolveSupplyDropMutatorLayout()
    {
        auto& Layout = GSupplyDropMutatorLayout;
        if (Layout.bValid)
            return true;

        const ULONGLONG CurrentTimeMs = GetTickCount64();
        if (CurrentTimeMs < Layout.NextResolveTimeMs)
            return false;
        Layout.NextResolveTimeMs = CurrentTimeMs + 1000ULL;

        auto MutatorDataStruct = FindStruct("FortSupplyDropMutatorData");
        auto ItemDeliveryDataStruct = FindStruct("FortItemDeliverySupplyDropMutatorData");
        if (!MutatorDataStruct || !ItemDeliveryDataStruct)
            return false;

        const int32 MutatorDataSize = MutatorDataStruct->GetPropertiesSize();
        const int32 ItemDeliveryDataSize = ItemDeliveryDataStruct->GetPropertiesSize();
        const int32 ItemDeliveryArrayOffset = (int32)
            MutatorDataStruct->GetOffset("ItemDeliveryMutatorPerSafeZonePhase");
        const int32 ShouldApplyOffset = (int32)
            ItemDeliveryDataStruct->GetOffset("bShouldApplyMutator", 0x20000);

        if (MutatorDataSize <= 0 || MutatorDataSize > 0x400 || ItemDeliveryDataSize <= 0 ||
            ItemDeliveryDataSize > 0x400 || !IsOffsetWithinStruct(ItemDeliveryArrayOffset,
                sizeof(FSupplyDropSpawnDataArrayHeader), MutatorDataSize) || !IsOffsetWithinStruct(
                ShouldApplyOffset, sizeof(bool), ItemDeliveryDataSize))
        {
            return false;
        }

        Layout.MutatorDataSize = MutatorDataSize;
        Layout.ItemDeliveryArrayOffset = ItemDeliveryArrayOffset;
        Layout.ItemDeliveryDataSize = ItemDeliveryDataSize;
        Layout.ShouldApplyOffset = ShouldApplyOffset;
        Layout.bValid = true;
        return true;
    }

    AFortAthenaMutator_SupplyDrop* ResolveCurrentSupplyDropMutator(
            UWorld* World, bool bForceDiscovery)
    {
        auto& State = GSupplyDropSuppressionState;
        auto Cached = State.SupplyDropMutator.Get();
        if (IsSaneObject(Cached) && IsOwnedByWorld(Cached, World))
            return Cached;

        State.SupplyDropMutator = {};
        const ULONGLONG CurrentTimeMs = GetTickCount64();
        if (!bForceDiscovery && CurrentTimeMs <State.NextSupplyDropMutatorResolveTimeMs)
        {
            return nullptr;
        }
        State.NextSupplyDropMutatorResolveTimeMs = CurrentTimeMs + 15000ULL;

        const UClass* MutatorClass = FindClass("FortAthenaMutator_SupplyDrop");
        if (!MutatorClass)
            return nullptr;

        bool bInspectedAuthoritativeMutatorList = false;
        if (World && IsSaneObject(World->GameState))
        {
            auto GameState = static_cast<AFortGameStateAthena*>(World->GameState);
            if (GameState->HasGameplayMutators())
            {
                bInspectedAuthoritativeMutatorList = true;
                auto& ActiveMutators = GameState->GetGameplayMutators();
                const auto& ActiveMutatorHeader = reinterpret_cast<
                        const FSupplyDropSpawnDataArrayHeader&>(ActiveMutators);
                const size_t ActiveMutatorBytes = (size_t)ActiveMutatorHeader.NumElements *
                    sizeof(AFortAthenaMutator*);
                if (IsSaneSupplyDropArrayHeader(ActiveMutatorHeader) &&
                    (ActiveMutatorHeader.NumElements == 0 || SDK::MemReadable(
                            ActiveMutatorHeader.Data, ActiveMutatorBytes)))
                {
                    for (int32 Index = 0;
                        Index < ActiveMutators.Num();
                        ++Index)
                    {
                        auto Mutator = ActiveMutators[Index];
                        if (!IsSaneObject(Mutator) || !Mutator->IsA(MutatorClass) ||
                            !IsOwnedByWorld(Mutator, World))
                        {
                            continue;
                        }

                        auto SupplyDropMutator = reinterpret_cast<
                            AFortAthenaMutator_SupplyDrop*>(Mutator);
                        State.SupplyDropMutator = TWeakObjectPtr<AFortAthenaMutator_SupplyDrop>(
                                SupplyDropMutator);
                        return SupplyDropMutator;
                    }
                }
            }
        }

        if (bInspectedAuthoritativeMutatorList && !bForceDiscovery)
            return nullptr;

        for (int32 Index = 0; Index < TUObjectArray::Num(); ++Index)
        {
            auto Object = GetLiveObjectByIndex(Index);
            if (!Object || Object->IsDefaultObject() || !Object->IsA(MutatorClass) ||
                !IsSaneObject(Object) || !IsOwnedByWorld(Object, World))
            {
                continue;
            }

            auto Mutator = reinterpret_cast<AFortAthenaMutator_SupplyDrop*>(Object);
            State.SupplyDropMutator = TWeakObjectPtr<AFortAthenaMutator_SupplyDrop>(Mutator);
            return Mutator;
        }

        return nullptr;
    }

    bool SuppressSupplyDropMutator(AFortAthenaMutator_SupplyDrop* Mutator,
        int32& SuppressedPhaseCount)
    {
        if (!IsSaneObject(Mutator) || !Mutator->HasSafeZoneMutatorData() ||
            !ResolveSupplyDropMutatorLayout())
        {
            return false;
        }

        auto& Layout = GSupplyDropMutatorLayout;
        auto& MutatorData = Mutator->GetSafeZoneMutatorData();
        if (!IsSaneSupplyDropArrayHeader(MutatorData))
            return false;

        const size_t MutatorDataBytes = (size_t)MutatorData.NumElements *
            (size_t)Layout.MutatorDataSize;
        if (MutatorData.NumElements > 0 && (!MutatorData.Data || !SDK::MemReadable(MutatorData.Data,
                    MutatorDataBytes)))
        {
            return false;
        }

        for (int32 MutatorIndex = 0;
            MutatorIndex < MutatorData.NumElements;
            ++MutatorIndex)
        {
            auto MutatorEntry = (uint8*)MutatorData.Data + (size_t)MutatorIndex *
                    (size_t)Layout.MutatorDataSize;
            auto& DeliveryPhases = GetFromOffset<FSupplyDropSpawnDataArrayHeader>(MutatorEntry,
                    Layout.ItemDeliveryArrayOffset);
            if (!IsSaneSupplyDropArrayHeader(DeliveryPhases))
                continue;

            const size_t DeliveryPhaseBytes = (size_t)DeliveryPhases.NumElements *
                (size_t)Layout.ItemDeliveryDataSize;
            if (DeliveryPhases.NumElements > 0 && (!DeliveryPhases.Data || !SDK::MemReadable(
                        DeliveryPhases.Data, DeliveryPhaseBytes)))
            {
                continue;
            }

            for (int32 PhaseIndex = 0;
                PhaseIndex < DeliveryPhases.NumElements;
                ++PhaseIndex)
            {
                auto PhaseEntry = (uint8*)DeliveryPhases.Data + (size_t)PhaseIndex *
                        (size_t)Layout.ItemDeliveryDataSize;
                auto& bShouldApply = GetFromOffset<bool>(PhaseEntry, Layout.ShouldApplyOffset);
                if (bShouldApply)
                {
                    bShouldApply = false;
                    SuppressedPhaseCount++;
                }
            }
        }

        return true;
    }

    void ApplySupplyDropSuppression(UWorld* World, bool bForceDiscovery)
    {
        if (!World)
        {
            if (!GSupplyDropSuppressionState.bLockedForMatch)
                RestoreSupplyDropSuppressionState();
            return;
        }

        auto& State = GSupplyDropSuppressionState;
        if (State.World.Get() != World)
        {
            RestoreSupplyDropSuppressionState();
            State.World = TWeakObjectPtr<UWorld>(World);
        }

        auto Playlist = ResolveSupplyDropPlaylist(World);
        auto NativeDeliveryPlaylist = ResolveNativeSupplyDeliveryPlaylist(World, Playlist);
        if (NativeDeliveryPlaylist)
        {
            if (FConfiguration::bDisableSupplyDrops && FConfiguration::bReadyToStart)
            {
                State.bLockedForMatch = true;
            }

            const bool bShouldSuppress = FConfiguration::bDisableSupplyDrops ||
                State.bLockedForMatch;
            if (!bShouldSuppress)
            {
                if (State.bApplied)
                {
                    RestoreSupplyDropSuppressionState();
                    State.World = TWeakObjectPtr<UWorld>(World);
                }
                return;
            }

            const bool bHasStaleRuntimeSuppression = State.GamePhaseLogic.Get() ||
                State.SupplyDropMutator.Get();
            const bool bTracksDifferentPlaylist = State.Playlist.Get() &&
                State.Playlist.Get() != NativeDeliveryPlaylist;
            if (bHasStaleRuntimeSuppression || bTracksDifferentPlaylist)
            {
                const bool bLockedForMatch = State.bLockedForMatch;
                RestoreSupplyDropSuppressionState();
                State.World = TWeakObjectPtr<UWorld>(World);
                State.bLockedForMatch = bLockedForMatch;
            }

            if (State.Playlist.Get() != NativeDeliveryPlaylist)
            {
                State.Playlist = TWeakObjectPtr<UFortPlaylistAthena>(
                        const_cast<UFortPlaylistAthena*>(NativeDeliveryPlaylist));
                State.bHasPlaylistSupplyDropFlag = NativeDeliveryPlaylist
                        ->HasbUseDefaultSupplyDrops();
                if (State.bHasPlaylistSupplyDropFlag)
                {
                    State.bOriginalUseDefaultSupplyDrops = NativeDeliveryPlaylist
                            ->bUseDefaultSupplyDrops;
                }
            }

            if (State.bHasPlaylistSupplyDropFlag)
            {
                const_cast<UFortPlaylistAthena*>(NativeDeliveryPlaylist)
                    ->bUseDefaultSupplyDrops = false;
            }

            State.bApplied = State.bHasPlaylistSupplyDropFlag;
            if (!State.bLoggedNativeDeliveryPreserved)
            {
                SDK::DbgLog("[SupplyDrops] default drops suppressed; "
                    "native item delivery preserved playlist=%s "
                    "playlistFlag=%d\n", NativeDeliveryPlaylist->Name.ToString().c_str(),
                    (int)State.bApplied);
                State.bLoggedNativeDeliveryPreserved = true;
            }
            return;
        }

        if (FConfiguration::bDisableSupplyDrops && FConfiguration::bReadyToStart)
        {
            State.bLockedForMatch = true;
        }

        const bool bShouldSuppress = FConfiguration::bDisableSupplyDrops || State.bLockedForMatch;
        if (!bShouldSuppress)
        {
            if (State.bApplied)
            {
                RestoreSupplyDropSuppressionState();
                State.World = TWeakObjectPtr<UWorld>(World);
            }
            return;
        }

        int32 SuppressedEntryCount = 0;
        bool bSuppressedPlaylist = false;
        if (Playlist)
        {
            if (State.Playlist.Get() != Playlist)
            {
                auto PreviousPlaylist = State.Playlist.Get();
                if (IsSaneObject(PreviousPlaylist) && State.bHasPlaylistSupplyDropFlag &&
                    PreviousPlaylist->HasbUseDefaultSupplyDrops() &&
                    !PreviousPlaylist->bUseDefaultSupplyDrops)
                {
                    PreviousPlaylist->bUseDefaultSupplyDrops = State.bOriginalUseDefaultSupplyDrops;
                }

                State.Playlist = TWeakObjectPtr<UFortPlaylistAthena>(Playlist);
                State.bHasPlaylistSupplyDropFlag = Playlist->HasbUseDefaultSupplyDrops();
                if (State.bHasPlaylistSupplyDropFlag)
                {
                    State.bOriginalUseDefaultSupplyDrops = Playlist->bUseDefaultSupplyDrops;
                }
            }

            if (State.bHasPlaylistSupplyDropFlag)
            {
                Playlist->bUseDefaultSupplyDrops = false;
                bSuppressedPlaylist = true;
            }
        }

        int32 SuppressedMutatorPhaseCount = 0;
        bool bSuppressedGameModeCache = false;
        bool bSuppressedComponentCache = false;
        bool bSuppressedMutator = false;
        if (State.bLockedForMatch)
        {
            auto GameMode = World->AuthorityGameMode ? (AFortGameMode*)World->AuthorityGameMode
                : nullptr;
            bSuppressedGameModeCache = SuppressSupplyDropRuntimeArray(
                    GameMode, SuppressedEntryCount);

            auto GamePhaseLogic = ResolveCurrentGamePhaseLogic(World, bForceDiscovery);
            bSuppressedComponentCache = SuppressSupplyDropRuntimeArray(
                    GamePhaseLogic, SuppressedEntryCount);

            bSuppressedMutator = SuppressSupplyDropMutator(ResolveCurrentSupplyDropMutator(
                        World, bForceDiscovery), SuppressedMutatorPhaseCount);
        }

        State.bApplied = bSuppressedPlaylist || bSuppressedGameModeCache ||
            bSuppressedComponentCache || bSuppressedMutator;
        if (!State.bLoggedEnabled && State.bApplied)
        {
            SDK::DbgLog("[SupplyDrops] suppression enabled playlist=%d "
                "gameModeCache=%d componentCache=%d mutator=%d "
                "entries=%d phases=%d\n", (int)bSuppressedPlaylist, (int)bSuppressedGameModeCache,
                (int)bSuppressedComponentCache, (int)bSuppressedMutator, SuppressedEntryCount,
                SuppressedMutatorPhaseCount);
            State.bLoggedEnabled = true;
        }
    }

    struct FDeferredVehicleSpawnState
    {
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<UClass> ProviderClass;
        TWeakObjectPtr<UClass> VehicleSpawnerClass;
        std::vector<TWeakObjectPtr<UObject>> ProcessedSources;
        std::vector<TWeakObjectPtr<AFortAthenaLivingWorldStaticPointProvider>> CachedProviders;
        std::vector<TWeakObjectPtr<AFortAthenaVehicleSpawner>> CachedVehicleSpawners;
        ULONGLONG NextAttemptTimeMs = 0;
        ULONGLONG DeadlineTimeMs = 0;
        ULONGLONG NextProviderRefreshTimeMs = 0;
        ULONGLONG NextSpawnerRefreshTimeMs = 0;
        uint32 PassCount = 0;
        int32 TotalSpawned = 0;
        int32 ProviderCursor = 0;
        int32 VehicleSpawnerCursor = 0;
        bool Started = false;
        bool Active = false;
    };

    FDeferredVehicleSpawnState GDeferredVehicleSpawnState{};

    constexpr ULONGLONG VehicleSpawnRetryIntervalMs = 2000ULL;
    constexpr ULONGLONG VehicleSpawnRetryWindowMs = 45000ULL;
    constexpr ULONGLONG VehicleInitialDiscoveryDelayMs = 12000ULL;
    constexpr ULONGLONG VehicleSourceRefreshIntervalMs = 15000ULL;
    constexpr int32 VehicleSpawnBudgetPerPass = 8;
    constexpr ULONGLONG VehicleClassLoadRetryIntervalMs = 15000ULL;
    constexpr float LivingWorldVehicleSpawnProbability = 0.35f;

    struct FVehicleProviderClassCacheEntry
    {
        const wchar_t* GameplayTagName;
        const wchar_t* ObjectPath;
        int32 SelectionPriority = 10;
        FName GameplayTag{};
        TWeakObjectPtr<UClass> VehicleClass;
        ULONGLONG NextLoadAttemptTimeMs = 0;
        uint32 LastResolveEpoch = 0;
        bool TagInitialized = false;
    };

    FVehicleProviderClassCacheEntry GVehicleProviderClassCache[] =
    {
        {
            L"Athena.Vehicle.SpawnLocation.Motorcycle.Dirtbike",
            L"/Dirtbike/Vehicle/Motorcycle_DirtBike_Vehicle."
                L"Motorcycle_DirtBike_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Motorcycle.Sportbike",
            L"/Sportbike/Vehicle/Motorcycle_Sport_Vehicle."
                L"Motorcycle_Sport_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BasicCar.Base",
            L"/Valet/BasicCar/Valet_BasicCar_Vehicle."
                L"Valet_BasicCar_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BasicCar",
            L"/Valet/BasicCar/Valet_BasicCar_Vehicle."
                L"Valet_BasicCar_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BasicCar.Taxi",
            L"/Valet/TaxiCab/Valet_TaxiCab_Vehicle."
                L"Valet_TaxiCab_Vehicle_C", 50
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BasicCar.Modded", L"/ModdedBasicCar/Vehicle/"
                L"Valet_BasicCar_Vehicle_SuperSedan."
                L"Valet_BasicCar_Vehicle_SuperSedan_C", 50
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BasicSUV",
            L"/BasicSUV/Vehicle/Valet_BasicSUV_Vehicle."
                L"Valet_BasicSUV_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BasicTruck.Base",
            L"/Valet/BasicTruck/Valet_BasicTruck_Vehicle."
                L"Valet_BasicTruck_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BasicTruck",
            L"/Valet/BasicTruck/Valet_BasicTruck_Vehicle."
                L"Valet_BasicTruck_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet."
                L"BasicTruck.Upgraded", L"/Valet/BasicTruck/"
                L"Valet_BasicTruck_Vehicle_Upgrade."
                L"Valet_BasicTruck_Vehicle_Upgrade_C", 10
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BigRig.Base",
            L"/Valet/BigRig/Valet_BigRig_Vehicle."
                L"Valet_BigRig_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BigRig", L"/Valet/BigRig/Valet_BigRig_Vehicle."
                L"Valet_BigRig_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BigRig.Upgraded",
            L"/Valet/BigRig/Valet_BigRig_Vehicle_Upgrade."
                L"Valet_BigRig_Vehicle_Upgrade_C", 10
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.SportsCar.Base",
            L"/Valet/SportsCar/Valet_SportsCar_Vehicle."
                L"Valet_SportsCar_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.SportsCar",
            L"/Valet/SportsCar/Valet_SportsCar_Vehicle."
                L"Valet_SportsCar_Vehicle_C", 100
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet."
                L"SportsCar.Upgraded", L"/Valet/SportsCar/"
                L"Valet_SportsCar_Vehicle_Upgrade."
                L"Valet_SportsCar_Vehicle_Upgrade_C", 10
        },
        {
            L"Athena.Vehicle.SpawnLocation.Valet.BasicCar.Upgraded", L"/Valet/BasicCar/"
                L"Valet_BasicCar_Vehicle_Upgrade."
                L"Valet_BasicCar_Vehicle_Upgrade_C", 10
        }
    };
    uint32 GVehicleProviderResolveEpoch = 0;

    bool UsesDeferredVehicleSpawnDiscovery()
    {
        return VersionInfo.FortniteVersion >= 30.00 && VersionInfo.FortniteVersion < 31.00;
    }

    bool IsVehicleSpawnSourceProcessed(const UObject* Source)
    {
        if (!Source)
            return true;

        for (const auto& Processed : GDeferredVehicleSpawnState.ProcessedSources)
        {
            if (Processed.Get() == Source)
                return true;
        }
        return false;
    }

    void MarkVehicleSpawnSourceProcessed(UObject* Source)
    {
        if (!Source || IsVehicleSpawnSourceProcessed(Source))
            return;

        GDeferredVehicleSpawnState.ProcessedSources.emplace_back(TWeakObjectPtr<UObject>(Source));
    }

    bool ResolveVehicleProviderClass(const FName& GameplayTag, uint32 ResolveEpoch,
        const UClass*& OutVehicleClass, int32& OutSelectionPriority)
    {
        OutVehicleClass = nullptr;
        OutSelectionPriority = 0;
        for (auto& Entry : GVehicleProviderClassCache)
        {
            if (!Entry.TagInitialized)
            {
                Entry.GameplayTag = FName(Entry.GameplayTagName);
                Entry.TagInitialized = true;
            }
            if (Entry.GameplayTag != GameplayTag)
                continue;

            OutSelectionPriority = Entry.SelectionPriority;
            if (auto* CachedClass = Entry.VehicleClass.Get())
            {
                OutVehicleClass = CachedClass;
                return true;
            }
            if (Entry.LastResolveEpoch == ResolveEpoch)
                return true;

            Entry.LastResolveEpoch = ResolveEpoch;
            const ULONGLONG CurrentTimeMs = GetTickCount64();
            auto* FoundClass = static_cast<const UClass*>(SDK::StaticFindObject(Entry.ObjectPath,
                    UClass::StaticClass()));
            if (!FoundClass && CurrentTimeMs >= Entry.NextLoadAttemptTimeMs)
            {
                FoundClass = FindObject<UClass>(Entry.ObjectPath);
                Entry.NextLoadAttemptTimeMs = CurrentTimeMs + VehicleClassLoadRetryIntervalMs;
            }
            if (FoundClass)
            {
                Entry.VehicleClass = TWeakObjectPtr<UClass>(const_cast<UClass*>(FoundClass));
                OutVehicleClass = FoundClass;
            }
            return true;
        }
        return false;
    }

    int32 RunVehicleSpawnDiscoveryPass()
    {
        auto* World = UWorld::GetWorld();
        if (!World || GDeferredVehicleSpawnState.World.Get() != World)
        {
            return 0;
        }

        int32 SpawnedThisPass = 0;
        int32 ProviderCount = 0;
        int32 MappedProviderCount = 0;
        int32 ProviderSpawnFailureCount = 0;
        int32 UnresolvedProviderCount = 0;
        int32 ProviderDensitySkippedCount = 0;
        int32 SpawnAttemptsThisPass = 0;
        const uint32 ResolveEpoch = ++GVehicleProviderResolveEpoch;
        const bool LimitSpawnWork = UsesDeferredVehicleSpawnDiscovery();
        const ULONGLONG CurrentTimeMs = GetTickCount64();

        const UClass* ProviderClass = GDeferredVehicleSpawnState.ProviderClass.Get();
        if (!ProviderClass)
        {
            ProviderClass = SDK::FindClass(LimitSpawnWork
                        ? "FortAthenaLivingWorldVehiclePointProvider"
                        : "FortAthenaLivingWorldStaticPointProvider");
            if (ProviderClass)
            {
                GDeferredVehicleSpawnState.ProviderClass = TWeakObjectPtr<UClass>(
                        const_cast<UClass*>(ProviderClass));
            }
        }
        if (ProviderClass)
        {
            if (CurrentTimeMs >= GDeferredVehicleSpawnState.NextProviderRefreshTimeMs)
            {
                TArray<AFortAthenaLivingWorldStaticPointProvider*> Providers{};
                Utils::GetAll(ProviderClass, Providers);
                GDeferredVehicleSpawnState.CachedProviders.clear();
                GDeferredVehicleSpawnState.CachedProviders.reserve(Providers.Num());
                for (auto Provider : Providers)
                {
                    if (Provider)
                    {
                        GDeferredVehicleSpawnState.CachedProviders.emplace_back(Provider);
                    }
                }
                Providers.Free();
                GDeferredVehicleSpawnState.NextProviderRefreshTimeMs = CurrentTimeMs +
                        VehicleSourceRefreshIntervalMs;
            }
            ProviderCount = static_cast<int32>(GDeferredVehicleSpawnState.CachedProviders.size());

            const int32 ProviderStartIndex = ProviderCount > 0
                    ? GDeferredVehicleSpawnState.ProviderCursor % ProviderCount : 0;
            constexpr int32 ReservedClassicSpawnAttempts = 4;
            const int32 ProviderAttemptLimit = VehicleSpawnBudgetPerPass -
                    ReservedClassicSpawnAttempts;
            for (int32 Visited = 0;
                Visited < ProviderCount;
                ++Visited)
            {
                if (LimitSpawnWork && SpawnAttemptsThisPass >= ProviderAttemptLimit)
                {
                    break;
                }
                const int32 ProviderIndex = (ProviderStartIndex + Visited) % ProviderCount;
                auto* Provider = GDeferredVehicleSpawnState.CachedProviders[ProviderIndex].Get();
                if (!Provider || IsVehicleSpawnSourceProcessed(Provider))
                {
                    continue;
                }

                const UClass* VehicleClass = nullptr;
                int32 VehicleClassPriority = 0;
                int32 HighestRecognizedPriority = 0;
                bool ForceSpawn = false;
                bool RecognizedTag = false;
                static const FName AlwaysSpawnTag(L"Athena.Vehicle.SpawnLocation.AlwaysSpawn");
                for (int32 TagIndex = 0;
                    TagIndex <Provider->FiltersTags.GameplayTags.Num();
                    ++TagIndex)
                {
                    auto& Tag = Provider->FiltersTags.GameplayTags.Get(TagIndex,
                            FGameplayTag::Size());
                    if (Tag.TagName == AlwaysSpawnTag)
                        ForceSpawn = true;

                    const UClass* CandidateClass = nullptr;
                    int32 CandidatePriority = 0;
                    if (!ResolveVehicleProviderClass(Tag.TagName, ResolveEpoch, CandidateClass,
                            CandidatePriority))
                    {
                        continue;
                    }

                    RecognizedTag = true;
                    if (CandidatePriority > HighestRecognizedPriority)
                    {
                        HighestRecognizedPriority = CandidatePriority;
                    }
                    if (CandidateClass && CandidatePriority > VehicleClassPriority)
                    {
                        VehicleClass = CandidateClass;
                        VehicleClassPriority = CandidatePriority;
                    }
                }

                if (VehicleClassPriority <HighestRecognizedPriority)
                {
                    VehicleClass = nullptr;
                }
                if (!RecognizedTag || !VehicleClass)
                {
                    ++UnresolvedProviderCount;
                    continue;
                }

                if (!ForceSpawn && (rand() / static_cast<float>(RAND_MAX)) >
                        LivingWorldVehicleSpawnProbability)
                {
                    MarkVehicleSpawnSourceProcessed(Provider);
                    ++ProviderDensitySkippedCount;
                    continue;
                }

                ++MappedProviderCount;
                ++SpawnAttemptsThisPass;
                GDeferredVehicleSpawnState.ProviderCursor = (ProviderIndex + 1) % ProviderCount;
                auto* Vehicle = UWorld::SpawnActor<AFortAthenaVehicle>(VehicleClass,
                        Provider->K2_GetActorLocation(), Provider->K2_GetActorRotation());
                if (!Vehicle)
                {
                    ++ProviderSpawnFailureCount;
                    continue;
                }

                MarkVehicleSpawnSourceProcessed(Provider);
                FortVehicleMods::RegisterSpawnedVehicle(Vehicle, Provider);
                ++SpawnedThisPass;
            }
        }

        int32 SpawnerCount = 0;
        int32 MissingClassCount = 0;
        int32 ChanceSkippedCount = 0;
        int32 SpawnFailureCount = 0;
        const bool UsesClassicVehicleSpawners = VersionInfo.EngineVersion >= 4.23 &&
            std::floor(VersionInfo.FortniteVersion) != 20 &&
            std::floor(VersionInfo.FortniteVersion) != 21 &&
            std::floor(VersionInfo.FortniteVersion) != 22;
        const UClass* VehicleSpawnerClass = UsesClassicVehicleSpawners ? GDeferredVehicleSpawnState
                    .VehicleSpawnerClass.Get() : nullptr;
        if (UsesClassicVehicleSpawners && !VehicleSpawnerClass)
        {
            VehicleSpawnerClass = SDK::FindClass("FortAthenaVehicleSpawner");
            if (VehicleSpawnerClass)
            {
                GDeferredVehicleSpawnState.VehicleSpawnerClass = TWeakObjectPtr<UClass>(
                        const_cast<UClass*>(VehicleSpawnerClass));
            }
        }
        if (VehicleSpawnerClass)
        {
            if (CurrentTimeMs >= GDeferredVehicleSpawnState.NextSpawnerRefreshTimeMs)
            {
                TArray<AFortAthenaVehicleSpawner*> Spawners{};
                Utils::GetAll(VehicleSpawnerClass, Spawners);
                GDeferredVehicleSpawnState.CachedVehicleSpawners.clear();
                GDeferredVehicleSpawnState.CachedVehicleSpawners.reserve(Spawners.Num());
                for (auto Spawner : Spawners)
                {
                    if (Spawner)
                    {
                        GDeferredVehicleSpawnState.CachedVehicleSpawners.emplace_back(Spawner);
                    }
                }
                Spawners.Free();
                GDeferredVehicleSpawnState.NextSpawnerRefreshTimeMs = CurrentTimeMs +
                        VehicleSourceRefreshIntervalMs;
            }
            SpawnerCount = static_cast<int32>(GDeferredVehicleSpawnState
                    .CachedVehicleSpawners.size());

            const int32 SpawnerStartIndex = SpawnerCount > 0 ? GDeferredVehicleSpawnState
                        .VehicleSpawnerCursor % SpawnerCount : 0;
            for (int32 Visited = 0;
                Visited < SpawnerCount;
                ++Visited)
            {
                if (LimitSpawnWork && SpawnAttemptsThisPass >= VehicleSpawnBudgetPerPass)
                {
                    break;
                }
                const int32 SpawnerIndex = (SpawnerStartIndex + Visited) % SpawnerCount;
                auto* Spawner = GDeferredVehicleSpawnState
                        .CachedVehicleSpawners[SpawnerIndex].Get();
                if (!Spawner || IsVehicleSpawnSourceProcessed(Spawner))
                {
                    continue;
                }

                auto* VehicleClass = Spawner->GetVehicleClass();
                if (!VehicleClass)
                {
                    ++MissingClassCount;
                    continue;
                }

                if (Spawner->HasCachedFortVehicleItemDef() && (!Spawner->HasbForceSpawnAlways() ||
                        !Spawner->bForceSpawnAlways))
                {
                    auto* VehicleDef = Spawner->CachedFortVehicleItemDef;
                    if (!VehicleDef)
                    {
                        ++MissingClassCount;
                        continue;
                    }

                    const double Min = std::clamp(VehicleDef->VehicleMinSpawnPercent
                            .Evaluate() * 0.01f, 0.0f, 1.0f);
                    const double Max = std::clamp(VehicleDef->VehicleMaxSpawnPercent
                            .Evaluate() * 0.01f, 0.0f, 1.0f);
                    const auto SpawnPercent = Min + (Max - Min) * (rand() / (float)RAND_MAX);
                    const bool ShouldSpawn = (rand() / (float)RAND_MAX) <= SpawnPercent;
                    if (!ShouldSpawn)
                    {
                        MarkVehicleSpawnSourceProcessed(Spawner);
                        ++ChanceSkippedCount;
                        continue;
                    }
                }

                ++SpawnAttemptsThisPass;
                GDeferredVehicleSpawnState.VehicleSpawnerCursor = (SpawnerIndex + 1) % SpawnerCount;
                auto* Vehicle = UWorld::SpawnActor<AFortAthenaVehicle>(VehicleClass,
                        Spawner->K2_GetActorLocation(), Spawner->K2_GetActorRotation());
                if (!Vehicle)
                {
                    ++SpawnFailureCount;
                    continue;
                }

                MarkVehicleSpawnSourceProcessed(Spawner);
                FortVehicleMods::RegisterSpawnedVehicle(Vehicle, Spawner);
                ++SpawnedThisPass;

                if (auto* Car = Vehicle->Cast<AFortDagwoodVehicle>())
                {
                    Car->SetFuel(100.f);
                }
            }
        }

        ++GDeferredVehicleSpawnState.PassCount;
        GDeferredVehicleSpawnState.TotalSpawned += SpawnedThisPass;
        const uint32 Pass = GDeferredVehicleSpawnState.PassCount;
        if (Pass <= 2 || SpawnedThisPass > 0 || Pass % 5 == 0)
        {
            SDK::DbgLog("[VehicleSpawn] pass=%u providers=%d mapped=%d "
                "provider-unresolved=%d density-skipped=%d "
                "provider-failed=%d "
                "spawners=%d missing-class=%d chance-skipped=%d "
                "spawner-failed=%d attempts=%d new=%d total=%d "
                "processed=%d\n", Pass, ProviderCount, MappedProviderCount, UnresolvedProviderCount,
                ProviderDensitySkippedCount, ProviderSpawnFailureCount, SpawnerCount,
                MissingClassCount, ChanceSkippedCount, SpawnFailureCount, SpawnAttemptsThisPass,
                SpawnedThisPass, GDeferredVehicleSpawnState.TotalSpawned, static_cast<int32>(
                    GDeferredVehicleSpawnState.ProcessedSources.size()));
        }
        return SpawnedThisPass;
    }

    void BeginDeferredVehicleSpawnDiscovery()
    {
        auto* World = UWorld::GetWorld();
        if (!World)
            return;

        if (GDeferredVehicleSpawnState.World.Get() != World)
        {
            GDeferredVehicleSpawnState.ProcessedSources.clear();
            GDeferredVehicleSpawnState.CachedProviders.clear();
            GDeferredVehicleSpawnState.CachedVehicleSpawners.clear();
            GDeferredVehicleSpawnState.World = TWeakObjectPtr<UWorld>(World);
            GDeferredVehicleSpawnState.NextAttemptTimeMs = 0;
            GDeferredVehicleSpawnState.DeadlineTimeMs = 0;
            GDeferredVehicleSpawnState.NextProviderRefreshTimeMs = 0;
            GDeferredVehicleSpawnState.NextSpawnerRefreshTimeMs = 0;
            GDeferredVehicleSpawnState.PassCount = 0;
            GDeferredVehicleSpawnState.TotalSpawned = 0;
            GDeferredVehicleSpawnState.ProviderCursor = 0;
            GDeferredVehicleSpawnState.VehicleSpawnerCursor = 0;
            GDeferredVehicleSpawnState.Started = false;
            GDeferredVehicleSpawnState.Active = false;
        }

        if (GDeferredVehicleSpawnState.Started)
            return;

        const ULONGLONG CurrentTimeMs = GetTickCount64();
        GDeferredVehicleSpawnState.Started = true;
        GDeferredVehicleSpawnState.Active = UsesDeferredVehicleSpawnDiscovery();
        GDeferredVehicleSpawnState.NextAttemptTimeMs =
            CurrentTimeMs + VehicleInitialDiscoveryDelayMs;
        GDeferredVehicleSpawnState.DeadlineTimeMs = CurrentTimeMs + VehicleSpawnRetryWindowMs;
    }

    struct FJumpFatiguePolicySnapshot
    {
        TWeakObjectPtr<UFortMovementComp_CharacterAthena> MovementComponent;
        float OriginalResetTime = 0.f;
    };

    struct FPlayerResourcePolicySnapshot
    {
        TWeakObjectPtr<AFortPlayerControllerAthena> PlayerController;
        bool bHasBuildFree = false;
        bool bOriginalBuildFree = false;
        bool bHasInfiniteAmmo = false;
        bool bOriginalInfiniteAmmo = false;
    };

    struct FGliderRedeployPawnSnapshot
    {
        TWeakObjectPtr<AFortPlayerPawnAthena> Pawn;
        bool bHasAllowedRow = false;
        FScalableFloat OriginalAllowedRow{};
        bool bHasHeightLimitRow = false;
        FScalableFloat OriginalHeightLimitRow{};
        bool bHasLateralVelocityMultRow = false;
        FScalableFloat OriginalLateralVelocityMultRow{};
    };

    struct FGameplayConfigurationPolicyState
    {
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<AFortGameStateAthena> GameState;
        std::vector<FJumpFatiguePolicySnapshot> JumpFatigueSnapshots;
        std::vector<FPlayerResourcePolicySnapshot> PlayerResourceSnapshots;
        bool bGliderRedeployCaptured = false;
        float OriginalGliderRedeploy = 0.f;
        bool bGliderHeightLimitCaptured = false;
        float OriginalGliderHeightLimit = 0.f;
        bool bGliderLateralVelocityMultCaptured = false;
        float OriginalGliderLateralVelocityMult = 0.f;
        bool bGliderRowValuesResolved = false;
        float DesiredGliderHeightLimit = 0.f;
        float DesiredGliderLateralVelocityMult = 0.f;
        std::vector<FGliderRedeployPawnSnapshot> GliderRedeployPawnSnapshots;
        bool bTODMApplied = false;
        bool bOriginalTODMSpeedCaptured = false;
        float OriginalTODMSpeed = 0.f;
        TWeakObjectPtr<UObject> TODMController;
        float LastTODMTime = -1.f;
        float TODMReapplySeconds = 0.f;
        bool bLoggedTODMSuccess = false;
        bool bLoggedTODMFailure = false;
        bool bManualBusRelease = false;
        bool bAircraftStartRequested = false;
        bool bBusCountdownArmed = false;
        bool bLoggedBlockedAircraftStart = false;
        int32 BusPolicyMode = -1;
        float BusPolicyDelay = -1.f;
        float BusScheduleStartTime = 0.f;
        float BusScheduleEndTime = 0.f;
        float BusNextStartAttemptTime = 0.f;
    };

    FGameplayConfigurationPolicyState
        GGameplayConfigurationPolicyState{};

    bool IsAuthoritativeBusPolicySelection()
    {
        switch (static_cast<Playlist>(GUI::GetSelectedPlaylist()))
        {
        case Playlist::Gav:
        case Playlist::Retrac1v1:
        case Playlist::RetracTurtle:
        case Playlist::RetracWater:
        case Playlist::Creative:
        case Playlist::OnlyUp:
        case Playlist::TiltedZW:
        case Playlist::Twine1v1:
        case Playlist::Boxfight:
        case Playlist::Backrooms:
        case Playlist::Event:
            return FConfiguration::bBusSettingsUserOverride.load(std::memory_order_acquire);
        default:
            return true;
        }
    }

    void RestoreJumpFatiguePolicy()
    {
        for (const auto& Snapshot : GGameplayConfigurationPolicyState.JumpFatigueSnapshots)
        {
            auto Movement = Snapshot.MovementComponent.Get();
            if (IsSaneObject(Movement) && Movement->HasJumpPenaltyResetTime())
            {
                float OriginalResetTime = Snapshot.OriginalResetTime;
                Movement->JumpPenaltyResetTime = OriginalResetTime;
            }
        }

        GGameplayConfigurationPolicyState.JumpFatigueSnapshots.clear();
    }

    void RestorePlayerResourcePolicy()
    {
        auto& Snapshots = GGameplayConfigurationPolicyState.PlayerResourceSnapshots;
        for (const auto& Snapshot : Snapshots)
        {
            auto PlayerController = Snapshot.PlayerController.Get();
            if (!IsSaneObject(PlayerController))
                continue;

            bool bChanged = false;
            if (Snapshot.bHasBuildFree && PlayerController->HasbBuildFree() &&
                PlayerController->bBuildFree != Snapshot.bOriginalBuildFree)
            {
                PlayerController->bBuildFree = Snapshot.bOriginalBuildFree;
                bChanged = true;
            }
            if (Snapshot.bHasInfiniteAmmo && PlayerController->HasbInfiniteAmmo() &&
                PlayerController->bInfiniteAmmo != Snapshot.bOriginalInfiniteAmmo)
            {
                PlayerController->bInfiniteAmmo = Snapshot.bOriginalInfiniteAmmo;
                bChanged = true;
            }
            if (bChanged)
                PlayerController->ForceNetUpdate();
        }
        Snapshots.clear();
    }

    void RestoreGliderRedeployPawnPolicy()
    {
        auto& Snapshots = GGameplayConfigurationPolicyState.GliderRedeployPawnSnapshots;
        for (auto& Snapshot : Snapshots)
        {
            auto Pawn = Snapshot.Pawn.Get();
            if (!IsSaneObject(Pawn))
                continue;

            if (Snapshot.bHasAllowedRow && Pawn->HasGliderRedeployAllowedRow())
            {
                Pawn->GliderRedeployAllowedRow = Snapshot.OriginalAllowedRow;
            }
            if (Snapshot.bHasHeightLimitRow && Pawn->HasGliderRedeployHeighLimitRow())
            {
                Pawn->GliderRedeployHeighLimitRow = Snapshot.OriginalHeightLimitRow;
            }
            if (Snapshot.bHasLateralVelocityMultRow && Pawn
                    ->HasGliderRedeployLateralVelocityMultiplierRow())
            {
                Pawn->GliderRedeployLateralVelocityMultiplierRow =
                    Snapshot.OriginalLateralVelocityMultRow;
            }
        }
        Snapshots.clear();
    }

    void ResetGameplayConfigurationPolicy(bool bRestoreCurrentWorld)
    {
        auto& State = GGameplayConfigurationPolicyState;
        if (bRestoreCurrentWorld)
        {
            RestoreJumpFatiguePolicy();
            RestorePlayerResourcePolicy();
            RestoreGliderRedeployPawnPolicy();

            auto GameState = State.GameState.Get();
            if (State.bGliderRedeployCaptured && IsSaneObject(GameState) && GameState
                    ->HasDefaultGliderRedeployCanRedeploy())
            {
                GameState->DefaultGliderRedeployCanRedeploy = State.OriginalGliderRedeploy;
                if (State.bGliderHeightLimitCaptured && GameState
                        ->HasDefaultRedeployGliderHeightLimit())
                {
                    GameState->DefaultRedeployGliderHeightLimit = State.OriginalGliderHeightLimit;
                }
                if (State.bGliderLateralVelocityMultCaptured && GameState
                        ->HasDefaultRedeployGliderLateralVelocityMult())
                {
                    GameState->DefaultRedeployGliderLateralVelocityMult = State
                            .OriginalGliderLateralVelocityMult;
                }
                GameState->ForceNetUpdate();
            }

            auto World = State.World.Get();
            if (State.bTODMApplied && State.bOriginalTODMSpeedCaptured && IsSaneObject(World))
            {
                if (!UFortKismetLibrary::SetResolvedTimeOfDaySpeedCompat(State.TODMController.Get(),
                            State.OriginalTODMSpeed))
                {
                    UFortKismetLibrary::SetTimeOfDaySpeedCompat(World, State.OriginalTODMSpeed);
                }
            }
        }

        State = FGameplayConfigurationPolicyState{};
        FConfiguration::GliderRedeployRuntimeSupport.store(-1, std::memory_order_release);
    }

    void ApplyJumpFatiguePolicy(AFortGameMode* GameMode)
    {
        auto& State = GGameplayConfigurationPolicyState;
        if (!FConfiguration::bDisableJumpFatigue)
        {
            if (!State.JumpFatigueSnapshots.empty())
                RestoreJumpFatiguePolicy();
            return;
        }

        for (auto It = State.JumpFatigueSnapshots.begin();
            It != State.JumpFatigueSnapshots.end();)
        {
            if (!IsSaneObject(It->MovementComponent.Get()))
            {
                It = State.JumpFatigueSnapshots.erase(It);
                continue;
            }
            ++It;
        }

        auto ApplyController = [&](AFortPlayerControllerAthena* PlayerController)
            {
            if (!IsSaneObject(PlayerController))
                return;
            auto Pawn = PlayerController && IsSaneObject(PlayerController->MyFortPawn)
                    ? PlayerController->MyFortPawn : nullptr;
            if (!Pawn || !Pawn->HasCharacterMovement())
                return;

            auto Movement = (UFortMovementComp_CharacterAthena*)
                    Pawn->GetCharacterMovement();
            if (!IsSaneObject(Movement) || !Movement->HasJumpPenaltyResetTime())
            {
                return;
            }

            auto Existing = std::find_if(State.JumpFatigueSnapshots.begin(),
                State.JumpFatigueSnapshots.end(), [&](const FJumpFatiguePolicySnapshot& Snapshot)
                {
                    return Snapshot.MovementComponent.Get() == Movement;
                });
            if (Existing == State.JumpFatigueSnapshots.end())
            {
                State.JumpFatigueSnapshots.push_back(
                    {
                        TWeakObjectPtr<UFortMovementComp_CharacterAthena>(Movement),
                        Movement->JumpPenaltyResetTime
                    });
            }

            if (Movement->JumpPenaltyResetTime != 0.f)
                Movement->JumpPenaltyResetTime = 0.f;
            };

        if (GameMode->HasAlivePlayers())
        {
            for (auto UncastedController : GameMode->AlivePlayers)
            {
                ApplyController(IsSaneObject(UncastedController) ? UncastedController->Cast<
                            AFortPlayerControllerAthena>() : nullptr);
            }
        }

        auto World = UWorld::GetWorld();
        auto Driver = World ? (UNetDriver*)World->NetDriver : nullptr;
        if (!IsSaneObject(Driver))
            return;

        for (int32 Index = 0;
            Index < Driver->ClientConnections.Num();
            ++Index)
        {
            auto Connection = Driver->ClientConnections[Index];
            ApplyController(IsSaneObject(Connection) && IsSaneObject(Connection->PlayerController)
                    ? Connection->PlayerController->Cast<AFortPlayerControllerAthena>() : nullptr);
            if (IsSaneObject(Connection) && Connection->HasChildren())
            {
                for (int32 ChildIndex = 0;
                    ChildIndex <Connection->Children.Num();
                    ++ChildIndex)
                {
                    auto Child = Connection->Children[ChildIndex];
                    ApplyController(IsSaneObject(Child) && IsSaneObject(Child->PlayerController)
                            ? Child->PlayerController->Cast<AFortPlayerControllerAthena>()
                            : nullptr);
                }
            }
        }

        auto GameInstance = World ? World->OwningGameInstance : nullptr;
        if (IsSaneObject(GameInstance) && GameInstance->HasLocalPlayers())
        {
            for (int32 Index = 0;
                Index < GameInstance->LocalPlayers.Num();
                ++Index)
            {
                auto LocalPlayer = GameInstance->LocalPlayers[Index];
                ApplyController(IsSaneObject(LocalPlayer) && IsSaneObject(LocalPlayer
                                ->PlayerController) ? LocalPlayer->PlayerController->Cast<
                                AFortPlayerControllerAthena>() : nullptr);
            }
        }
    }

    void ApplyPlayerResourcePolicy(UWorld* World)
    {
        auto& Snapshots = GGameplayConfigurationPolicyState.PlayerResourceSnapshots;
        for (auto It = Snapshots.begin();
            It != Snapshots.end();)
        {
            if (!IsSaneObject(It->PlayerController.Get()))
            {
                It = Snapshots.erase(It);
                continue;
            }
            ++It;
        }

        auto Driver = World ? (UNetDriver*)World->NetDriver : nullptr;
        if (!IsSaneObject(Driver))
            return;

        auto ApplyController = [&](AFortPlayerControllerAthena* PlayerController)
            {
            if (!IsSaneObject(PlayerController))
                return;

            auto Existing = std::find_if(Snapshots.begin(), Snapshots.end(),
                [&](const FPlayerResourcePolicySnapshot& Snapshot)
                {
                    return Snapshot.PlayerController.Get() == PlayerController;
                });
            if (Existing == Snapshots.end())
            {
                FPlayerResourcePolicySnapshot Snapshot;
                Snapshot.PlayerController = TWeakObjectPtr<AFortPlayerControllerAthena>(
                            PlayerController);
                Snapshot.bHasBuildFree = PlayerController->HasbBuildFree();
                if (Snapshot.bHasBuildFree)
                {
                    Snapshot.bOriginalBuildFree = PlayerController->bBuildFree;
                }
                Snapshot.bHasInfiniteAmmo = PlayerController->HasbInfiniteAmmo();
                if (Snapshot.bHasInfiniteAmmo)
                {
                    Snapshot.bOriginalInfiniteAmmo = PlayerController->bInfiniteAmmo;
                }
                Snapshots.push_back(Snapshot);
            }

            bool bChanged = false;
            if (PlayerController->HasbBuildFree() && PlayerController->bBuildFree !=
                    FConfiguration::bInfiniteMats)
            {
                PlayerController->bBuildFree = FConfiguration::bInfiniteMats;
                bChanged = true;
            }
            if (PlayerController->HasbInfiniteAmmo() && PlayerController->bInfiniteAmmo !=
                    FConfiguration::bInfiniteAmmo)
            {
                PlayerController->bInfiniteAmmo = FConfiguration::bInfiniteAmmo;
                bChanged = true;
            }
            if (bChanged)
                PlayerController->ForceNetUpdate();
            };

        auto ApplyConnection = [&](UNetConnection* Connection)
            {
                if (!IsSaneObject(Connection))
                    return;

                ApplyController(IsSaneObject(Connection->PlayerController)
                        ? Connection->PlayerController->Cast<AFortPlayerControllerAthena>()
                        : nullptr);

                if (!Connection->HasChildren())
                    return;
                for (int32 ChildIndex = 0;
                    ChildIndex <Connection->Children.Num();
                    ++ChildIndex)
                {
                    auto Child = Connection->Children[ChildIndex];
                    ApplyController(IsSaneObject(Child) && IsSaneObject(Child->PlayerController)
                            ? Child->PlayerController->Cast<AFortPlayerControllerAthena>()
                            : nullptr);
                }
            };

        for (int32 Index = 0;
            Index < Driver->ClientConnections.Num();
            ++Index)
        {
            ApplyConnection(Driver->ClientConnections[Index]);
        }

        auto GameInstance = World ? World->OwningGameInstance : nullptr;
        if (IsSaneObject(GameInstance) && GameInstance->HasLocalPlayers())
        {
            for (int32 Index = 0;
                Index < GameInstance->LocalPlayers.Num();
                ++Index)
            {
                auto LocalPlayer = GameInstance->LocalPlayers[Index];
                ApplyController(IsSaneObject(LocalPlayer) && IsSaneObject(LocalPlayer
                                ->PlayerController) ? LocalPlayer->PlayerController->Cast<
                                AFortPlayerControllerAthena>() : nullptr);
            }
        }
    }

    float EvaluateGliderRedeployRow(FScalableFloat& Row)
    {
        const float BaseValue = Row.Value;
        auto CurveTable = (UObject*)Row.Curve.CurveTable;
        if (!CurveTable || !IsSaneObject(CurveTable) || !Row.Curve.RowName.IsValid())
        {
            return std::isfinite(BaseValue) ? BaseValue : 0.f;
        }

        auto Library = UDataTableFunctionLibrary::StaticClass();
        auto Defaults = Library ? Library->GetDefaultObj() : nullptr;
        if (!IsSaneObject(Defaults) || !Defaults->GetFunction("EvaluateCurveTableRow"))
        {
            return std::isfinite(BaseValue) ? BaseValue : 0.f;
        }

        const float Value = Row.Evaluate();
        return std::isfinite(Value) ? Value : 0.f;
    }

    AFortPlayerPawnAthena* ResolveGliderRedeployPawnDefaults(AFortGameMode* GameMode)
    {
        auto PawnBaseClass = AFortPlayerPawnAthena::StaticClass();
        if (!PawnBaseClass)
            return nullptr;

        auto PawnClass = IsSaneObject(GameMode) && GameMode->HasDefaultPawnClass()
                ? GameMode->DefaultPawnClass : nullptr;
        if (IsSaneObject((UObject*)PawnClass))
        {
            auto Defaults = PawnClass->GetDefaultObj();
            if (IsSaneObject(Defaults) && Defaults->IsA(PawnBaseClass))
            {
                return (AFortPlayerPawnAthena*)Defaults;
            }
        }

        auto AthenaDefaults = (AFortPlayerPawnAthena*)
                AFortPlayerPawnAthena::GetDefaultObj();
        return IsSaneObject((UObject*)AthenaDefaults) ? AthenaDefaults : nullptr;
    }

    void ResolveGliderRedeployPolicyValues(AFortGameMode* GameMode, float& OutHeightLimit,
        float& OutLateralVelocityMult)
    {
        OutHeightLimit = 0.f;
        OutLateralVelocityMult = 0.f;

        auto Defaults = ResolveGliderRedeployPawnDefaults(GameMode);
        if (!Defaults)
            return;

        if (Defaults->HasGliderRedeployHeighLimitRow())
        {
            OutHeightLimit = EvaluateGliderRedeployRow(Defaults->GliderRedeployHeighLimitRow);
        }
        if (Defaults->HasGliderRedeployLateralVelocityMultiplierRow())
        {
            OutLateralVelocityMult = EvaluateGliderRedeployRow(Defaults
                        ->GliderRedeployLateralVelocityMultiplierRow);
        }
    }

    float SelectGliderRedeployValue(float AuthoredValue, float OriginalValue, float FallbackValue)
    {
        if (std::isfinite(AuthoredValue) && AuthoredValue > 0.f)
        {
            return AuthoredValue;
        }
        if (std::isfinite(OriginalValue) && OriginalValue > 0.f)
        {
            return OriginalValue;
        }
        return FallbackValue;
    }

    void WriteGliderRedeployRow(FScalableFloat& Row, float Value)
    {
        if (Row.Value == Value && !Row.Curve.CurveTable)
            return;

        Row.Value = Value;
        Row.Curve.CurveTable = nullptr;
        Row.Curve.RowName.ComparisonIndex = 0;
        Row.Curve.RowName.Number = 0;
    }

    void ApplyGliderRedeployPawnPolicy(AFortGameMode* GameMode, UWorld* World, bool bEnabled,
        float HeightLimit, float LateralVelocityMult)
    {
        auto& Snapshots = GGameplayConfigurationPolicyState.GliderRedeployPawnSnapshots;
        for (auto It = Snapshots.begin();
            It != Snapshots.end();)
        {
            if (!IsSaneObject(It->Pawn.Get()))
            {
                It = Snapshots.erase(It);
                continue;
            }
            ++It;
        }

        if (!bEnabled)
        {
            if (!Snapshots.empty())
                RestoreGliderRedeployPawnPolicy();
            return;
        }

        auto ApplyPawn = [&](AFortPlayerPawnAthena* Pawn)
            {
            if (!IsSaneObject(Pawn))
                return;

            const bool bHasAllowedRow = Pawn->HasGliderRedeployAllowedRow();
            const bool bHasHeightLimitRow = Pawn->HasGliderRedeployHeighLimitRow();
            const bool bHasLateralVelocityMultRow = Pawn
                    ->HasGliderRedeployLateralVelocityMultiplierRow();
            if (!bHasAllowedRow && !bHasHeightLimitRow && !bHasLateralVelocityMultRow)
            {
                return;
            }

            auto Existing = std::find_if(Snapshots.begin(), Snapshots.end(),
                [&](const FGliderRedeployPawnSnapshot& Snapshot)
                {
                    return Snapshot.Pawn.Get() == Pawn;
                });
            if (Existing == Snapshots.end())
            {
                FGliderRedeployPawnSnapshot Snapshot;
                Snapshot.Pawn = TWeakObjectPtr<AFortPlayerPawnAthena>(Pawn);
                Snapshot.bHasAllowedRow = bHasAllowedRow;
                if (bHasAllowedRow)
                {
                    Snapshot.OriginalAllowedRow = Pawn->GliderRedeployAllowedRow;
                }
                Snapshot.bHasHeightLimitRow = bHasHeightLimitRow;
                if (bHasHeightLimitRow)
                {
                    Snapshot.OriginalHeightLimitRow = Pawn->GliderRedeployHeighLimitRow;
                }
                Snapshot.bHasLateralVelocityMultRow = bHasLateralVelocityMultRow;
                if (bHasLateralVelocityMultRow)
                {
                    Snapshot.OriginalLateralVelocityMultRow = Pawn
                            ->GliderRedeployLateralVelocityMultiplierRow;
                }
                Snapshots.push_back(Snapshot);
            }

            if (bHasAllowedRow)
            {
                WriteGliderRedeployRow(Pawn->GliderRedeployAllowedRow, 1.f);
            }
            if (bHasHeightLimitRow && HeightLimit > 0.f)
            {
                WriteGliderRedeployRow(Pawn->GliderRedeployHeighLimitRow, HeightLimit);
            }
            if (bHasLateralVelocityMultRow && LateralVelocityMult > 0.f)
            {
                WriteGliderRedeployRow(Pawn->GliderRedeployLateralVelocityMultiplierRow,
                    LateralVelocityMult);
            }
            };

        auto ApplyController = [&](AFortPlayerControllerAthena* PlayerController)
            {
                if (!IsSaneObject(PlayerController))
                    return;

                ApplyPawn(IsSaneObject(PlayerController->MyFortPawn) ? PlayerController->MyFortPawn
                        : nullptr);
            };

        ApplyPawn(ResolveGliderRedeployPawnDefaults(GameMode));

        if (IsSaneObject(GameMode) && GameMode->HasAlivePlayers())
        {
            for (auto UncastedController : GameMode->AlivePlayers)
            {
                ApplyController(IsSaneObject(UncastedController) ? UncastedController->Cast<
                            AFortPlayerControllerAthena>() : nullptr);
            }
        }

        auto Driver = World ? (UNetDriver*)World->NetDriver : nullptr;
        if (!IsSaneObject(Driver))
            return;

        auto ApplyConnection = [&](UNetConnection* Connection)
            {
                if (!IsSaneObject(Connection))
                    return;

                ApplyController(IsSaneObject(Connection->PlayerController)
                        ? Connection->PlayerController->Cast<AFortPlayerControllerAthena>()
                        : nullptr);

                if (!Connection->HasChildren())
                    return;
                for (int32 ChildIndex = 0;
                    ChildIndex <Connection->Children.Num();
                    ++ChildIndex)
                {
                    auto Child = Connection->Children[ChildIndex];
                    ApplyController(IsSaneObject(Child) && IsSaneObject(Child->PlayerController)
                            ? Child->PlayerController->Cast<AFortPlayerControllerAthena>()
                            : nullptr);
                }
            };

        for (int32 Index = 0;
            Index < Driver->ClientConnections.Num();
            ++Index)
        {
            ApplyConnection(Driver->ClientConnections[Index]);
        }
    }

    UFortGameStateComponent_BattleRoyaleGamePhaseLogic*
        ResolveGameplayPolicyPhaseLogic(UWorld* World)
    {
        auto PhaseLogicClass = UFortGameStateComponent_BattleRoyaleGamePhaseLogic::StaticClass();
        auto DefaultObject = PhaseLogicClass
                ? (const UFortGameStateComponent_BattleRoyaleGamePhaseLogic*)
                    PhaseLogicClass->GetDefaultObj() : nullptr;
        if (!DefaultObject || !DefaultObject->GetFunction("Get"))
        {
            return nullptr;
        }

        auto PhaseLogic = UFortGameStateComponent_BattleRoyaleGamePhaseLogic::Get(World);
        return IsSaneObject(PhaseLogic) ? PhaseLogic : nullptr;
    }

    void ApplyWarmupSchedule(AFortGameMode* GameMode, AFortGameStateAthena* GameState,
        UFortGameStateComponent_BattleRoyaleGamePhaseLogic* PhaseLogic, float StartTime,
        float EndTime, float Duration)
    {
        bool bGameStateChanged = false;
        if (GameState->HasWarmupCountdownStartTime() && std::fabs(
                GameState->WarmupCountdownStartTime - StartTime) > 0.01f)
        {
            GameState->WarmupCountdownStartTime = StartTime;
            bGameStateChanged = true;
        }
        if (GameState->HasWarmupCountdownEndTime() && std::fabs(GameState->WarmupCountdownEndTime -
                    EndTime) > 0.01f)
        {
            GameState->WarmupCountdownEndTime = EndTime;
            bGameStateChanged = true;
        }
        if (GameMode->HasWarmupCountdownDuration())
            GameMode->WarmupCountdownDuration = Duration;
        if (GameMode->HasWarmupEarlyCountdownDuration())
            GameMode->WarmupEarlyCountdownDuration = Duration;

        if (PhaseLogic)
        {
            if (PhaseLogic->HasWarmupCountdownStartTime())
            {
                PhaseLogic->WarmupCountdownStartTime = StartTime;
            }
            if (PhaseLogic->HasWarmupCountdownEndTime())
            {
                PhaseLogic->WarmupCountdownEndTime = EndTime;
            }
            if (PhaseLogic->HasWarmupCountdownDuration())
            {
                PhaseLogic->WarmupCountdownDuration = Duration;
            }
            if (PhaseLogic->HasWarmupEarlyCountdownDuration())
            {
                PhaseLogic->WarmupEarlyCountdownDuration = Duration;
            }
        }

        if (bGameStateChanged)
            GameState->ForceNetUpdate();
    }
}

void AFortGameMode::TickSupplyDropSuppression(bool bForceDiscovery)
{
    ApplySupplyDropSuppression(UWorld::GetWorld(), bForceDiscovery);
}

void AFortGameMode::TickGameplayConfigurationPolicy(float DeltaSeconds)
{
    auto World = UWorld::GetWorld();
    auto GameMode = World && World->AuthorityGameMode ? (AFortGameMode*)World->AuthorityGameMode
            : nullptr;
    auto GameState = GameMode ? (AFortGameStateAthena*)GameMode->GameState : nullptr;
    if (!IsSaneObject(World) || !IsSaneObject(GameMode) || !IsSaneObject(GameState))
    {
        ResetGameplayConfigurationPolicy(true);
        return;
    }

    auto& State = GGameplayConfigurationPolicyState;
    if (State.World.Get() != World || State.GameState.Get() != GameState)
    {
        ResetGameplayConfigurationPolicy(true);
        State.World = TWeakObjectPtr<UWorld>(World);
        State.GameState = TWeakObjectPtr<AFortGameStateAthena>(GameState);
        FConfiguration::bStartBusRequested.store(false, std::memory_order_release);
    }

    auto Playlist = ResolveSupplyDropPlaylist(World);

    const bool bGliderBuildSupported = FConfiguration::IsGliderRedeploySupportedBuild();
    const bool bGliderPolicyAvailable = bGliderBuildSupported && GUI::UsesDefaultMatchSettings(
            GUI::GetSelectedPlaylist());
    if (!bGliderBuildSupported && FConfiguration::bGliderRedeploy.load(std::memory_order_acquire))
    {
        FConfiguration::bGliderRedeploy.store(false, std::memory_order_release);
    }
    if (bGliderBuildSupported)
    {
        auto PawnDefaults = ResolveGliderRedeployPawnDefaults(GameMode);
        const bool bRuntimeSupported = GameState->HasDefaultGliderRedeployCanRedeploy() ||
            (PawnDefaults && PawnDefaults->HasGliderRedeployAllowedRow());
        FConfiguration::GliderRedeployRuntimeSupport.store(bRuntimeSupported ? 1 : 0,
            std::memory_order_release);
    }
    if (bGliderPolicyAvailable && !State.bGliderRedeployCaptured && GameState
            ->HasDefaultGliderRedeployCanRedeploy())
    {
        State.OriginalGliderRedeploy = GameState->DefaultGliderRedeployCanRedeploy;
        State.bGliderRedeployCaptured = true;

        State.bGliderHeightLimitCaptured = GameState->HasDefaultRedeployGliderHeightLimit();
        if (State.bGliderHeightLimitCaptured)
        {
            State.OriginalGliderHeightLimit = GameState->DefaultRedeployGliderHeightLimit;
        }
        State.bGliderLateralVelocityMultCaptured = GameState
                ->HasDefaultRedeployGliderLateralVelocityMult();
        if (State.bGliderLateralVelocityMultCaptured)
        {
            State.OriginalGliderLateralVelocityMult = GameState
                    ->DefaultRedeployGliderLateralVelocityMult;
        }

        if (State.OriginalGliderRedeploy > 0.f)
        {
            FConfiguration::bGliderRedeploy.store(true, std::memory_order_release);
        }
    }
    if (bGliderPolicyAvailable && !State.bGliderRowValuesResolved)
    {
        State.bGliderRowValuesResolved = true;

        const bool bHasStateHeightLimit = GameState->HasDefaultRedeployGliderHeightLimit();
        const float StateHeightLimit = bHasStateHeightLimit
            ? GameState->DefaultRedeployGliderHeightLimit : 0.f;
        const bool bHasStateLateralVelocityMult = GameState
                ->HasDefaultRedeployGliderLateralVelocityMult();
        const float StateLateralVelocityMult = bHasStateLateralVelocityMult ? GameState
                    ->DefaultRedeployGliderLateralVelocityMult : 0.f;

        float AuthoredHeightLimit = 0.f;
        float AuthoredLateralVelocityMult = 0.f;
        ResolveGliderRedeployPolicyValues(GameMode, AuthoredHeightLimit,
            AuthoredLateralVelocityMult);
        const float GroundTraceDistance = GameState
                ->HasDefaultParachuteDeployTraceForGroundDistance() ? GameState
                    ->DefaultParachuteDeployTraceForGroundDistance : 0.f;
        State.DesiredGliderHeightLimit = SelectGliderRedeployValue(AuthoredHeightLimit,
                StateHeightLimit, SelectGliderRedeployValue(GroundTraceDistance, 0.f,
                    FConfiguration::GliderRedeployFallbackHeightLimit));
        State.DesiredGliderLateralVelocityMult = SelectGliderRedeployValue(
                AuthoredLateralVelocityMult, StateLateralVelocityMult, FConfiguration::
                    GliderRedeployFallbackLateralVelocityMult);
        SDK::DbgLog("  [GliderRedeploy] FN=%.2f authored height=%.2f lateral=%.2f "
            "state height=%.2f lateral=%.2f trace=%.2f -> "
            "height=%.2f lateral=%.2f\n", VersionInfo.FortniteVersion, AuthoredHeightLimit,
            AuthoredLateralVelocityMult, StateHeightLimit, StateLateralVelocityMult,
            GroundTraceDistance, State.DesiredGliderHeightLimit,
            State.DesiredGliderLateralVelocityMult);
    }
    const bool bGliderRedeployEnabled = bGliderPolicyAvailable &&
        FConfiguration::bGliderRedeploy.load(std::memory_order_acquire);
    if (bGliderPolicyAvailable && GameState->HasDefaultGliderRedeployCanRedeploy())
    {
        float DesiredRedeploy = bGliderRedeployEnabled ? 1.f : 0.f;
        bool bGliderStateChanged = false;
        if (GameState->DefaultGliderRedeployCanRedeploy != DesiredRedeploy)
        {
            GameState->DefaultGliderRedeployCanRedeploy = DesiredRedeploy;
            bGliderStateChanged = true;
        }
        if (State.bGliderHeightLimitCaptured)
        {
            float DesiredHeightLimit = bGliderRedeployEnabled ? State.DesiredGliderHeightLimit
                    : State.OriginalGliderHeightLimit;
            if (GameState->DefaultRedeployGliderHeightLimit != DesiredHeightLimit)
            {
                GameState->DefaultRedeployGliderHeightLimit = DesiredHeightLimit;
                bGliderStateChanged = true;
            }
        }
        if (State.bGliderLateralVelocityMultCaptured)
        {
            float DesiredLateralVelocityMult = bGliderRedeployEnabled ? State
                        .DesiredGliderLateralVelocityMult : State.OriginalGliderLateralVelocityMult;
            if (GameState->DefaultRedeployGliderLateralVelocityMult != DesiredLateralVelocityMult)
            {
                GameState->DefaultRedeployGliderLateralVelocityMult = DesiredLateralVelocityMult;
                bGliderStateChanged = true;
            }
        }
        if (bGliderStateChanged)
            GameState->ForceNetUpdate();
    }
    else if (State.bGliderRedeployCaptured)
    {
        if (GameState->HasDefaultGliderRedeployCanRedeploy())
        {
            GameState->DefaultGliderRedeployCanRedeploy = State.OriginalGliderRedeploy;
            if (State.bGliderHeightLimitCaptured && GameState
                    ->HasDefaultRedeployGliderHeightLimit())
            {
                GameState->DefaultRedeployGliderHeightLimit = State.OriginalGliderHeightLimit;
            }
            if (State.bGliderLateralVelocityMultCaptured && GameState
                    ->HasDefaultRedeployGliderLateralVelocityMult())
            {
                GameState->DefaultRedeployGliderLateralVelocityMult =
                    State.OriginalGliderLateralVelocityMult;
            }
            GameState->ForceNetUpdate();
        }
        State.bGliderRedeployCaptured = false;
        State.bGliderHeightLimitCaptured = false;
        State.bGliderLateralVelocityMultCaptured = false;
    }

    ApplyGliderRedeployPawnPolicy(GameMode, World, bGliderRedeployEnabled,
        State.DesiredGliderHeightLimit, State.DesiredGliderLateralVelocityMult);

    ApplyJumpFatiguePolicy(GameMode);
    // Do not mirror these into the native bBuildFree/bInfiniteAmmo flags: 12.61 renders them as sentinel HUD values.

    const float SafeDeltaSeconds = std::isfinite(DeltaSeconds) && DeltaSeconds > 0.f
            ? (std::min)(DeltaSeconds, 1.f) : 0.f;
    State.TODMReapplySeconds += SafeDeltaSeconds;
    const bool bAutoPauseTODM = FConfiguration::bAutoPauseTODM.load(std::memory_order_acquire);
    auto TODMController = bAutoPauseTODM ? UFortKismetLibrary::GetTimeOfDayControllerCompat(World)
            : State.TODMController.Get();
    auto PreviousTODMController = State.TODMController.Get();
    if (bAutoPauseTODM && PreviousTODMController != TODMController)
    {
        if (PreviousTODMController && State.bTODMApplied && State.bOriginalTODMSpeedCaptured)
        {
            UFortKismetLibrary::SetResolvedTimeOfDaySpeedCompat(PreviousTODMController,
                    State.OriginalTODMSpeed);
        }
        State.TODMController = TODMController ? TWeakObjectPtr<UObject>(TODMController)
                : TWeakObjectPtr<UObject>{};
        State.bTODMApplied = false;
        State.bOriginalTODMSpeedCaptured = false;
        State.LastTODMTime = -1.f;
        State.TODMReapplySeconds = 0.f;
        State.bLoggedTODMSuccess = false;
        State.bLoggedTODMFailure = false;
    }

    if (bAutoPauseTODM)
    {
        if (!State.bTODMApplied && !State.bOriginalTODMSpeedCaptured)
        {
            float OriginalSpeed = 0.f;
            if (UFortKismetLibrary::GetTimeOfDaySpeedCompat(World, OriginalSpeed) &&
                std::isfinite(OriginalSpeed))
            {
                State.OriginalTODMSpeed = OriginalSpeed;
                State.bOriginalTODMSpeedCaptured = true;
            }
        }

        float DesiredTime = FConfiguration::TODMTime.load(std::memory_order_acquire);
        if (!std::isfinite(DesiredTime))
            DesiredTime = 7.f;
        DesiredTime = std::fmod(DesiredTime, 24.f);
        if (DesiredTime < 0.f)
            DesiredTime += 24.f;

        const bool bPeriodicReassert = State.TODMReapplySeconds >= 0.5f;
        bool bNeedsTimeSeek = !State.bTODMApplied || std::fabs(State.LastTODMTime -
                DesiredTime) > 0.001f;

        if (!bNeedsTimeSeek && bPeriodicReassert)
        {
            float CurrentTime = 0.f;
            if (!TODMController || !UFortKismetLibrary::GetTimeOfDayCompat(World, CurrentTime) ||
                (std::min)(std::fabs(CurrentTime - DesiredTime), 24.f - std::fabs(CurrentTime -
                        DesiredTime)) > 0.02f)
            {
                bNeedsTimeSeek = true;
            }
        }

        bool bTimeApplied = true;
        if (bNeedsTimeSeek)
        {
            bTimeApplied = UFortKismetLibrary::SetTimeOfDayCompat(World, DesiredTime);
        }

        bool bPauseApplied = true;
        if (!State.bTODMApplied || bNeedsTimeSeek || bPeriodicReassert)
        {
            bPauseApplied = UFortKismetLibrary::SetTimeOfDaySpeedCompat(World, 0.f);
        }

        if (bTimeApplied && bPauseApplied)
        {
            State.bTODMApplied = true;
            if (bNeedsTimeSeek)
            {
                State.LastTODMTime = DesiredTime;
            }
            if (!State.bLoggedTODMSuccess)
            {
                float ObservedTime = -1.f;
                float ObservedSpeed = -1.f;
                const bool bHasTimeReadback = UFortKismetLibrary::GetTimeOfDayCompat(
                            World, ObservedTime);
                const bool bHasSpeedReadback = UFortKismetLibrary::GetTimeOfDaySpeedCompat(
                            World, ObservedSpeed);
                SDK::DbgLog("[TimeOfDay] auto-pause applied "
                    "version=%.2f controller=%p name=%s "
                    "requested=%.2f observed=%s%.2f "
                    "speed=%s%.2f\n", VersionInfo.FortniteVersion, (void*)TODMController,
                    TODMController ? TODMController->Name.ToString().c_str() : "static-fallback",
                    DesiredTime, bHasTimeReadback ? "" : "unavailable/", ObservedTime,
                    bHasSpeedReadback ? "" : "unavailable/", ObservedSpeed);
                State.bLoggedTODMSuccess = true;
            }
        }
        else if (!State.bLoggedTODMFailure)
        {
            SDK::DbgLog("[TimeOfDay] auto-pause pending "
                "version=%.2f controller=%p "
                "timeApplied=%d pauseApplied=%d\n", VersionInfo.FortniteVersion,
                (void*)TODMController, bTimeApplied ? 1 : 0, bPauseApplied ? 1 : 0);
            State.bLoggedTODMFailure = true;
        }

        if (bPeriodicReassert)
        {
            State.TODMReapplySeconds = 0.f;
        }
    }
    else if (State.bTODMApplied)
    {
        if (State.bOriginalTODMSpeedCaptured)
        {
            if (!UFortKismetLibrary::SetResolvedTimeOfDaySpeedCompat(State.TODMController.Get(),
                        State.OriginalTODMSpeed))
            {
                UFortKismetLibrary::SetTimeOfDaySpeedCompat(World, State.OriginalTODMSpeed);
            }
        }
        State.bTODMApplied = false;
        State.bOriginalTODMSpeedCaptured = false;
        State.TODMController = {};
        State.LastTODMTime = -1.f;
        State.TODMReapplySeconds = 0.f;
        State.bLoggedTODMSuccess = false;
        State.bLoggedTODMFailure = false;
    }

    const bool bWarmupActive = GUI::gsStatus == Joinable && (!GameState->HasGamePhase() ||
            GameState->GamePhase <(uint8)EAthenaGamePhase::Aircraft);
    const bool bSkipAircraft = Playlist && Playlist->HasbSkipAircraft() && Playlist->bSkipAircraft;
    const bool bOwnsAutomaticBusSchedule = IsAuthoritativeBusPolicySelection();
    if (bWarmupActive && !bSkipAircraft && FConfiguration::bStartBusRequested.exchange(
            false, std::memory_order_acq_rel))
    {
        if (!State.bManualBusRelease)
        {
            State.bManualBusRelease = true;
            State.BusPolicyMode = -1;
        }
    }

    if (bWarmupActive && !bSkipAircraft && (bOwnsAutomaticBusSchedule || State.bManualBusRelease))
    {
        const int32 DesiredBusMode = State.bManualBusRelease ? 2
                : (FConfiguration::bAutoBusStart.load() ? 1 : 0);
        const float DesiredDelay = DesiredBusMode == 2 ? 10.f : (DesiredBusMode == 1 ? std::clamp(
                        FConfiguration::BusStartDelay.load(), 0.f, 300.f) : 99999999.f);
        const float CurrentTime = (float)UGameplayStatics::GetTimeSeconds(World);
        static const FName InProgress(L"InProgress");
        const bool bCanStartAircraft = GameMode->MatchState == InProgress &&
            GameMode->AlivePlayers.Num() > 0;
        const bool bPolicyChanged = State.BusPolicyMode != DesiredBusMode || std::fabs(
                State.BusPolicyDelay - DesiredDelay) > 0.01f;
        if (bPolicyChanged)
        {
            State.BusPolicyMode = DesiredBusMode;
            State.BusPolicyDelay = DesiredDelay;
            State.bBusCountdownArmed = false;
            State.bAircraftStartRequested = false;
            State.bLoggedBlockedAircraftStart = false;
            State.BusNextStartAttemptTime = 0.f;
            State.BusScheduleStartTime = CurrentTime;
            State.BusScheduleEndTime = CurrentTime + 99999999.f;
        }

        if (DesiredBusMode != 0 && bCanStartAircraft && !State.bBusCountdownArmed)
        {
            State.bBusCountdownArmed = true;
            State.bAircraftStartRequested = false;
            State.BusNextStartAttemptTime = 0.f;
            State.BusScheduleStartTime = CurrentTime;
            State.BusScheduleEndTime = CurrentTime + DesiredDelay;
            SDK::DbgLog("[GameplayPolicy] bus countdown armed mode=%d "
                "delay=%.2f FN=%.2f\n", DesiredBusMode, DesiredDelay, VersionInfo.FortniteVersion);
        }
        else if ((!bCanStartAircraft || DesiredBusMode == 0) && State.bBusCountdownArmed)
        {
            State.bBusCountdownArmed = false;
            State.bAircraftStartRequested = false;
            State.BusNextStartAttemptTime = 0.f;
            State.BusScheduleStartTime = CurrentTime;
            State.BusScheduleEndTime = CurrentTime + 99999999.f;
        }

        const float AppliedDuration = State.bBusCountdownArmed ? DesiredDelay : 99999999.f;

        auto PhaseLogic = ResolveGameplayPolicyPhaseLogic(World);
        ApplyWarmupSchedule(GameMode, GameState, PhaseLogic, State.BusScheduleStartTime,
            State.BusScheduleEndTime, AppliedDuration);

        if (VersionInfo.FortniteVersion < 11.00 && DesiredBusMode != 0 && bCanStartAircraft &&
            State.bBusCountdownArmed && CurrentTime >= State.BusScheduleEndTime && CurrentTime >=
                State.BusNextStartAttemptTime)
        {
            State.bAircraftStartRequested = true;
            State.BusNextStartAttemptTime = CurrentTime + 1.f;
            UKismetSystemLibrary::ExecuteConsoleCommand(World, FString(L"startaircraft"), nullptr);
        }
    }
    else
    {
        State.BusPolicyMode = -1;
        State.BusPolicyDelay = -1.f;
        State.bBusCountdownArmed = false;
        State.bAircraftStartRequested = false;
        State.bLoggedBlockedAircraftStart = false;
        State.BusNextStartAttemptTime = 0.f;
        if (!bWarmupActive)
            State.bManualBusRelease = false;
    }
}

void AFortGameMode::TickPendingVehicleSpawns()
{
    if (!UsesDeferredVehicleSpawnDiscovery() || !GDeferredVehicleSpawnState.Started ||
        !GDeferredVehicleSpawnState.Active)
    {
        return;
    }

    auto* World = UWorld::GetWorld();
    if (!World || GDeferredVehicleSpawnState.World.Get() != World)
    {
        GDeferredVehicleSpawnState.Active = false;
        return;
    }

    const ULONGLONG CurrentTimeMs = GetTickCount64();
    if (CurrentTimeMs <GDeferredVehicleSpawnState.NextAttemptTimeMs)
    {
        return;
    }
    const bool FinalPass = CurrentTimeMs >= GDeferredVehicleSpawnState.DeadlineTimeMs;
    RunVehicleSpawnDiscoveryPass();
    if (FinalPass)
    {
        GDeferredVehicleSpawnState.Active = false;
        SDK::DbgLog("[VehicleSpawn] discovery complete passes=%u "
            "spawned=%d processed=%d\n", GDeferredVehicleSpawnState.PassCount,
            GDeferredVehicleSpawnState.TotalSpawned, static_cast<int32>(GDeferredVehicleSpawnState
                    .ProcessedSources.size()));
        return;
    }

    GDeferredVehicleSpawnState.NextAttemptTimeMs = CurrentTimeMs + VehicleSpawnRetryIntervalMs;
}

namespace
{
    struct FManagedPlaylistStreamingState
    {
        UWorld* World = nullptr;
        const UFortPlaylistAthena* Playlist = nullptr;
        ULONGLONG FirstObservedTimeMs = 0;
        ULONGLONG NextRetryTimeMs = 0;
        bool bLoggedInvalidTracker = false;
        bool bLoggedExternalFallback = false;
        std::vector<FName> LevelNamesByTrackerIndex;
        std::vector<ULevelStreamingDynamic*> StreamingObjectsByTrackerIndex;
    };

    FManagedPlaylistStreamingState GManagedPlaylistStreamingState;

    bool TryGetPlaylistLevelName(const FSoftObjectPtr& SoftLevel, FName& OutLevelName)
    {
        OutLevelName = FName();
        if (VersionInfo.FortniteVersion < 23)
        {
            if (!SoftLevel.ObjectID.AssetPathName.IsValid())
                return false;
            OutLevelName = SoftLevel.ObjectID.AssetPathName;
            return true;
        }

        // UE5 split FSoftObjectPath into package/asset names and 5.3 moved them, so 27.11 would read weak-pointer bytes.
        const uint8* Value = reinterpret_cast<const uint8*>(&SoftLevel);
        const uint32 PackageOffset = VersionInfo.EngineVersion < 5.3 ? 0x10 : 0x08;
        const uint32 AssetOffset = VersionInfo.EngineVersion < 5.3 ? 0x14 : 0x0C;
        if (!SDK::MemReadable(Value + PackageOffset, sizeof(FName)) || !SDK::MemReadable(
                Value + AssetOffset, sizeof(FName)))
        {
            return false;
        }

        const auto& PackageName = *reinterpret_cast<const FName*>(Value + PackageOffset);
        const auto& AssetName = *reinterpret_cast<const FName*>(Value + AssetOffset);
        if (!PackageName.IsValid())
            return false;

        auto FullPath = PackageName.ToWString();
        if (AssetName.IsValid())
        {
            FullPath += L".";
            FullPath += AssetName.ToWString();
        }
        if (FullPath.empty() || FullPath[0] != L'/')
            return false;

        OutLevelName = FName(FullPath.c_str());
        return OutLevelName.IsValid();
    }

    bool IsSaneReflectedArray(const void* Data, int32 Num, int32 Max, int32 ElementSize,
        int32 MaximumElements)
    {
        if (Num < 0 || Max < Num || Max > MaximumElements || ElementSize <= 0)
        {
            return false;
        }

        if (Max == 0)
            return Data == nullptr;

        return Data && SDK::MemReadable(Data, static_cast<size_t>(Max) *
                    static_cast<size_t>(ElementSize));
    }

    bool GetInternalPlaylistStreamingTracker(AFortGameStateAthena* GameState,
        const TArray<FPlaylistStreamedLevelData>** OutTracker, int32* OutElementSize)
    {
        if (OutTracker)
            *OutTracker = nullptr;
        if (OutElementSize)
            *OutElementSize = 0;
        if (!GameState || !GameState->HasAdditionalPlaylistLevelsStreamed())
        {
            return false;
        }

        const int32 ReplicatedLevelsOffset = GameState->GetOffset(
                "AdditionalPlaylistLevelsStreamed");
        int32 TrackerOffset = GameState->GetOffset("AdditionalPlaylistLevels");
        const UStruct* TrackerStruct = FPlaylistStreamedLevelData::StaticStruct();
        if (ReplicatedLevelsOffset < 0x10 || !TrackerStruct || !FPlaylistStreamedLevelData::
                HasbIsFinishedStreaming())
        {
            return false;
        }

        const int32 ElementSize = TrackerStruct->GetPropertiesSize();
        if (ElementSize < static_cast<int32>(sizeof(void*)) || ElementSize > 0x100)
        {
            return false;
        }

        const bool bKnownAdjacentTrackerLayout = std::fabs(
                VersionInfo.FortniteVersion - 9.40) < 0.001 || std::fabs(
                VersionInfo.FortniteVersion - 9.41) < 0.001 || std::fabs(
                VersionInfo.FortniteVersion - 18.40) < 0.001 || std::fabs(
                VersionInfo.FortniteVersion - 27.11) < 0.001;
        const bool bUsingAdjacentTracker = TrackerOffset < 0 && bKnownAdjacentTrackerLayout;
        if (bUsingAdjacentTracker)
            TrackerOffset = ReplicatedLevelsOffset - 0x10;
        const int32 GameStateSize = GameState->Class ? GameState->Class->GetPropertiesSize() : 0;
        if (TrackerOffset < 0 || TrackerOffset == ReplicatedLevelsOffset || GameStateSize <= 0 ||
            TrackerOffset > GameStateSize - static_cast<int32>(sizeof(TArray<void*>)) ||
            ReplicatedLevelsOffset > GameStateSize - static_cast<int32>(sizeof(TArray<void*>)) ||
            (bUsingAdjacentTracker && TrackerOffset + static_cast<int32>(sizeof(TArray<void*>)) !=
                 ReplicatedLevelsOffset))
        {
            return false;
        }

        const auto Tracker = reinterpret_cast<const TArray<FPlaylistStreamedLevelData>*>(
                reinterpret_cast<uint8*>(GameState) + TrackerOffset);
        if (!SDK::MemReadable(Tracker, sizeof(*Tracker)) || !IsSaneReflectedArray(Tracker->Data,
                Tracker->Num(), Tracker->Max(), ElementSize, 256))
        {
            return false;
        }

        if (OutTracker)
            *OutTracker = Tracker;
        if (OutElementSize)
            *OutElementSize = ElementSize;
        return true;
    }

    bool EnsureReplicatedPlaylistLevel(AFortGameStateAthena* GameState, const FName& LevelName,
        bool bServerOnly, bool* OutAdded)
    {
        if (OutAdded)
            *OutAdded = false;
        if (!GameState || !LevelName.IsValid() || !GameState->HasAdditionalPlaylistLevelsStreamed())
        {
            return false;
        }

        auto& StreamedLevels = GameState->AdditionalPlaylistLevelsStreamed;
        const UStruct* AdditionalLevelStruct = FAdditionalLevelStreamed::StaticStruct();
        if (!AdditionalLevelStruct)
        {
            auto& LegacyLevels = reinterpret_cast<TArray<FName>&>(StreamedLevels);
            if (!IsSaneReflectedArray(LegacyLevels.Data, LegacyLevels.Num(), LegacyLevels.Max(),
                    static_cast<int32>(sizeof(FName)), 256))
            {
                return false;
            }

            for (int32 Index = 0;
                 Index < LegacyLevels.Num(); ++Index)
            {
                if (LegacyLevels[Index] == LevelName)
                    return true;
            }

            FName MutableLevelName = LevelName;
            LegacyLevels.Add(MutableLevelName);
            if (OutAdded)
                *OutAdded = true;
            return true;
        }

        const int32 ElementSize = AdditionalLevelStruct->GetPropertiesSize();
        if (ElementSize <= 0 || ElementSize > 0x100 || !FAdditionalLevelStreamed::HasLevelName() ||
            !FAdditionalLevelStreamed::HasbIsServerOnly() || !IsSaneReflectedArray(
                StreamedLevels.Data, StreamedLevels.Num(), StreamedLevels.Max(), ElementSize, 256))
        {
            return false;
        }

        for (int32 Index = 0;
             Index < StreamedLevels.Num(); ++Index)
        {
            auto& Existing = StreamedLevels.Get(Index, ElementSize);
            if (Existing.LevelName == LevelName)
                return true;
        }

        void* Memory = FMemory::Malloc(ElementSize);
        if (!Memory)
            return false;
        memset(Memory, 0, ElementSize);

        auto NewLevel = static_cast<FAdditionalLevelStreamed*>(Memory);
        FName MutableLevelName = LevelName;
        NewLevel->LevelName = MutableLevelName;
        NewLevel->bIsServerOnly = bServerOnly;
        StreamedLevels.Add(*NewLevel, ElementSize);
        FMemory::Free(Memory);
        if (OutAdded)
            *OutAdded = true;
        return true;
    }

    bool MaintainManagedPlaylistLevels(AFortGameStateAthena* GameState,
        const UFortPlaylistAthena* Playlist, bool bForceRequest)
    {
        UWorld* World = UWorld::GetWorld();
        if (!World || !GameState || !Playlist)
            return false;

        auto ValidateSoftLevelArray = [](const TArray<TSoftObjectPtr<UWorld>>& Levels)
            {
                return IsSaneReflectedArray(Levels.Data, Levels.Num(), Levels.Max(),
                    static_cast<int32>(FSoftObjectPtr::Size()), 128);
            };

        const bool bHasClientLevels = Playlist->HasAdditionalLevels();
        const bool bHasServerLevels = Playlist->HasAdditionalLevelsServerOnly();
        if ((bHasClientLevels && !ValidateSoftLevelArray(Playlist->AdditionalLevels)) ||
            (bHasServerLevels && !ValidateSoftLevelArray(Playlist->AdditionalLevelsServerOnly)))
        {
            return false;
        }

        const int32 ClientLevelCount = bHasClientLevels ? Playlist->AdditionalLevels.Num() : 0;
        const int32 ServerLevelCount = bHasServerLevels ? Playlist->AdditionalLevelsServerOnly.Num()
                : 0;
        const int32 DeclaredLevelCount = ClientLevelCount + ServerLevelCount;
        if (DeclaredLevelCount == 0)
            return true;

        const TArray<FPlaylistStreamedLevelData>* Tracker = nullptr;
        int32 TrackerElementSize = 0;
        const bool bHasNativeTracker = GetInternalPlaylistStreamingTracker(
                GameState, &Tracker, &TrackerElementSize);

        const bool bNewPlaylist = GManagedPlaylistStreamingState.World != World ||
            GManagedPlaylistStreamingState.Playlist != Playlist;
        if (bNewPlaylist)
        {
            GManagedPlaylistStreamingState = {};
            GManagedPlaylistStreamingState.World = World;
            GManagedPlaylistStreamingState.Playlist = Playlist;
            GManagedPlaylistStreamingState.FirstObservedTimeMs = GetTickCount64();
        }

        const ULONGLONG CurrentTimeMs = GetTickCount64();
        const bool bAllowExternalFallback = std::fabs(VersionInfo.FortniteVersion - 27.11) < 0.001;
        const bool bFallbackGraceExpired = CurrentTimeMs >= GManagedPlaylistStreamingState
                    .FirstObservedTimeMs + 8000ULL;
        const bool bMayRequest = bAllowExternalFallback && bFallbackGraceExpired &&
            (bForceRequest || CurrentTimeMs >= GManagedPlaylistStreamingState.NextRetryTimeMs);
        if (!bHasNativeTracker && !GManagedPlaylistStreamingState.bLoggedInvalidTracker)
        {
            GManagedPlaylistStreamingState.bLoggedInvalidTracker = true;
            SDK::DbgLog("[PlaylistLevels] native tracker unavailable; "
                "%s\n", bAllowExternalFallback ? "waiting before isolated 27.11 fallback"
                    : "leaving playlist streaming to Fortnite");
        }
        bool bNeedsRetry = false;
        bool bAddedReplicatedLevel = false;
        bool bAllRequestsReady = true;
        int32 TrackerIndex = 0;

        auto MaintainLevel = [&](TSoftObjectPtr<UWorld>& Level, bool bServerOnly)
            {
                const size_t MappingIndex = static_cast<size_t>(TrackerIndex++);
                FName LevelName;
                if (!TryGetPlaylistLevelName(Level, LevelName))
                {
                    bAllRequestsReady = false;
                    bNeedsRetry = true;
                    return;
                }

                if (GManagedPlaylistStreamingState.LevelNamesByTrackerIndex.size() <= MappingIndex)
                {
                    GManagedPlaylistStreamingState
                        .LevelNamesByTrackerIndex.resize(MappingIndex + 1);
                    GManagedPlaylistStreamingState.StreamingObjectsByTrackerIndex.resize(
                            MappingIndex + 1, nullptr);
                }
                auto& TrackedLevelName = GManagedPlaylistStreamingState
                        .LevelNamesByTrackerIndex[MappingIndex];
                auto& ManagedStreamingLevel = GManagedPlaylistStreamingState
                        .StreamingObjectsByTrackerIndex[MappingIndex];
                if (!TrackedLevelName.IsValid() || TrackedLevelName != LevelName)
                {
                    TrackedLevelName = LevelName;
                    ManagedStreamingLevel = nullptr;
                }

                const UClass* StreamingClass = ULevelStreamingDynamic::StaticClass();
                if (ManagedStreamingLevel && (!StreamingClass ||
                     !IsSaneObject(ManagedStreamingLevel) ||
                     !ManagedStreamingLevel->IsA(StreamingClass)))
                {
                    ManagedStreamingLevel = nullptr;
                }

                ULevelStreamingDynamic* NativeStreamingLevel = nullptr;
                if (bHasNativeTracker && MappingIndex <static_cast<size_t>(Tracker->Num()))
                {
                    const auto& NativeEntry = Tracker->Get(static_cast<int32>(MappingIndex),
                            TrackerElementSize);
                    auto Candidate = NativeEntry.StreamingLevel;
                    if (Candidate && StreamingClass && IsSaneObject(Candidate) &&
                        Candidate->IsA(StreamingClass))
                    {
                        NativeStreamingLevel = Candidate;
                    }
                }

                auto StreamingLevel = NativeStreamingLevel ? NativeStreamingLevel
                    : ManagedStreamingLevel;
                if (!StreamingLevel && bMayRequest)
                {
                    if (!GManagedPlaylistStreamingState.bLoggedExternalFallback)
                    {
                        GManagedPlaylistStreamingState.bLoggedExternalFallback = true;
                        SDK::DbgLog("[PlaylistLevels] using isolated 27.11 "
                            "streaming fallback after native grace period\n");
                    }
                    bool bSuccess = false;
                    StreamingLevel = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(World,
                                Level, FVector(), FRotator(), &bSuccess, FString(), nullptr);
                    if (!bSuccess || !StreamingLevel || !IsSaneObject(StreamingLevel))
                    {
                        StreamingLevel = nullptr;
                        bNeedsRetry = true;
                        SDK::DbgLog("[PlaylistLevels] request failed: %s\n",
                            LevelName.ToString().c_str());
                    }
                    ManagedStreamingLevel = StreamingLevel;
                }

                if (!StreamingLevel)
                {
                    if (bAllowExternalFallback)
                    {
                        bAllRequestsReady = false;
                        bNeedsRetry = true;
                    }
                    return;
                }

                if (!NativeStreamingLevel)
                {
                    bool bAdded = false;
                    if (!EnsureReplicatedPlaylistLevel(GameState, LevelName, bServerOnly, &bAdded))
                    {
                        bAllRequestsReady = false;
                        bNeedsRetry = true;
                        return;
                    }
                    bAddedReplicatedLevel |= bAdded;
                }

                if (!StreamingLevel->HasLoadedLevel() ||
                    !IsSaneObject(StreamingLevel->LoadedLevel) ||
                    !StreamingLevel->LoadedLevel->HasbIsVisible() ||
                    !StreamingLevel->LoadedLevel->bIsVisible)
                {
                    bAllRequestsReady = false;
                }
            };

        if (bHasClientLevels)
        {
            for (int32 Index = 0;
                 Index < ClientLevelCount; ++Index)
            {
                auto& Level = Playlist->AdditionalLevels.Get(Index, FSoftObjectPtr::Size());
                MaintainLevel(Level, false);
            }
        }
        if (bHasServerLevels)
        {
            for (int32 Index = 0;
                 Index < ServerLevelCount; ++Index)
            {
                auto& Level = Playlist->AdditionalLevelsServerOnly.Get(Index,
                        FSoftObjectPtr::Size());
                MaintainLevel(Level, true);
            }
        }

        GManagedPlaylistStreamingState.LevelNamesByTrackerIndex.resize(
                static_cast<size_t>(DeclaredLevelCount));
        GManagedPlaylistStreamingState.StreamingObjectsByTrackerIndex.resize(
                static_cast<size_t>(DeclaredLevelCount));

        if (bAddedReplicatedLevel)
            GameState->ForceNetUpdate();
        if (bNeedsRetry && bMayRequest)
        {
            GManagedPlaylistStreamingState.NextRetryTimeMs = CurrentTimeMs + 1000ULL;
        }
        return bAllRequestsReady;
    }
}

void AFortGameMode::ReadyToStartMatch_(UObject* Context, FFrame& Stack, bool* Ret)
{
    Stack.IncrementCode();

    static bool _rtsmLogged = false;
    if (!_rtsmLogged) { _rtsmLogged = true; SDK::DbgLog("[GameMode] ReadyToStartMatch_ FIRST FIRE Context=%p\n", Context); }

    static auto FrontendMode = FindClass("FortGameModeFrontend");
    if (Context->IsA(FrontendMode))
    {
        *Ret = callOGWithRet(((AFortGameMode*)Context), Stack.GetCurrentNativeFunction(), ReadyToStartMatch);
        return;
    }
    auto GameMode = Context->Cast<AFortGameMode>();

    auto GameState = GameMode->GameState;
    if (!GameState)
    {
        *Ret = false;
        return;
    }
    auto World = UWorld::GetWorld();

    if (CustomSafeZoneRuntime::IsMatchRestartPreflightPending(World))
    {
        *Ret = false;
        return;
    }

    Calendar::TickSnow();

    TickSupplyDropSuppression();

    static bool setup = false;
    static bool bListenSucceeded = false;
    static TWeakObjectPtr<UWorld> SetupWorld;
    static ULONGLONG NextListenRetryTimeMs = 0;
    static ULONGLONG MovingZonePreflightPendingSinceMs = 0;
    if (SetupWorld.Get() != World)
    {
        SetupWorld = World ? TWeakObjectPtr<UWorld>(World) : TWeakObjectPtr<UWorld>{};
        setup = false;
        bListenSucceeded = false;
        NextListenRetryTimeMs = 0;
        MovingZonePreflightPendingSinceMs = 0;
    }

    auto InitializeListenDriver = [&](UNetDriver* NetDriver) -> bool
    {
        if (!World || !NetDriver)
            return false;

        auto NetDriverName = FName(L"GameNetDriver");
        if (VersionInfo.FortniteVersion >= 20)
        {
            NetDriver->NetServerMaxTickRate = static_cast<int32>(
                FConfiguration::GetClampedMaxTickRate());
        }
        NetDriver->NetDriverName = NetDriverName;
        NetDriver->World = World;

        if (VersionInfo.EngineVersion >= 5.3 && FConfiguration::bEnableIris)
        {
            *(bool*)(__int64(&NetDriver->ReplicationDriver) + 0x11) = true;
        }

        const int32 LevelCollectionCount = World->LevelCollections.Num();
        for (int32 Index = 0;
            Index < LevelCollectionCount && Index < 64;
            ++Index)
        {
            auto& LevelCollection = World->LevelCollections.Get(Index, FLevelCollection::Size());
            LevelCollection.NetDriver = NetDriver;
        }

        auto InitListen = (bool (*)(UNetDriver*, UWorld*, FURL*, bool, FString&))
                FindInitListen();
        auto SetWorld = (void (*)(UNetDriver*, UWorld*))FindSetWorld();
        if (!InitListen || !SetWorld)
            return false;

        size_t URLSize = FURL::Size();
        if (URLSize == 0 || URLSize > 0x1000)
            return false;
        auto URL = (FURL*)malloc(URLSize);
        if (!URL)
            return false;
        memset((PBYTE)URL, 0, URLSize);
        URL->Port = FConfiguration::Port.load(std::memory_order_relaxed);

        SDK::DbgLog("[GameMode] Listen: InitListen=%p SetWorld=%p Port=%d\n", (void*)InitListen,
            (void*)SetWorld, FConfiguration::Port.load(std::memory_order_relaxed));
        SetWorld(NetDriver, World);
        FString Err;
        const bool bInitialized = InitListen(NetDriver, World, URL, false, Err);
        free(URL);
        if (bInitialized)
            SetWorld(NetDriver, World);
        return bInitialized;
    };

    const ULONGLONG CurrentListenTimeMs = GetTickCount64();
    if (setup && !bListenSucceeded && World)
    {
        if (CurrentListenTimeMs >= NextListenRetryTimeMs)
        {
            if (World->NetDriver)
            {
                bListenSucceeded = InitializeListenDriver(
                    static_cast<UNetDriver*>(World->NetDriver));
            }
            else
            {
                setup = false;
            }
            NextListenRetryTimeMs = CurrentListenTimeMs + 2000ULL;
            SDK::DbgLog("[GameMode] Listen retry returned %d recreate=%d\n", (int)bListenSucceeded,
                (int)!setup);
        }
    }

    // Do not use WarmupRequiredPlayerCount as a setup sentinel: newer builds natively initialize it to one.
    if (!setup && CurrentListenTimeMs >= NextListenRetryTimeMs)
    {
        if (!FConfiguration::bReadyToStart.load(std::memory_order_acquire))
        {
            *Ret = false;
            return;
        }
        if (CustomSafeZoneRuntime::IsMovingModeRequested())
        {
            auto AthenaGameState = GameState && GameState->IsA(AFortGameStateAthena::StaticClass())
                ? (AFortGameStateAthena*)GameState : nullptr;
            auto MapInfo = AthenaGameState && AthenaGameState->HasMapInfo()
                    ? AthenaGameState->MapInfo : nullptr;
            if (MovingZonePreflightPendingSinceMs == 0)
            {
                MovingZonePreflightPendingSinceMs = CurrentListenTimeMs;
            }
            const bool bPreflightTimedOut = MovingZonePreflightPendingSinceMs != 0 &&
                CurrentListenTimeMs - MovingZonePreflightPendingSinceMs >= 15000ULL;
            const int32 PhaseCapacity = MapInfo
                ? AFortGameMode::ResolveMovingSafeZonePreflightCapacity(GameMode, MapInfo) : 0;
            const auto Preflight = CustomSafeZoneRuntime::PreflightForServerStart(
                    World, GameMode, MapInfo, PhaseCapacity, bPreflightTimedOut);
            if (Preflight == ECustomSafeZonePreflightResult::Pending)
            {
                *Ret = false;
                return;
            }
            if (Preflight == ECustomSafeZonePreflightResult::Invalid)
            {
                *Ret = false;
                return;
            }
            MovingZonePreflightPendingSinceMs = 0;
        }
        else
        {
            MovingZonePreflightPendingSinceMs = 0;
        }

        setup = true;

        {
            SDK::DbgLog("[GameMode] ReadyToStart Listen: ENTER setup=%d\n", (int)setup);
            auto Engine = UEngine::GetEngine();
            auto NetDriverName = FName(L"GameNetDriver");

            if (!World || !Engine)
            {
                setup = false;
                NextListenRetryTimeMs = CurrentListenTimeMs + 2000ULL;
                *Ret = false;
                return;
            }

            if (GameMode->HasbEnableReplicationGraph())
                GameMode->bEnableReplicationGraph = true;

            UNetDriver* NetDriver = nullptr;
            if (VersionInfo.FortniteVersion >= 16.00)
            {
                auto GetWorldContext = (void* (*)(UEngine*, UWorld*))FindGetWorldContext();
                auto CreateNetDriver = (UNetDriver * (*)(UEngine*, void*, FName, int))
                        FindCreateNetDriverWorldContext();
                SDK::DbgLog("[GameMode] Listen: GetWorldContext=%p CreateNetDriver=%p\n",
                    (void*)GetWorldContext, (void*)CreateNetDriver);
                void* WorldCtx = GetWorldContext ? GetWorldContext(Engine, World) : nullptr;
                if (WorldCtx && CreateNetDriver)
                {
                    World->NetDriver = NetDriver = CreateNetDriver(
                            Engine, WorldCtx, NetDriverName, 0);
                }
                SDK::DbgLog("[GameMode] Listen: WorldCtx=%p NetDriver=%p\n", WorldCtx, (void*)NetDriver);
            }
            else
            {
                auto CreateNetDriver = (UNetDriver * (*)(UEngine*, UWorld*, FName))
                        FindCreateNetDriver();
                if (CreateNetDriver)
                {
                    World->NetDriver = NetDriver = CreateNetDriver(Engine, World, NetDriverName);
                }
            }
            if (!NetDriver)
            {
                SDK::DbgLog("[GameMode] Listen: NetDriver NULL, abort\n");
                setup = false;
                NextListenRetryTimeMs = CurrentListenTimeMs + 2000ULL;
                *Ret = false;
                return;
            }
            bListenSucceeded = InitializeListenDriver(NetDriver);
            SDK::DbgLog("[GameMode] Listen: InitListen returned %d\n", (int)bListenSucceeded);
            if (!bListenSucceeded)
            {
                printf("Failed to listen!");
                NextListenRetryTimeMs = GetTickCount64() + 2000ULL;
            }

            if (!FConfiguration::bReadyToStart)
            {
                while (!FConfiguration::bReadyToStart)
                {
                    Sleep(100);
                }
            }
        }

        if (GameMode->HasWarmupRequiredPlayerCount())
            GameMode->WarmupRequiredPlayerCount = 1;

        if (VersionInfo.FortniteVersion > 4.0 )
            SetupPlaylist(GameMode, GameState);

        auto Playlist = FindObject<UFortPlaylistAthena>(FConfiguration::Playlist);

        if (!Playlist)
            Playlist = FindObject<UFortPlaylistAthena>(L"/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");

        bool bHeistPlaylist = false;
        bool bNative1040LTMPlaylist = false;
        bool bManagedPlaylistStreamingSetup = false;
        if (Playlist)
        {
            auto AdditionalPlaylistLevelsStreamed__Off = GameState->GetOffset("AdditionalPlaylistLevelsStreamed");
            auto AdditionalLevelStruct = FAdditionalLevelStreamed::StaticStruct();

            bHeistPlaylist = FFortAthenaHeistCompatibility::IsHeistPlaylist(Playlist);
            bNative1040LTMPlaylist = FFortAthenaNativeLTMCompatibility::IsTargetPlaylist(Playlist);
            if (bNative1040LTMPlaylist)
            {
                // Here AdditionalLevels is directly a TArray<FName>; the generic branch subtracts 0x10 and would free unrelated memory.
            }
            else if (bHeistPlaylist)
            {
                if (!FFortAthenaHeistCompatibility::LoadAdditionalPlaylistLevels(
                            GameState, Playlist))
                {
                    GameState->OnRep_AdditionalPlaylistLevelsStreamed();
                }
            }
            else if (FConfiguration::IsKnownS27CustomMapPlaylist())
            {
                auto StreamCustomMapLevel = [&](TSoftObjectPtr<UWorld>& Level, bool bServerOnly)
                    {
                        FName LevelName;
                        if (!TryGetPlaylistLevelName(Level, LevelName))
                        {
                            SDK::DbgLog("[PlaylistLevels] custom map level has no "
                                "resolvable name; skipped\n");
                            return;
                        }

                        bool Success = false;
                        ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(UWorld::GetWorld(),
                            Level, FVector(), FRotator(), &Success, FString(), nullptr);

                        if (!AdditionalLevelStruct)
                        {
                            GetFromOffset<TArray<FName>>(GameState,
                                AdditionalPlaylistLevelsStreamed__Off).Add(LevelName);
                            return;
                        }

                        auto level = (FAdditionalLevelStreamed*)malloc(
                            FAdditionalLevelStreamed::Size());
                        memset((PBYTE)level, 0, FAdditionalLevelStreamed::Size());
                        level->bIsServerOnly = bServerOnly;
                        level->LevelName = LevelName;
                        if (Success)
                            GameState->AdditionalPlaylistLevelsStreamed.Add(*level,
                                FAdditionalLevelStreamed::Size());
                        free(level);
                    };

                if (Playlist->HasAdditionalLevels())
                {
                    for (auto& Level : Playlist->AdditionalLevels)
                        StreamCustomMapLevel(Level, false);
                }

                if (Playlist->HasAdditionalLevelsServerOnly())
                {
                    for (auto& Level : Playlist->AdditionalLevelsServerOnly)
                        StreamCustomMapLevel(Level, true);
                }
            }
            else if (AdditionalPlaylistLevelsStreamed__Off != -1)
            {
                if (VersionInfo.EngineVersion < 4.24)
                {
                    TArray<FPlaylistStreamedLevelData>& AdditionalPlaylistLevels
                        = *(TArray<FPlaylistStreamedLevelData>*)(__int64(GameState) + AdditionalPlaylistLevelsStreamed__Off - 0x10);

                    AdditionalPlaylistLevels.Free();

                    if (Playlist->HasAdditionalLevels())
                    {
                        for (auto& Level : Playlist->AdditionalLevels)
                        {
                            bool Success = false;
                            if (AdditionalLevelStruct)
                            {
                                auto level = (FAdditionalLevelStreamed*)malloc(FAdditionalLevelStreamed::Size());
                                memset((PBYTE)level, 0, FAdditionalLevelStreamed::Size());
                                level->bIsServerOnly = false;
                                level->LevelName = Level.ObjectID.AssetPathName;
                                if (Success)
                                    GameState->AdditionalPlaylistLevelsStreamed.Add(*level, FAdditionalLevelStreamed::Size());
                                free(level);
                            }
                            else
                                GetFromOffset<TArray<FName>>(GameState, AdditionalPlaylistLevelsStreamed__Off).Add(Level.ObjectID.AssetPathName);
                        }
                    }

                    if (Playlist->HasAdditionalLevelsServerOnly())
                    {
                        for (auto& Level : Playlist->AdditionalLevelsServerOnly)
                        {
                            bool Success = false;
                            if (AdditionalLevelStruct)
                            {
                                auto level = (FAdditionalLevelStreamed*)malloc(FAdditionalLevelStreamed::Size());
                                memset((PBYTE)level, 0, FAdditionalLevelStreamed::Size());
                                level->bIsServerOnly = true;
                                level->LevelName = Level.ObjectID.AssetPathName;
                                if (Success)
                                    GameState->AdditionalPlaylistLevelsStreamed.Add(*level, FAdditionalLevelStreamed::Size());
                                free(level);
                            }
                            else
                                GetFromOffset<TArray<FName>>(GameState, AdditionalPlaylistLevelsStreamed__Off).Add(Level.ObjectID.AssetPathName);
                        }
                    }
                }
                else
                {
                    bManagedPlaylistStreamingSetup = true;
                }
            }
        }

        if (!FConfiguration::IsKnownS27CustomMapPlaylist() && !bHeistPlaylist &&
            !bManagedPlaylistStreamingSetup)
            GameState->OnRep_AdditionalPlaylistLevelsStreamed();

        // misc C1 poi things
        if (VersionInfo.FortniteVersion >= 6 && VersionInfo.FortniteVersion < 7)
        {
            if (VersionInfo.FortniteVersion > 6.10)
                ShowFoundation(VersionInfo.FortniteVersion <= 6.21 ? FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Lake1") : FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Lake2"));
            else
                ShowFoundation(FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_StreamingTest12"));

            ShowFoundation(VersionInfo.FortniteVersion <= 6.10 ? FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_StreamingTest13") : FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_FloatingIsland"));

            auto IslandScripting = TUObjectArray::FindFirstObject("BP_IslandScripting_C");
            if (IslandScripting)
            {
                auto UpdateMapOffset = IslandScripting->GetOffset("UpdateMap");
                if (UpdateMapOffset != -1)
                {
                    *(bool*)(__int64(IslandScripting) + UpdateMapOffset) = true;
                    IslandScripting->ProcessEvent(IslandScripting->GetFunction("OnRep_UpdateMap"), nullptr);
                }
            }
        }
        else if (VersionInfo.FortniteVersion >= 7 && VersionInfo.FortniteVersion < 8)
        {
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_POI_25x36"));
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.ShopsNew"));
        }
        else if (VersionInfo.FortniteVersion >= 8 && VersionInfo.FortniteVersion < 10)
            ShowFoundation(FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_POI_50x53_Volcano"));
        else if (VersionInfo.FortniteVersion >= 10.20 && VersionInfo.FortniteVersion < 11)
            ShowFoundation(FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.LF_Athena_POI_50x53_Volcano"));

        if (VersionInfo.FortniteVersion >= 7 && VersionInfo.FortniteVersion <= 10)
            ShowFoundation(FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.SLAB_2"));
        else if (VersionInfo.EngineVersion == 4.23) // rest of S10
            ShowFoundation(FindObject<ABuildingFoundation>(L"/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.SLAB_4"));

        bool bEvent = false;
        if (Playlist && Playlist->HasGameplayTagContainer())
        {
            for (int i = 0; i < Playlist->GameplayTagContainer.GameplayTags.Num(); i++)
            {
                auto& PlaylistTag = Playlist->GameplayTagContainer.GameplayTags.Get(i, FGameplayTag::Size());

                const auto PlaylistTagName = PlaylistTag.TagName.ToString();
                if (PlaylistTagName == "Athena.Playlist.SpecialEvent" ||
                    PlaylistTagName == "Athena.Playlist.Concert")
                {
                    bEvent = true;
                    if (VersionInfo.FortniteVersion == 7.30)
                        ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.PleasentParkFestivus"));

                    break;
                }
            }
        }

        if (VersionInfo.FortniteVersion == 12.41)
        {
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.LF_Athena_POI_19x19_2"));
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head6_18"));
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head5_14"));
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head3_8"));
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head_2"));
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations.PersistentLevel.BP_Jerky_Head4_11"));
        }

        if (VersionInfo.FortniteVersion == 7.30 && !bEvent)
            ShowFoundation(FindObject<ABuildingFoundation>("/Game/Athena/Maps/Athena_POI_Foundations.Athena_POI_Foundations.PersistentLevel.PleasentParkDefault"));

        if (VersionInfo.FortniteVersion == 17.50)
        {
        }

        if (VersionInfo.EngineVersion >= 4.27 && std::floor(VersionInfo.FortniteVersion) != 20) // on 20 it does some weird stuff
        {
            auto MeshNetworkSubsystem = TUObjectArray::FindFirstObject("MeshNetworkSubsystem");

            if (MeshNetworkSubsystem)
                *(uint8_t*)(__int64(MeshNetworkSubsystem) + MeshNetworkSubsystem->GetOffset("NodeType")) = 2;
        }

        if (std::floor(VersionInfo.FortniteVersion) == 10)
        {
            int GeyserAmount = 1;

            auto GeyserClass = FindObject<UClass>(UEAllocatedWString(L"/Game/Athena/Environments/Blueprints/DudeBro/BGA_DudeBro_Mini.BGA_DudeBro_Mini_C"));

            if (!GeyserClass)
                return;

            std::vector<FVector> GeyserLocations =
            {
                FVector(89883.523438, 2428.856934, 1721.958008),   // 1: Lazy lagoon mountain
                FVector(61597.550781, 16848.650391, -0.744186),   // 2: Volcano 1
                FVector(58946.187500, 24417.082031, 1928.725952),  // 3: Volcano 2
                FVector(58226.332031, 35153.121094, 2737.305664),  // 4: Volcano 4
                FVector(99996.023438, 36478.667969, 9136.631836),  // 5: Infront of volcano hill
                FVector(72324.421875, 46690.652344, 9223.631836),  // 6: Zipline hill
                FVector(48260.160156, 48935.687500, 3387.915283),  // 7: Left of s7 mountain
                FVector(35108.128906, 63084.425781, 1170.028320),  // 8: Trailer park
                FVector(-790.447754, 68462.484375, 3304.623535),   // 9: Desert race track mountain
                FVector(593.079712, 51143.253906, 2322.515381),    // 10: Desert house + gas station
                FVector(68796.078125, -5714.037598, 1946.025513),  // 11: Lazy lagoon shack 1
                FVector(74499.101562, -1986.378906, 1325.798218),  // 12: Lazy lagoon shack 2
                FVector(56631.031250, -9915.774414, 513.797668),   // 13: Dusty depot
                FVector(75186.226562, 78506.148438, 2416.323242),  // 14: Middle left edge field
                FVector(102538.367188, 78399.929688, 2883.602539), // 15: Face mountain
                FVector(114640.531250, 62411.414062, 1057.379883), // 16: Infront of sunny steps
                FVector(121277.882812, 43351.671875, 2909.387695), // 17: Between and below zip
                FVector(94820.890625, 24539.779297, 8486.580078),  // 18: Top left of volcano
                FVector(80984.421875, 22242.648438, 9638.948242),  // 19: Left of volcano
                FVector(124880.695312, 17783.384766, 429.139496),  // 20: Brown/orange lake 1
                FVector(122058.492188, 22701.984375, 407.454712),  // 21: Brown/orange lake 2
                FVector(113105.117188, 24883.089844, 1560.164185), // 22: Brown/orange lake 3
                FVector(110117.648438, 19830.042969, 1570.611206), // 23: Brown/orange lake 4
                FVector(119679.210938, 11784.166016, -251.755707), // 24: Brown/orange lake 5
                FVector(119306.156250, 16606.320312, 403.438782),  // 25: Brown/orange lake 6
                FVector(106046.093750, 24800.246094, 4615.074707)  // 26: Brown/orange lake 7
            };

            for (size_t i = 0; i < GeyserLocations.size(); i++)
            {
                FVector AdjustedLocation = GeyserLocations[i];

                AdjustedLocation.Z -= 150.0f;

                FTransform SpawnTransform;
                SpawnTransform.Translation = AdjustedLocation;
                SpawnTransform.GetScale3D() = FVector(1, 1, 1);

                auto SpawnedActor = UWorld::GetWorld()->SpawnActor<AActor>(GeyserClass, SpawnTransform);

                if (SpawnedActor)
                {
                    SpawnedActor->ForceNetUpdate();
                    printf("Spawned Geyser %zu at location %zu\n", i + 1, i);
                }
            }
        }

        if (!GameMode->AIDirector)
        {
            auto AIDirectorClass = GameMode->HasWarmupRequiredPlayerCount() ? FindClass("AthenaAIDirector") : FindObject<UClass>("/Game/AIDirector/AIDirector_Fortnite.AIDirector_Fortnite_C");
            if (!AIDirectorClass)
                AIDirectorClass = FindClass("FortAIDirector");

            GameMode->AIDirector = UWorld::SpawnActor(AIDirectorClass, FVector{}, GameMode);
            if (GameMode->AIDirector)
                GameMode->AIDirector->Call(GameMode->AIDirector->GetFunction("Activate"));
        }

        if (GameMode->HasServerBotManager())
        {
            if (auto BotManager = (UFortServerBotManagerAthena*)UGameplayStatics::SpawnObject(UFortServerBotManagerAthena::StaticClass(), GameMode))
            {
                GameMode->ServerBotManager = BotManager;
                BotManager->CachedGameState = GameState;
                BotManager->CachedGameMode = GameMode;
            }
            else
            {
                printf("BotManager is nullptr!\n");
            }
        }

        if (!GameMode->AIGoalManager)
        {
            auto GoalManagerClass = GameMode->HasWarmupRequiredPlayerCount() ? FindClass("FortAIGoalManager") : FindObject<UClass>("/Game/AI/GoalSelection/AIGoalManager.AIGoalManager_C");
            GameMode->AIGoalManager = UWorld::SpawnActor(GoalManagerClass, FVector{}, GameMode);
        }

        if (GameMode->HasSpawningPolicyManager() && !GameMode->SpawningPolicyManager)
        {
            auto SpawningPolicyManager = UWorld::SpawnActor<AFortAthenaSpawningPolicyManager>(
                AFortAthenaSpawningPolicyManager::StaticClass(), {});
            if (SpawningPolicyManager)
            {
                GameMode->SpawningPolicyManager = SpawningPolicyManager;
                SpawningPolicyManager->GameStateAthena = GameState;
                SpawningPolicyManager->GameModeAthena = GameMode;
            }
        }

        auto MissionManagerClass = GameMode->HasWarmupRequiredPlayerCount() ? nullptr : FindObject<UClass>("/Game/Blueprints/MissionManager.MissionManager_C");

        if (MissionManagerClass)
        {
            GameState->MissionManager = UWorld::SpawnActor(MissionManagerClass, FVector{}, GameState);
            GameState->OnRep_MissionManager();

            auto MissionInfo = FindObject<UFortMissionInfo>(L"/Game/Missions/Primary/EvacuateTheSurvivors/EvacuteTheSurvivors.EvacuteTheSurvivors");

            if (!MissionInfo)
                MissionInfo = FindObject<UFortMissionInfo>(L"/SaveTheWorld/Missions/Primary/EvacuateTheSurvivors/EvacuteTheSurvivors.EvacuteTheSurvivors");

            if (MissionInfo)
            {
                MissionInfo->bStartPlayingOnLoad = true;
                // startplayingmission

                UFortMissionLibrary::LoadMission(UWorld::GetWorld(), MissionInfo);
            }
            // we need to spawn bluglo manager too?
        }

        *Ret = false;
        return;
    }

    if (!GameMode->bWorldIsReady)
    {
        static auto WarmupStartClass = FindClass("PlayerStart");
        TArray<AActor*> Starts;
        Utils::GetAll(WarmupStartClass, Starts);
        auto StartsNum = Starts.Num();
        Starts.Free();

        if (StartsNum == 0 || !Misc::bHookedAll)
        {
            *Ret = false;
            return;
        }

        TArray<AFortAthenaMapInfo*> AllMapInfos;
        Utils::GetAll<AFortAthenaMapInfo>(AllMapInfos);

        // A missing reflected property is offset -1, so HasMapInfo() has to guard the read.
        const bool bMapInfoPending =
            AllMapInfos.Num() > 0 && GameState->HasMapInfo() && !GameState->MapInfo;
        AllMapInfos.Free();
        if (bMapInfoPending)
        {
            *Ret = false;
            return;
        }

        if (const auto Native1040Playlist = GetPublishedPlaylist(GameState);
            FFortAthenaNativeLTMCompatibility::IsTargetPlaylist(Native1040Playlist) &&
            !PublishNative1040Playlist(GameState, Native1040Playlist))
        {
            *Ret = false;
            return;
        }

        if ((VersionInfo.FortniteVersion >= 3.5 && VersionInfo.FortniteVersion <= 4.0))
            SetupPlaylist(GameMode, GameState);

        if (VersionInfo.FortniteVersion >= 25.20 && GameState->HasMapInfo() && GameState->MapInfo)
        {
            auto GamePhaseLogic = UFortGameStateComponent_BattleRoyaleGamePhaseLogic::Get(GameState);

            if (GamePhaseLogic)
            {
                auto InitializeFlightPath = (void(*)(AFortAthenaMapInfo*, AFortGameStateAthena*,
                    UFortGameStateComponent_BattleRoyaleGamePhaseLogic*, bool, double, float,
                    float)) FindInitializeFlightPath();
                if (InitializeFlightPath)
                    InitializeFlightPath(GameState->MapInfo, GameState, GamePhaseLogic, false, 0.f,
                        0.f, 360.f);
                UFortGameStateComponent_BattleRoyaleGamePhaseLogic::GenerateStormCircles(GameState->MapInfo);
            }
        }

        UFortGameStateComponent_BattleRoyaleGamePhaseLogic::bEnableZones = true;

        const auto Playlist = VersionInfo.FortniteVersion >= 3.5 &&
            GameMode->HasWarmupRequiredPlayerCount() ? ResolveActivePlaylist(GameState) : nullptr;

        if (Playlist && Playlist->HasbSkipWarmup())
            UFortGameStateComponent_BattleRoyaleGamePhaseLogic::bSkipWarmup = Playlist->bSkipWarmup;
        if (Playlist && Playlist->HasbSkipAircraft())
            UFortGameStateComponent_BattleRoyaleGamePhaseLogic::bSkipAircraft = Playlist->bSkipAircraft;

        if (Playlist && Playlist->HasGameplayTagContainer())
        {
            for (int i = 0; i < Playlist->GameplayTagContainer.GameplayTags.Num(); i++)
            {
                auto& PlaylistTag = Playlist->GameplayTagContainer.GameplayTags.Get(i, FGameplayTag::Size());

                const auto PlaylistTagName = PlaylistTag.TagName.ToString();
                if (PlaylistTagName == "Athena.Playlist.SpecialEvent" ||
                    PlaylistTagName == "Athena.Playlist.Concert")
                {
                    for (auto& Event : Events::EventsArray)
                    {
                        if (Event.EventVersion != VersionInfo.FortniteVersion)
                            continue;

                        Events::PrepareEventContent();

                        UFortGameStateComponent_BattleRoyaleGamePhaseLogic::bEnableZones = false;
                        SDK::DbgLog(
                            "[Events] preserving native safe-zone locations count=%d FN=%.2f\n",
                            GameMode->HasSafeZoneLocations() ? GameMode->SafeZoneLocations.Num()
                                : -1, VersionInfo.FortniteVersion);
                        break;
                    }

                    break;
                }
            }
        }

        auto AbilitySet = VersionInfo.FortniteVersion > 8.30 ? FindObject<UFortAbilitySet>(L"/Game/Abilities/Player/Generic/Traits/DefaultPlayer/GAS_AthenaPlayer.GAS_AthenaPlayer") : FindObject<UFortAbilitySet>(L"/Game/Abilities/Player/Generic/Traits/DefaultPlayer/GAS_DefaultPlayer.GAS_DefaultPlayer");
        AbilitySet->AddToRoot();
        AbilitySets.Add(AbilitySet);

        if (VersionInfo.FortniteVersion >= 20)
        {
            auto TacticalSprintAbility = FindObject<UFortAbilitySet>(L"/TacticalSprintGame/Gameplay/AS_TacticalSprint.AS_TacticalSprint");

            if (!TacticalSprintAbility)
                TacticalSprintAbility = FindObject<UFortAbilitySet>(L"/TacticalSprint/Gameplay/AS_TacticalSprint.AS_TacticalSprint");
            AFortGameMode::TacticalSprintAbilitySet = TacticalSprintAbility;
            if (TacticalSprintAbility)
            {
                TacticalSprintAbility->AddToRoot();
                AbilitySets.Add(TacticalSprintAbility);
            }

            auto AscenderAbility = FindObject<UFortAbilitySet>(L"/Ascender/Gameplay/Ascender/AS_Ascender.AS_Ascender");
            AscenderAbility->AddToRoot();
            AbilitySets.Add(AscenderAbility);

            auto DoorBashAbility = FindObject<UFortAbilitySet>(L"/DoorBashContent/Gameplay/AS_DoorBash.AS_DoorBash");
            DoorBashAbility->AddToRoot();
            AbilitySets.Add(DoorBashAbility);

            auto HillScrambleAbility = FindObject<UFortAbilitySet>(L"/HillScramble/Gameplay/AS_HillScramble.AS_HillScramble");
            HillScrambleAbility->AddToRoot();
            AbilitySets.Add(HillScrambleAbility);

            auto SlideImpulseAbility = FindObject<UFortAbilitySet>(L"/SlideImpulse/Gameplay/AS_SlideImpulse.AS_SlideImpulse");
            SlideImpulseAbility->AddToRoot();
            AbilitySets.Add(SlideImpulseAbility);

            if (std::floor(VersionInfo.FortniteVersion) == 21)
            {
                auto RealitySaplingAbility = FindObject<UFortAbilitySet>(L"/RealitySeedGameplay/Environment/Foliage/GAS_Athena_RealitySapling.GAS_Athena_RealitySapling");
                AbilitySets.Add(RealitySaplingAbility);
            }
        }

        for (auto& Set : AbilitySets)
            if (Set)
                Set->AddToRoot();

        if (Playlist && Playlist->HasModifierList())
            for (int i = 0; i < Playlist->ModifierList.Num(); i++)
            {
                auto Modifier = Playlist->ModifierList.Get(i, FSoftObjectPtr::Size()).Get();

                if (!Modifier)
                    continue;

                for (int j = 0; j < Modifier->PersistentAbilitySets.Num(); j++)
                {
                    auto& DeliveryInfo = Modifier->PersistentAbilitySets.Get(j, FFortAbilitySetDeliveryInfo::Size());

                    if (!DeliveryInfo.DeliveryRequirements.bApplyToPlayerPawns)
                        continue;

                    for (int k = 0; k < DeliveryInfo.AbilitySets.Num(); k++)
                    {
                        auto AbilitySet = DeliveryInfo.AbilitySets.Get(k, FSoftObjectPtr::Size()).Get();

                        AbilitySets.Add(AbilitySet);
                    }
                }
            }

        if (VersionInfo.EngineVersion >= 4.27)
        {
            if (GameState->HasDefaultParachuteDeployTraceForGroundDistance())
                GameState->DefaultParachuteDeployTraceForGroundDistance = 10000;
        }

        if (VersionInfo.FortniteVersion >= 27)
        {
            // fix grind rails
            auto GameData = FindObject<UCurveTable>("/GrindRail/DataTables/GrindRailGameData.GrindRailGameData");

            if (GameData)
            {
                static FName UseGrindingMME = FName(L"Default.GrindRails.UseGrindingMME");

                for (const auto& [RowName, RowPtr] : GameData->RowMap)
                {
                    if (RowName != UseGrindingMME)
                        continue;

                    FSimpleCurve* Row = (FSimpleCurve*)RowPtr;

                    if (!Row)
                        continue;

                    for (int i = 0; i < Row->Keys.Num(); i++)
                    {
                        auto& Key = Row->Keys.Get(i, FSimpleCurveKey::Size());

                        Key.Value = 0.f;
                    }
                }
            }
        }

        if (GameState->HasMapInfo() && GameState->MapInfo)
        {
            if (VersionInfo.FortniteVersion >= 3.4)
            {
                GameData = Playlist ? Playlist->GameData : nullptr;

                if (!GameData)
                {
                    if (GameState->HasAthenaGameDataTable())
                        GameData = GameState->AthenaGameDataTable;
                }

                if (!GameData)
                    GameData = FindObject<UCurveTable>(L"/Game/Athena/Balance/DataTables/AthenaGameData.AthenaGameData");

                for (int i = 0; i < 6; i++)
                {
                    float Weight;
                    UDataTableFunctionLibrary::EvaluateCurveTableRow(
                        GameState->MapInfo->VendingMachineRarityCount.Curve.CurveTable,
                        GameState->MapInfo->VendingMachineRarityCount.Curve.RowName, (float)i,
                        nullptr, &Weight, FString());

                    WeightMap[i] = Weight;
                    Sum += Weight;
                }

                UDataTableFunctionLibrary::EvaluateCurveTableRow(
                    GameState->MapInfo->VendingMachineRarityCount.Curve.CurveTable,
                    GameState->MapInfo->VendingMachineRarityCount.Curve.RowName, 0.f, nullptr,
                    &Weight, FString());

                TotalWeight = std::accumulate(WeightMap.begin(), WeightMap.end(), 0.0f, [&](float acc, const std::pair<int, float>& p)
                    { return acc + p.second; });
            }

            if (VersionInfo.FortniteVersion >= 3.3 && VersionInfo.FortniteVersion < 17 &&
                GameState->MapInfo->LlamaClass)
            {
                auto PickSupplyDropLocation = (FVector * (*)(AFortAthenaMapInfo*, FVector*,
                    FVector*, float, bool, float, float)) FindPickSupplyDropLocation();

                if (PickSupplyDropLocation)
                {
                    FFortSafeZoneDefinition& SafeZoneDefinition = GameState->MapInfo->SafeZoneDefinition;

                    auto LlamaMin = GameState->MapInfo->LlamaQuantityMin.Evaluate();
                    auto LlamaMax = GameState->MapInfo->LlamaQuantityMax.Evaluate();
                    auto LlamaCount = UKismetMathLibrary::RandomIntegerInRange((int)LlamaMin, (int)LlamaMax);
                    auto Radius = GameState->MapInfo->HasSafeZoneDefinition() ? SafeZoneDefinition.Radius.Evaluate(0) : 0;

                    if (Radius == 0)
                        Radius = 120000;
                    auto Center = GameState->MapInfo->GetMapCenter();
                    Center.Z = 10000;

                    for (int i = 0; i < LlamaCount; i++)
                    {
                        FVector Loc(0, 0, 0);
                        PickSupplyDropLocation(GameState->MapInfo, &Loc, &Center, Radius, 0, -1, -1);

                        if (Loc.X != 0 || Loc.Y != 0 || Loc.Z != 0)
                        {
                            FRotator Rot{};
                            Rot.Yaw = (float)rand() * 0.010986663f;

                            auto NewLlama = UWorld::SpawnActorUnfinished(
                                GameState->MapInfo->LlamaClass, Loc, Rot);

                            static auto FindGroundLocationAt = NewLlama->GetFunction("FindGroundLocationAt");
                            auto GroundLoc = NewLlama->Call<FVector>(FindGroundLocationAt, Loc);

                            UWorld::FinishSpawnActor(NewLlama, GroundLoc, Rot);
                        }
                    }
                }
            }
        }

        GameMode->DefaultPawnClass = FindObject<UClass>(L"/Game/Athena/PlayerPawn_Athena.PlayerPawn_Athena_C");

        if (VersionInfo.EngineVersion == 4.16 && VersionInfo.FortniteVersion < 1.9)
        {
            auto sRef = Memcury::Scanner::FindStringRef(L"CollectGarbageInternal() is flushing async loading").Get();
            uint64_t CollectGarbage = 0;

            if (sRef)
            {
                for (int i = 0; i < 1000; i++)
                {
                    auto Ptr = (uint8_t*)(sRef - i);

                    if (*Ptr == 0x48 && *(Ptr + 1) == 0x89 && *(Ptr + 2) == 0x5C)
                    {
                        CollectGarbage = uint64_t(Ptr);
                        break;
                    }
                    else if (*Ptr == 0x40 && *(Ptr + 1) == 0x55)
                    {
                        CollectGarbage = uint64_t(Ptr);
                        break;
                    }
                    else if (*Ptr == 0x48 && *(Ptr + 1) == 0x8B && *(Ptr + 2) == 0xC4)
                    {
                        CollectGarbage = uint64_t(Ptr);
                        break;
                    }
                }

                Utils::Patch<uint8_t>(CollectGarbage, 0xC3);
            }
        }
        else if (VersionInfo.EngineVersion <= 4.20)
        {
            auto pattern = VersionInfo.FortniteVersion > 3.2 ? Memcury::Scanner::FindPattern("E8 ? ? ? ? EB 26 40 38 3D ? ? ? ?") : Memcury::Scanner::FindPattern("E8 ? ? ? ? F0 FF 0D ? ? ? ? 0F B6 C3");

            if (pattern.IsValid())
                Utils::Patch<uint8_t>(pattern.RelativeOffset(1).Get(), 0xC3);
        }

        if (GameState->HasAllPlayerBuildableClassesIndexLookup())
            for (auto& [Class, Handle] : GameState->AllPlayerBuildableClassesIndexLookup)
                AFortGameStateAthena::BuildingClassMap[Handle] = Class;

        if (FConfiguration::bAutoDump)
        {
            std::stringstream ss;

            ss << "Generated by Erbium (https://github.com/plooshi/Erbium)\n";
            char version[6];

            sprintf_s(version,
                VersionInfo.FortniteVersion >= 5.00 || VersionInfo.FortniteVersion < 1.2 ? "%.2f" : "%.1f",
                VersionInfo.FortniteVersion);
            ss << "Fortnite Version: " << version << "\n\n";

            auto RarityEnum = EFortRarity::StaticEnum();
            for (int i = 0; i < TUObjectArray::Num(); i++)
            {
                auto Object = TUObjectArray::GetObjectByIndex(i);
                if (!Object || !Object->Class || Object->IsDefaultObject() ||
                    !Object->IsA<UFortWorldItemDefinition>())
                    continue;
                auto Item = (UFortWorldItemDefinition*)Object;

                FString Name = UKismetTextLibrary::Conv_TextToString(Item->HasDisplayName() ? Item->DisplayName : Item->ItemName);

                ss << "- " << UKismetSystemLibrary::GetPathName(Item).ToString() << "\n";
                ss << "-     Name: " << (Name.GetData() ? Name.ToString() : "None") << "\n";

                auto Names = *(TArray<TPair<FName, int64>>*)(__int64(RarityEnum) + 0x40);

                for (int j = 0; j < Names.Num(); j++)
                {
                    auto& Pair = Names[j];
                    auto& NameVal = Pair.Key();
                    auto& Value = Pair.Value();

                    if (Value == Item->Rarity)
                    {
                        auto str = NameVal.ToString();
                        auto colcolIdx = str.find_last_of("::");

                        auto RealName = colcolIdx == -1 ? str : str.substr(colcolIdx + 1);

                        ss << "-     Rarity: " << RealName << "\n";
                    }
                }
            }

            std::ofstream of("DumpedItems.txt", std::ios::trunc);

            of << ss.str();
            of.close();

            std::stringstream ss2;

            ss2 << "Generated by Erbium (https://github.com/plooshi/Erbium)\n";
            char version2[6];

            sprintf_s(version2,
                VersionInfo.FortniteVersion >= 5.00 || VersionInfo.FortniteVersion < 1.2 ? "%.2f" : "%.1f",
                VersionInfo.FortniteVersion);
            ss2 << "Fortnite Version: " << version2 << "\n\n";

            for (int i = 0; i < TUObjectArray::Num(); i++)
            {
                auto Object = TUObjectArray::GetObjectByIndex(i);
                if (!Object || !Object->Class || Object->IsDefaultObject() ||
                    !Object->IsA<UFortPlaylistAthena>())
                    continue;
                auto Playlist = (UFortPlaylistAthena*)Object;

                FString Name = UKismetTextLibrary::Conv_TextToString(Playlist->UIDisplayName);

                ss2 << "- " << UKismetSystemLibrary::GetPathName(Playlist).ToString() << "\n";
                ss2 << "-     Name: " << (Name.GetData() ? Name.ToString() : "None") << "\n";
                if (Playlist->HasMaxPlayers())
                    ss2 << "-     Max Players: " << std::to_string(Playlist->MaxPlayers) << "\n";
                if (Playlist->HasMaxSquadSize())
                    ss2 << "-     Squad Size: " << std::to_string(Playlist->MaxSquadSize) << "\n";
            }

            std::ofstream of2("DumpedPlaylists.txt", std::ios::trunc);

            of2 << ss2.str();
            of2.close();
        }

        if constexpr (FConfiguration::WebhookURL && *FConfiguration::WebhookURL)
        {
            auto curl = curl_easy_init();

            curl_easy_setopt(curl, CURLOPT_URL, FConfiguration::WebhookURL);
            curl_slist* headers = curl_slist_append(NULL, "Content-Type: application/json");
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

            char version[6];

            sprintf_s(version,
                VersionInfo.FortniteVersion >= 5.00 || VersionInfo.FortniteVersion < 1.2 ? "%.2f" : "%.1f",
                VersionInfo.FortniteVersion);

            auto payload = UEAllocatedString("{\"embeds\": [{\"title\": \"Server is joinable!\", \"fields\": [{\"name\":\"Version\",\"value\":\"") + version + "\"}, {\"name\":\"Playlist\",\"value\":\"" + (Playlist ? Playlist->PlaylistName.ToString() : "Playlist_DefaultSolo") + "\"}], \"color\": " + "\"7237230\", \"footer\": {\"text\":\"Magnesium\", \"icon_url\":\"https://cdn.discordapp.com/attachments/1341168629378584698/1436803905119064105/L0WnFa.png.png?ex=6910ef69&is=690f9de9&hm=01a0888b46647959b38ee58df322048ab49e2a5a678e52d4502d9c5e3978d805&\"}, \"timestamp\":\"" + iso8601() + "\"}] }";

            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());

            curl_easy_perform(curl);

            curl_easy_cleanup(curl);
        }

        if (!Playlist && VersionInfo.FortniteVersion <= 4)
            if (GameMode->GameSession->HasMaxPlayers())
                GameMode->GameSession->MaxPlayers = 100;

        EnsureLegacyLateGameSafeZoneLocations(GameMode);
        GameMode->bWorldIsReady = true;
    }

    if (VersionInfo.EngineVersion >= 4.24 && GameMode->IsA<AFortGameModeAthena>())
    {
        int ReadyPlayers = 0;
        std::array<AFortPlayerControllerAthena*, 256> CountedReadyControllers{};
        size_t CountedReadyControllerCount = 0;
        auto CountReadyController = [&](AFortPlayerControllerAthena* PlayerController)
        {
            if (!PlayerController || !PlayerController->PlayerState)
                return;
            for (size_t Index = 0;
                Index < CountedReadyControllerCount;
                ++Index)
            {
                if (CountedReadyControllers[Index] == PlayerController)
                    return;
            }
            if (CountedReadyControllerCount <CountedReadyControllers.size())
            {
                CountedReadyControllers[CountedReadyControllerCount++] = PlayerController;
            }
            auto PlayerState = PlayerController->PlayerState;
            if (!PlayerState->bIsSpectator && PlayerController->bReadyToStartMatch) ++ReadyPlayers;
        };
        if (GameMode->HasAlivePlayers())
        {
            for (auto Actor : GameMode->AlivePlayers)
            {
                CountReadyController(Actor ? Actor->Cast<AFortPlayerControllerAthena>() : nullptr);
            }
        }
        auto ReadinessNetDriver = World ? static_cast<UNetDriver*>(World->NetDriver) : nullptr;
        if (ReadinessNetDriver)
        {
            for (auto Connection : ReadinessNetDriver->ClientConnections)
            {
                if (!Connection)
                    continue;
                CountReadyController(Connection->PlayerController);
                for (auto Child : Connection->Children)
                {
                    if (Child)
                        CountReadyController(Child->PlayerController);
                }
            }
        }

        auto VolumeManager = GameState->HasVolumeManager() ? GameState->VolumeManager : nullptr;

        const UFortPlaylistAthena* ReadinessPlaylist = GetPublishedPlaylist(GameState);
        const UFortPlaylistAthena* ActiveReadinessPlaylist = ReadinessPlaylist ? ReadinessPlaylist
                : ResolveActivePlaylist(GameState);
        const bool bUsesManagedPlaylistStreaming = ReadinessPlaylist &&
            !FConfiguration::IsKnownS27CustomMapPlaylist() && !FFortAthenaHeistCompatibility::
                IsHeistPlaylist(ReadinessPlaylist) && !FFortAthenaNativeLTMCompatibility::
                IsTargetPlaylist(ReadinessPlaylist);
        const bool bManagedRequestsReady = !bUsesManagedPlaylistStreaming ||
            MaintainManagedPlaylistLevels(GameState, ReadinessPlaylist, false);
        const bool bAllLevelsFinishedStreaming = bManagedRequestsReady;

        static auto WaitingToStart = FName(L"WaitingToStart");
        const bool bPlaylistReady = GameState->HasbPlaylistDataIsLoaded()
                ? GameState->bPlaylistDataIsLoaded : true;
        const bool bStartupSpawning = VolumeManager && (VolumeManager->HasbInSpawningStartup()
                ? VolumeManager->bInSpawningStartup : GameState->bInSpawningStartup);
        const bool bServerJoinable = bListenSucceeded && Misc::bHookedAll &&
            GameMode->bWorldIsReady && ActiveReadinessPlaylist != nullptr &&
            GameMode->MatchState == WaitingToStart;

        if (bServerJoinable)
            GUI::MarkServerJoinable();

        *Ret = bListenSucceeded && GameMode->bWorldIsReady && bPlaylistReady &&
            GameMode->MatchState == WaitingToStart && bAllLevelsFinishedStreaming &&
            !bStartupSpawning && ReadyPlayers >= (GameMode->HasWarmupRequiredPlayerCount()
                    ? GameMode->WarmupRequiredPlayerCount : 1);
    }
    else
    {
        *Ret = callOGWithRet(GameMode, Stack.GetCurrentNativeFunction(), ReadyToStartMatch);

        const auto Native1040Playlist = GetPublishedPlaylist(GameState);
        const bool bNative1040LTMReady = FFortAthenaNativeLTMCompatibility::IsReadyForMatch(
                    GameState, Native1040Playlist);
        if (!bNative1040LTMReady)
        {
            *Ret = false;
        }

        static auto WaitingToStartLegacy = FName(L"WaitingToStart");
        // A listening 4.23 server is joinable before the native match-start predicate is true, so requiring *Ret deadlocks.
        if (bNative1040LTMReady && bListenSucceeded && Misc::bHookedAll &&
            GameMode->bWorldIsReady && GameMode->MatchState == WaitingToStartLegacy)
        {
            GUI::MarkServerJoinable();
        }
    }

    if (VersionInfo.FortniteVersion < 25.20 && IsAuthoritativeBusPolicySelection() && (!*Ret ||
            VersionInfo.FortniteVersion < 11.00))
    {
        auto Time = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
        float WarmupDuration = FConfiguration::bAutoBusStart.load() ? std::clamp(
                    FConfiguration::BusStartDelay.load(), 0.f, 300.f) : 99999999.0f;

        if (GameState->HasWarmupCountdownEndTime()) // gamephaselogic builds
        {
            if (GameState->HasWarmupCountdownStartTime())
                GameState->WarmupCountdownStartTime = Time;
            GameState->WarmupCountdownEndTime = Time + WarmupDuration;
            if (GameMode->HasWarmupCountdownDuration())
                GameMode->WarmupCountdownDuration = WarmupDuration;
            if (GameMode->HasWarmupEarlyCountdownDuration())
            {
                GameMode->WarmupEarlyCountdownDuration = WarmupDuration;
            }
        }
    }

    static TWeakObjectPtr<AFortGameStateAthena> ForcedSupplyDropDiscoveryGameState;
    if (ForcedSupplyDropDiscoveryGameState.Get() != GameState)
    {
        ForcedSupplyDropDiscoveryGameState = TWeakObjectPtr<AFortGameStateAthena>(GameState);
        TickSupplyDropSuppression(true);
    }
    return;
}

int AFortGameMode::GetLateSafeZoneIndex()
{
    auto GameState = (AFortGameStateAthena*)(UWorld::GetWorld()->GameState);

    if (!GameState)
        return 3;

    return GameState->PlayerArray.Num() >= 25 ? 3 : 4;
}

auto SpawnDefaultPawnForIdx = 0;
uint64_t ApplyCharacterCustomization;

void AFortGameMode::SpawnDefaultPawnFor(UObject* Context, FFrame& Stack, AActor** Ret)
{
    AFortPlayerControllerAthena* NewPlayer;
    AActor* StartSpot;
    Stack.StepCompiledIn(&NewPlayer);
    Stack.StepCompiledIn(&StartSpot);
    Stack.IncrementCode();
    auto GameMode = (AFortGameMode*)Context;

    if (!NewPlayer || !StartSpot)
        return;

    auto GameState = GameMode->GameState;
    AFortPlayerPawnAthena* Pawn = nullptr;

    Pawn = (AFortPlayerPawnAthena*)UWorld::SpawnActor(
        GameMode->GetDefaultPawnClassForController(NewPlayer), StartSpot->GetTransform(), NewPlayer,
        3);

    while (!Pawn)
    {
        auto PlayerStart = FConfiguration::IsKnownS27CustomMapPlaylist() ? GameMode->ChoosePlayerStart() : GameMode->ChoosePlayerStart(NewPlayer);
        if (PlayerStart)
            Pawn = (AFortPlayerPawnAthena*)UWorld::SpawnActor(
                GameMode->GetDefaultPawnClassForController(NewPlayer), PlayerStart->GetTransform(),
                NewPlayer, 3);
    }

    *Ret = Pawn;

    auto Num = NewPlayer->WorldInventory ? NewPlayer->WorldInventory->Inventory.ReplicatedEntries.Num() : 0;
    if (Num == 0)
    {
        if (VersionInfo.FortniteVersion <= 1.91 && VersionInfo.FortniteVersion != 1.1 &&
            VersionInfo.FortniteVersion != 1.11 && NewPlayer->HasStrongMyHero())
        {
            static auto HeroCharPartsOffset = NewPlayer->StrongMyHero->GetOffset("CharacterParts");
            auto& HeroCharParts = GetFromOffset<TArray<UObject*>>(NewPlayer->StrongMyHero, HeroCharPartsOffset);
            static auto CharacterPartsOffset = NewPlayer->PlayerState->GetOffset("CharacterParts");
            auto& CharacterParts = GetFromOffset<const UObject * [0x6]>(NewPlayer->PlayerState, CharacterPartsOffset);

            if (HeroCharParts.Num() > 0)
            {
                for (auto& Part : HeroCharParts)
                {
                    static auto PartTypeOffset = Part->GetOffset("CharacterPartType");
                    CharacterParts[GetFromOffset<uint8>(Part, PartTypeOffset)] = Part;
                }
            }
            else
            {
                static auto Head = FindObject<UObject>(L"/Game/Characters/CharacterParts/Female/Medium/Heads/F_Med_Head1.F_Med_Head1");
                static auto Body = FindObject<UObject>(L"/Game/Characters/CharacterParts/Female/Medium/Bodies/F_Med_Soldier_01.F_Med_Soldier_01");
                static auto Backpack = FindObject<UObject>(L"/Game/Characters/CharacterParts/Backpacks/NoBackpack.NoBackpack");

                CharacterParts[0] = Head;
                CharacterParts[1] = Body;
                CharacterParts[3] = Backpack;
            }
        }

        if (NewPlayer->HasXPComponent())
        {
            if (NewPlayer->XPComponent->HasbRegisteredWithQuestManager())
            {
                NewPlayer->XPComponent->bRegisteredWithQuestManager = true;
                NewPlayer->XPComponent->OnRep_bRegisteredWithQuestManager();
            }

            if (NewPlayer->PlayerState->HasSeasonLevelUIDisplay())
            {
                if (FConfiguration::RandomizeLevels)
                {
                    int Level = VersionInfo.FortniteVersion < 11.00 ? std::rand() % 100 + 1 : std::rand() % 389 + 1;

                    NewPlayer->PlayerState->SeasonLevelUIDisplay = Level;
                    NewPlayer->PlayerState->OnRep_SeasonLevelUIDisplay();
                }
                else
                {
                    NewPlayer->PlayerState->SeasonLevelUIDisplay = NewPlayer->XPComponent->CurrentLevel;
                    NewPlayer->PlayerState->OnRep_SeasonLevelUIDisplay();
                }
            }
        }

        const UObject* BattleBusDef = nullptr;
        const UClass* SupplyDropClass = nullptr;
        if (VersionInfo.FortniteVersion == 18.40)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_HeadbandBus.BBID_HeadbandBus");
        else if (VersionInfo.FortniteVersion == 1.11 || VersionInfo.FortniteVersion == 7.30 ||
            VersionInfo.FortniteVersion == 11.31 || VersionInfo.FortniteVersion == 15.10 ||
            VersionInfo.FortniteVersion == 19.01 || VersionInfo.FortniteVersion == 28.01)
        {
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_WinterBus.BBID_WinterBus");

            if (VersionInfo.FortniteVersion == 1.11)
                SupplyDropClass = FindObject<UClass>(L"/Game/Athena/SupplyDrops/B_AthenaSupplyDrop_Gift.B_AthenaSupplyDrop_Gift_C");
            else
                SupplyDropClass = FindObject<UClass>(L"/Game/Athena/SupplyDrops/AthenaSupplyDrop_Holiday.AthenaSupplyDrop_Holiday_C");
        }
        else if (VersionInfo.FortniteVersion == 23.10)
        {
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BattleBus_Booster_Winter.BBID_BattleBus_Booster_Winter");
            SupplyDropClass = FindObject<UClass>(L"/Game/Athena/SupplyDrops/AthenaSupplyDrop_Holiday.AthenaSupplyDrop_Holiday_C");
        }
        else if (VersionInfo.FortniteVersion == 5.10 || VersionInfo.FortniteVersion == 9.41 ||
            VersionInfo.FortniteVersion == 14.20 || VersionInfo.FortniteVersion == 18.00 ||
            VersionInfo.FortniteVersion == 22.00 || VersionInfo.FortniteVersion == 26.20)
        {
            if (VersionInfo.FortniteVersion == 5.10)
                BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BirthdayBus.BBID_BirthdayBus");
            else if (VersionInfo.FortniteVersion == 9.41)
                BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BirthdayBus2nd.BBID_BirthdayBus2nd");
            else if (VersionInfo.FortniteVersion == 14.20)
                BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BirthdayBus3rd.BBID_BirthdayBus3rd");
            else if (VersionInfo.FortniteVersion == 18.00)
                BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BirthdayBus4th.BBID_BirthdayBus4th");
            else if (VersionInfo.FortniteVersion == 22.00)
                BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BirthdayBus5th.BBID_BirthdayBus5th");
            else if (VersionInfo.FortniteVersion == 26.20)
                BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BirthdayBus6th.BBID_BirthdayBus6th");

            SupplyDropClass = FindObject<UClass>(L"/Game/Athena/SupplyDrops/AthenaSupplyDrop_BDay.AthenaSupplyDrop_BDay_C");
        }
        else if (VersionInfo.FortniteVersion == 6.20 || VersionInfo.FortniteVersion == 6.21 ||
            VersionInfo.FortniteVersion == 11.10 || VersionInfo.FortniteVersion == 14.40 ||
            VersionInfo.FortniteVersion == 18.21)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_HalloweenBus.BBID_HalloweenBus");
        else if (VersionInfo.FortniteVersion == 26.30)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_HalloweenBus_Booster.BBID_HalloweenBus_Booster");
        else if (VersionInfo.FortniteVersion == 14.30)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BusUpgrade1.BBID_BusUpgrade1");
        else if (VersionInfo.FortniteVersion == 14.50)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BusUpgrade2.BBID_BusUpgrade2");
        else if (VersionInfo.FortniteVersion == 14.60)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_BusUpgrade3.BBID_BusUpgrade3");
        else if (VersionInfo.FortniteVersion >= 12.30 && VersionInfo.FortniteVersion <= 12.61)
        {
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_DonutBus.BBID_DonutBus");
            SupplyDropClass = FindObject<UClass>(L"/Game/Athena/SupplyDrops/AthenaSupplyDrop_Donut.AthenaSupplyDrop_Donut_C");
        }
        else if (VersionInfo.FortniteVersion == 9.30)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_WorldCupBus.BBID_WorldCupBus");
        else if (VersionInfo.FortniteVersion == 21.00)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_CelebrationBus.BBID_CelebrationBus");
        else if (std::floor(VersionInfo.FortniteVersion) == 27)
            BattleBusDef = FindObject<UObject>(L"/Game/Athena/Items/Cosmetics/BattleBuses/BBID_DefaultBus.BBID_DefaultBus");

        if (BattleBusDef)
        {
            if (GameState->HasDefaultBattleBus())
                GameState->DefaultBattleBus = BattleBusDef;

            TArray<AFortAthenaAircraft*> Aircrafts;
            Utils::GetAll<AFortAthenaAircraft>(Aircrafts);
            for (auto& Aircraft : Aircrafts)
            {
                Aircraft->DefaultBusSkin = BattleBusDef;

                if (Aircraft->SpawnedCosmeticActor)
                {
                    static auto Offset = Aircraft->SpawnedCosmeticActor->GetOffset("ActiveSkin");

                    GetFromOffset<const UObject*>(Aircraft->SpawnedCosmeticActor, Offset) = BattleBusDef;
                }
            }
            Aircrafts.Free();
        }

        if (GameState->HasMapInfo() && GameState->MapInfo)
        {
            if (SupplyDropClass)
            {
                if (GameState->MapInfo->HasSupplyDropInfoList())
                    for (auto& Info : GameState->MapInfo->SupplyDropInfoList)
                        Info->SupplyDropClass = SupplyDropClass;
                else
                    GameState->MapInfo->SupplyDropClass = SupplyDropClass;
            }
        }
    }
    else
    {
    }
}

static void ApplyCustomSafeZoneState(AFortGameMode* GameMode, const char* source)
{
    if (!GameMode || !GameMode->SafeZoneIndicator ||
        !FConfiguration::bLateGame || !FConfiguration::bCustomSafeZone)
        return;

    auto GameState = (AFortGameStateAthena*)GameMode->GameState;
    if (GameState && GameState->HasMapInfo() && GameState->MapInfo)
        GUI::ResolveCustomSafeZoneForMap(GameState->MapInfo);

    AFortSafeZoneIndicator* Indicator = GameMode->SafeZoneIndicator;
    const auto LegacyCustomZone = FConfiguration::GetLegacyCustomSafeZoneNodeSnapshot();
    FVector Center(LegacyCustomZone.Center);
    float Radius = LegacyCustomZone.RadiusCm;

    if (Indicator->HasLastCenter()) Indicator->LastCenter = Center;
    if (Indicator->HasPreviousCenter()) Indicator->PreviousCenter = Center;
    if (Indicator->HasNextCenter()) Indicator->NextCenter = Center;
    if (Indicator->HasNextNextCenter()) Indicator->NextNextCenter = Center;
    if (Indicator->HasLastRadius()) Indicator->LastRadius = Radius;
    if (Indicator->HasPreviousRadius()) Indicator->PreviousRadius = Radius;
    if (Indicator->HasNextRadius()) Indicator->NextRadius = Radius;
    if (Indicator->HasNextNextRadius()) Indicator->NextNextRadius = Radius;
    if (Indicator->HasRadius()) Indicator->Radius = Radius;

    if (Indicator->HasFutureReplicator() && Indicator->FutureReplicator)
    {
        if (Indicator->FutureReplicator->HasNextNextCenter())
            Indicator->FutureReplicator->NextNextCenter = Center;
        if (Indicator->FutureReplicator->HasNextNextRadius())
            Indicator->FutureReplicator->NextNextRadius = Radius;
    }

    if (Indicator->HasSafeZonePhases())
    {
        auto& SafeZonePhases = Indicator->SafeZonePhases;
        const int phaseCount = SafeZonePhases.IsValid() ? SafeZonePhases.Num() : 0;
        for (int i = 0; i < phaseCount && i < 100; ++i)
        {
            auto& Phase = SafeZonePhases.Get(i, FFortSafeZonePhaseInfo::Size());
            Phase.Center = Center;
            Phase.Radius = Radius;
        }
    }

    Indicator->ForceNetUpdate();

    const int phase = Indicator->HasCurrentPhase() ? Indicator->CurrentPhase : -1;
    SDK::DbgLog(
        "[SafeZoneMap] active custom zone source=%s phase=%d center=(%.1f, %.1f, %.1f) radius=%.1f\n",
        source ? source : "unknown", phase, Center.X, Center.Y, Center.Z, Radius);
}

static UWorld* GLegacyCustomZoneAppliedWorld = nullptr;
static AFortSafeZoneIndicator* GLegacyCustomZoneAppliedIndicator = nullptr;
static int GLegacyCustomZoneAppliedPhase = -1;
static void ApplyLegacyCustomSafeZoneAtTargetPhase(AFortGameMode* GameMode, int SafeZonePhase)
{
    if (!GameMode || VersionInfo.FortniteVersion >= 7.00 ||
        !FConfiguration::bLateGame || !FConfiguration::bCustomSafeZone ||
        SafeZonePhase < FConfiguration::LateGameZone || !GameMode->SafeZoneIndicator)
    {
        return;
    }

    auto World = UWorld::GetWorld();
    if (GLegacyCustomZoneAppliedWorld != World)
    {
        GLegacyCustomZoneAppliedWorld = World;
        GLegacyCustomZoneAppliedIndicator = nullptr;
        GLegacyCustomZoneAppliedPhase = -1;
    }

    auto Indicator = GameMode->SafeZoneIndicator;
    if (GLegacyCustomZoneAppliedIndicator == Indicator &&
        GLegacyCustomZoneAppliedPhase == SafeZonePhase)
        return;

    auto GameState = GameMode->GameState ? (AFortGameStateAthena*)GameMode->GameState : nullptr;
    if (GameState && GameState->HasMapInfo() && GameState->MapInfo)
        GUI::ResolveCustomSafeZoneForMap(GameState->MapInfo);

    const auto LegacyCustomZone = FConfiguration::GetLegacyCustomSafeZoneNodeSnapshot();
    FVector Center(LegacyCustomZone.Center);
    float Radius = LegacyCustomZone.RadiusCm;
    if (!std::isfinite(Center.X) || !std::isfinite(Center.Y) ||
        !std::isfinite(Center.Z) || !std::isfinite(Radius) || Radius <= 0.f)
    {
        SDK::DbgLog("[SafeZoneMap] rejected invalid lower custom circle phase=%d center=(%.1f, %.1f, %.1f) radius=%.1f\n",
            SafeZonePhase, Center.X, Center.Y, Center.Z, Radius);
        return;
    }

    const float PreviousPreviewRadius = Indicator->HasNextRadius() ? Indicator->NextRadius : Radius;

    // This native setter also updates the wall material. It exists in 2.5-6.21; 1.x uses the field fallback.
    bool bUsedNativeSetter = false;
    bUsedNativeSetter = Indicator->TrySetSafeZoneRadiusAndCenter(Radius, Center);

    ApplyCustomSafeZoneState(GameMode, "legacy-native-phase");
    GLegacyCustomZoneAppliedIndicator = Indicator;
    GLegacyCustomZoneAppliedPhase = SafeZonePhase;

    SDK::DbgLog(
        "[SafeZoneMap] activated stationary lower custom circle phase=%d center=(%.1f, %.1f, %.1f) radius=%.1f oldPreview=%.1f finalPreview=%.1f setter=%d\n",
        SafeZonePhase, Center.X, Center.Y, Center.Z, Radius, PreviousPreviewRadius,
        Indicator->HasNextRadius() ? Indicator->NextRadius : -1.f, (int)bUsedNativeSetter);
}

void AFortGameMode::TickLateGameSafeZonePhaseFallback(UNetDriver* Driver)
{
    static UWorld* LastWorld = nullptr;
    static AFortGameMode* LastGameMode = nullptr;
    static AFortSafeZoneIndicator* LastIndicator = nullptr;
    static int LastTargetPhase = -1;
    static int LastAcceleratedPhase = -1;
    static int LastAlignedPhase = -1;
    static bool bTargetActionApplied = false;
    static bool bLoggedTarget = false;

    const auto ResetState = [&]()
    {
        LastWorld = nullptr;
        LastGameMode = nullptr;
        LastIndicator = nullptr;
        LastTargetPhase = -1;
        LastAcceleratedPhase = -1;
        LastAlignedPhase = -1;
        bTargetActionApplied = false;
        bLoggedTarget = false;
    };

    const bool bAffectedVersion =
        VersionInfo.FortniteVersion == 2.50 || VersionInfo.FortniteVersion == 7.30;
    if (!bAffectedVersion || GHasNativeLateGameSafeZonePhaseHook)
        return;

    if (!FConfiguration::bLateGame)
    {
        ResetState();
        return;
    }

    auto World = UWorld::GetWorld();
    auto GameMode = World ? (AFortGameMode*)World->AuthorityGameMode : nullptr;
    auto GameState = World ? (AFortGameStateAthena*)World->GameState : nullptr;
    auto Indicator = GameMode && GameMode->HasSafeZoneIndicator() ? GameMode->SafeZoneIndicator
        : nullptr;

    if (World && Driver != World->NetDriver)
        return;

    if (!World || !GameMode || !GameState || !Indicator ||
        !GameState->HasGamePhase() || GameState->GamePhase != 4 || !GameMode->HasSafeZonePhase() ||
        !Indicator->HasSafeZoneStartShrinkTime() || !Indicator->HasSafeZoneFinishShrinkTime())
    {
        ResetState();
        return;
    }

    const int TargetPhase = FConfiguration::LateGameZone;
    const int CurrentPhase = GameMode->SafeZonePhase;
    if (LastWorld != World || LastGameMode != GameMode ||
        LastIndicator != Indicator || LastTargetPhase != TargetPhase ||
        CurrentPhase < LastAcceleratedPhase)
    {
        LastWorld = World;
        LastGameMode = GameMode;
        LastIndicator = Indicator;
        LastTargetPhase = TargetPhase;
        LastAcceleratedPhase = -1;
        LastAlignedPhase = -1;
        bTargetActionApplied = false;
        bLoggedTarget = false;
    }

    if (TargetPhase < 1 || CurrentPhase < 0)
        return;

    const float TimeSeconds = (float)UGameplayStatics::GetTimeSeconds(World);
    const bool bPaused = UFortGameStateComponent_BattleRoyaleGamePhaseLogic::IsSafeZonePaused();

    if (bPaused)
        return;

    const auto AlignLegacyFallbackCenter = [&]()
    {
        if (VersionInfo.FortniteVersion >= 7.00 ||
            FConfiguration::bCustomSafeZone || SafeZoneLoc.IsZero())
        {
            return;
        }

        if (ApplyLegacyFallbackSafeZonePlan(GameMode, CurrentPhase))
            return;

        if (Indicator->HasNextCenter())
            Indicator->NextCenter = SafeZoneLoc;
        if (Indicator->HasLastCenter())
            Indicator->LastCenter = SafeZoneLoc;
    };

    if (CurrentPhase != LastAlignedPhase)
    {
        const bool bMovingCustomZone = CustomSafeZoneRuntime::IsMovingModeRequested();
        const int32 CustomAlignmentPhase = bMovingCustomZone
            ? CustomSafeZoneRuntime::ResolveRuntimeStartPhase() - 1 : TargetPhase;
        if (FConfiguration::bCustomSafeZone && CurrentPhase >= CustomAlignmentPhase)
        {
            auto ActiveMapInfo = GameState->HasMapInfo() ? GameState->MapInfo : nullptr;
            bool bMovingApplied = false;
            if (bMovingCustomZone)
            {
                bMovingApplied = CustomSafeZoneRuntime::ApplyNativePhase(
                    GameMode, ActiveMapInfo, CurrentPhase, TimeSeconds,
                    "late-game-phase-fallback", true);
            }
            if (!bMovingApplied && VersionInfo.FortniteVersion < 7.00)
            {
                ApplyLegacyCustomSafeZoneAtTargetPhase(GameMode, CurrentPhase);
            }
            else if (!bMovingApplied)
            {
                ApplyCustomSafeZoneState(GameMode, "late-game-phase-fallback");
            }
        }
        else
        {
            AlignLegacyFallbackCenter();
        }
        LastAlignedPhase = CurrentPhase;
    }

    if (CurrentPhase < TargetPhase)
    {
        if (GameMode->HasbSafeZoneActive() && !GameMode->bSafeZoneActive)
            GameMode->bSafeZoneActive = true;

        if (CurrentPhase == LastAcceleratedPhase)
            return;

        Indicator->SafeZoneStartShrinkTime = (float)TimeSeconds;
        Indicator->SafeZoneFinishShrinkTime = TimeSeconds + 0.15f;
        LastAcceleratedPhase = CurrentPhase;

        SDK::DbgLog(
            "[SafeZone] fallback fast-forward version=%.2f phase=%d -> target=%d start=%.2f finish=%.2f radius=%.1f last=%.1f next=%.1f\n",
            VersionInfo.FortniteVersion, CurrentPhase, TargetPhase,
            Indicator->SafeZoneStartShrinkTime, Indicator->SafeZoneFinishShrinkTime,
            Indicator->HasRadius() ? Indicator->Radius : -1.f,
            Indicator->HasLastRadius() ? Indicator->LastRadius : -1.f,
            Indicator->HasNextRadius() ? Indicator->NextRadius : -1.f);
        return;
    }

    if (!bTargetActionApplied)
    {
        bTargetActionApplied = true;
        if (FConfiguration::bLateGameLongZone)
        {
            UFortGameStateComponent_BattleRoyaleGamePhaseLogic::SetSafeZonePaused(true);
        }
    }

    if (!bLoggedTarget)
    {
        bLoggedTarget = true;
        SDK::DbgLog(
            "[SafeZone] fallback reached target version=%.2f phase=%d target=%d radius=%.1f last=%.1f next=%.1f\n",
            VersionInfo.FortniteVersion, CurrentPhase, TargetPhase,
            Indicator->HasRadius() ? Indicator->Radius : -1.f,
            Indicator->HasLastRadius() ? Indicator->LastRadius : -1.f,
            Indicator->HasNextRadius() ? Indicator->NextRadius : -1.f);
        if (Indicator->HasLastCenter() && Indicator->HasNextCenter())
        {
            SDK::DbgLog(
                "[SafeZone] fallback target centers last=(%.1f, %.1f, %.1f) next=(%.1f, %.1f, %.1f) anchor=(%.1f, %.1f, %.1f)\n",
                Indicator->LastCenter.X, Indicator->LastCenter.Y, Indicator->LastCenter.Z,
                Indicator->NextCenter.X, Indicator->NextCenter.Y, Indicator->NextCenter.Z,
                SafeZoneLoc.X, SafeZoneLoc.Y, SafeZoneLoc.Z);
        }
    }
}

namespace
{
    bool IsSaneLegacySafeZoneDurationArrayHeader(const TArray<float>& Durations)
    {
        constexpr int32 MaxSafeZonePhaseCount = 32;
        if (Durations.Num() < 0 || Durations.Max() < Durations.Num() ||
            Durations.Max() > MaxSafeZonePhaseCount)
        {
            return false;
        }

        if (Durations.Num() == 0)
        {
            return Durations.Max() == 0 ? Durations.Data == nullptr
                : Durations.Data && SDK::MemReadable(Durations.Data,
                    sizeof(float) * (size_t)Durations.Max());
        }

        return Durations.Data && SDK::MemReadable(Durations.Data,
            sizeof(float) * (size_t)Durations.Num());
    }

    bool HydrateLegacyNativeSafeZoneDurations(AFortGameMode* GameMode,
        AFortGameStateAthena* GameState)
    {
        // 13.00-20.x caches its wait/shrink curves in SafeZoneDefinition, and a listen server can receive them empty.
        if (VersionInfo.FortniteVersion < 13.00 || VersionInfo.FortniteVersion >= 21.10 ||
            !GameMode || !GameState || !GameState->HasMapInfo() || !GameState->MapInfo ||
            !GameState->MapInfo->HasSafeZoneDefinition())
        {
            return false;
        }

        int32 ShrinkDurationsOffset = 0x258;
        if (VersionInfo.FortniteVersion >= 17.00)
            ShrinkDurationsOffset = 0x248;
        else if (VersionInfo.FortniteVersion < 15.20)
            ShrinkDurationsOffset = 0x1f8;

        constexpr int32 HoldDurationsDelta = 0x10;
        const int32 HoldDurationsOffset = ShrinkDurationsOffset - HoldDurationsDelta;

        auto DefinitionStruct = FFortSafeZoneDefinition::StaticStruct();
        if (!DefinitionStruct)
            return false;

        const int32 DefinitionSize = DefinitionStruct->GetPropertiesSize();
        if (DefinitionSize <ShrinkDurationsOffset + (int32)sizeof(TArray<float>) ||
            DefinitionSize > 0x1000)
        {
            return false;
        }

        auto MapInfo = GameState->MapInfo;
        auto DefinitionBytes = reinterpret_cast<uint8*>(&MapInfo->SafeZoneDefinition);
        if (!SDK::MemReadable(DefinitionBytes + HoldDurationsOffset, sizeof(TArray<float>)) ||
            !SDK::MemReadable(DefinitionBytes + ShrinkDurationsOffset, sizeof(TArray<float>)))
        {
            return false;
        }

        auto& HoldDurations = *reinterpret_cast<TArray<float>*>(
            DefinitionBytes + HoldDurationsOffset);
        auto& ShrinkDurations = *reinterpret_cast<TArray<float>*>(
            DefinitionBytes + ShrinkDurationsOffset);
        if (!IsSaneLegacySafeZoneDurationArrayHeader(HoldDurations) ||
            !IsSaneLegacySafeZoneDurationArrayHeader(ShrinkDurations))
        {
            return false;
        }

        if (!FFortSafeZoneDefinition::HasCount() || !FFortSafeZoneDefinition::HasWaitTime() ||
            !FFortSafeZoneDefinition::HasShrinkTime())
        {
            return false;
        }

        auto& Definition = MapInfo->SafeZoneDefinition;
        const float EvaluatedPhaseCount = Definition.Count.Evaluate();
        const float RoundedPhaseCount = std::round(EvaluatedPhaseCount);
        if (!std::isfinite(EvaluatedPhaseCount) ||
            std::abs(EvaluatedPhaseCount - RoundedPhaseCount) > 0.01f ||
            RoundedPhaseCount < 1.f || RoundedPhaseCount > 32.f)
        {
            return false;
        }

        const int32 PhaseCount = (int32)RoundedPhaseCount;
        const int32 ShrinkCount = PhaseCount;
        const int32 HoldCount = PhaseCount;
        std::vector<float> EvaluatedShrinkDurations((size_t)ShrinkCount);
        std::vector<float> EvaluatedHoldDurations((size_t)HoldCount);

        const auto EvaluateDurations = [](FScalableFloat& Source, std::vector<float>& OutDurations)
        {
            for (int32 Index = 0;
                Index < (int32)OutDurations.size(); ++Index)
            {
                const float EvaluatedDuration = Source.Evaluate((float)Index);
                if (!std::isfinite(EvaluatedDuration) || EvaluatedDuration < 0.f)
                {
                    return false;
                }

                OutDurations[(size_t)Index] = EvaluatedDuration;
            }

            return true;
        };

        if (!EvaluateDurations(Definition.ShrinkTime, EvaluatedShrinkDurations) ||
            !EvaluateDurations(Definition.WaitTime, EvaluatedHoldDurations))
        {
            SDK::DbgLog("[SafeZone] native duration hydration failed "
                "version=%.2f phases=%d/%d\n", VersionInfo.FortniteVersion, HoldCount, ShrinkCount);
            return false;
        }

        const auto CommitDurations = [](TArray<float>& NativeDurations,
            const std::vector<float>& EvaluatedDurations)
        {
            if (NativeDurations.Num() != (int32)EvaluatedDurations.size())
            {
                NativeDurations.ResetNum();
            }

            if (NativeDurations.Num() == 0)
            {
                for (const float Duration : EvaluatedDurations)
                    NativeDurations.Add(Duration);
            }
            else
            {
                for (int32 Index = 0;
                    Index < NativeDurations.Num(); ++Index)
                {
                    NativeDurations[Index] = EvaluatedDurations[(size_t)Index];
                }
            }
        };

        CommitDurations(ShrinkDurations, EvaluatedShrinkDurations);
        CommitDurations(HoldDurations, EvaluatedHoldDurations);
        if (!IsSaneLegacySafeZoneDurationArrayHeader(HoldDurations) ||
            !IsSaneLegacySafeZoneDurationArrayHeader(ShrinkDurations) ||
            HoldDurations.Num() != HoldCount || ShrinkDurations.Num() != ShrinkCount)
        {
            return false;
        }

        const int32 ProbePhase = std::clamp(FConfiguration::LateGameZone.load(), 0, (std::min)(
                ShrinkDurations.Num(), HoldDurations.Num()) - 1);
        static UWorld* LastLoggedWorld = nullptr;
        static AFortAthenaMapInfo* LastLoggedMapInfo = nullptr;
        auto World = UWorld::GetWorld();
        if (LastLoggedWorld != World || LastLoggedMapInfo != MapInfo)
        {
            LastLoggedWorld = World;
            LastLoggedMapInfo = MapInfo;
            SDK::DbgLog("[SafeZone] hydrated native phase durations "
                "version=%.2f offsets=0x%X/0x%X phases=%d/%d "
                "target=%d wait=%.2f shrink=%.2f\n", VersionInfo.FortniteVersion,
                HoldDurationsOffset, ShrinkDurationsOffset,
                HoldDurations.Num(), ShrinkDurations.Num(), ProbePhase, HoldDurations[ProbePhase],
                ShrinkDurations[ProbePhase]);
        }
        return true;
    }

    bool TryEvaluateLegacySafeZonePhaseDurations(AFortGameStateAthena* GameState, int32 Phase,
        float& OutWaitDuration, float& OutShrinkDuration)
    {
        OutWaitDuration = 0.f;
        OutShrinkDuration = 0.f;
        if (VersionInfo.FortniteVersion < 13.00 || VersionInfo.FortniteVersion >= 21.10 ||
            !GameState || !GameState->HasMapInfo() || !GameState->MapInfo ||
            !GameState->MapInfo->HasSafeZoneDefinition() || !FFortSafeZoneDefinition::HasCount() ||
            !FFortSafeZoneDefinition::HasWaitTime() || !FFortSafeZoneDefinition::HasShrinkTime())
        {
            return false;
        }

        auto& Definition = GameState->MapInfo->SafeZoneDefinition;
        const float EvaluatedPhaseCount = Definition.Count.Evaluate();
        const float RoundedPhaseCount = std::round(EvaluatedPhaseCount);
        if (!std::isfinite(EvaluatedPhaseCount) ||
            std::abs(EvaluatedPhaseCount - RoundedPhaseCount) > 0.01f ||
            RoundedPhaseCount < 1.f || RoundedPhaseCount > 32.f ||
            Phase < 0 || Phase >= (int32)RoundedPhaseCount)
        {
            return false;
        }

        OutWaitDuration = Definition.WaitTime.Evaluate((float)Phase);
        OutShrinkDuration = Definition.ShrinkTime.Evaluate((float)Phase);
        return std::isfinite(OutWaitDuration) && std::isfinite(OutShrinkDuration) &&
            OutWaitDuration >= 0.f && OutShrinkDuration >= 0.f;
    }

    int32 ResolveLegacySafeZonePhaseAfterTransition(AFortGameMode* GameMode,
        AFortGameStateAthena* GameState, AFortSafeZoneIndicator* Indicator, int32 RequestedPhase)
    {
        struct FPhaseFallbackState
        {
            UWorld* World = nullptr;
            AFortGameMode* GameMode = nullptr;
            AFortSafeZoneIndicator* Indicator = nullptr;
            int32 LastPhase = -1;
            bool bObservedPhase = false;
        };
        static FPhaseFallbackState State;

        auto World = UWorld::GetWorld();
        if (State.World != World || State.GameMode != GameMode || State.Indicator != Indicator)
        {
            State = {};
            State.World = World;
            State.GameMode = GameMode;
            State.Indicator = Indicator;
        }

        const auto IsSanePhase = [](int32 Phase)
        {
            return Phase >= 0 && Phase <= 31;
        };

        int32 Phase = -1;
        if (GameMode && GameMode->HasSafeZonePhase())
        {
            const int32 Candidate = GameMode->SafeZonePhase;
            if (IsSanePhase(Candidate))
                Phase = Candidate;
        }
        if (!IsSanePhase(Phase) && GameState && GameState->HasSafeZonePhase())
        {
            const int32 Candidate = GameState->SafeZonePhase;
            if (IsSanePhase(Candidate))
                Phase = Candidate;
        }
        if (!IsSanePhase(Phase) && Indicator && Indicator->HasCurrentPhase())
        {
            const int32 Candidate = Indicator->CurrentPhase;
            if (IsSanePhase(Candidate))
                Phase = Candidate;
        }
        if (!IsSanePhase(Phase) && IsSanePhase(RequestedPhase))
            Phase = RequestedPhase;
        if (!IsSanePhase(Phase))
            Phase = State.bObservedPhase ? State.LastPhase + 1 : 0;

        if (!IsSanePhase(Phase))
            return -1;

        State.LastPhase = Phase;
        State.bObservedPhase = true;
        return Phase;
    }
}

void AFortGameMode::HandlePostSafeZonePhaseChanged(AFortGameMode* GameMode, int NewSafeZonePhase_Inp)
{
    if (!GameMode || !GameMode->SafeZoneIndicator)
        return;

    auto GameState = (AFortGameStateAthena*)GameMode->GameState;

    if (VersionInfo.FortniteVersion >= 21.10)
    {
        if (HandlePostSafeZonePhaseChangedOG)
            HandlePostSafeZonePhaseChangedOG(GameMode, NewSafeZonePhase_Inp);

        return;
    }

    HydrateLegacyNativeSafeZoneDurations(GameMode, GameState);
    HandlePostSafeZonePhaseChangedOG(GameMode, NewSafeZonePhase_Inp);

    const int32 ActiveSafeZonePhase = ResolveLegacySafeZonePhaseAfterTransition(
            GameMode, GameState, GameMode->SafeZoneIndicator, NewSafeZonePhase_Inp);
    float TimeSeconds = (float)UGameplayStatics::GetTimeSeconds(GameState);
    auto ActiveMapInfo = GameState && GameState->HasMapInfo() ? GameState->MapInfo : nullptr;
    const auto TryPublishMovingZone = [&]()
    {
        return CustomSafeZoneRuntime::IsMovingModeRequested() &&
            CustomSafeZoneRuntime::ApplyNativePhase(GameMode, ActiveMapInfo, ActiveSafeZonePhase,
                TimeSeconds, "native-phase-change", true);
    };
    bool bMovingCustomZone = false;

    if (FConfiguration::bLateGame && ActiveSafeZonePhase >= 0 &&
        ActiveSafeZonePhase < FConfiguration::LateGameZone)
    {
        GameMode->SafeZoneIndicator->SafeZoneStartShrinkTime = TimeSeconds;
        GameMode->SafeZoneIndicator->SafeZoneFinishShrinkTime = GameMode->SafeZoneIndicator->SafeZoneStartShrinkTime + 0.15f;
        GameMode->SafeZoneIndicator->ForceNetUpdate();
        bMovingCustomZone = TryPublishMovingZone();
        if (!bMovingCustomZone && VersionInfo.FortniteVersion >= 7.00 &&
            FConfiguration::bLateGame && FConfiguration::bCustomSafeZone)
        {
            ApplyCustomSafeZoneState(GameMode, "native-phase-change-fallback");
        }
        return;
    }

    if (ActiveSafeZonePhase >= 0 && (!FConfiguration::bLateGame ||
            ActiveSafeZonePhase >= FConfiguration::LateGameZone))
    {
        auto Indicator = GameMode->SafeZoneIndicator;
        const bool bHasNativeFutureDeadline = Indicator->HasSafeZoneStartShrinkTime() &&
            Indicator->HasSafeZoneFinishShrinkTime() &&
            std::isfinite(Indicator->SafeZoneStartShrinkTime) &&
            std::isfinite(Indicator->SafeZoneFinishShrinkTime) &&
            Indicator->SafeZoneFinishShrinkTime > TimeSeconds &&
            Indicator->SafeZoneFinishShrinkTime >= Indicator->SafeZoneStartShrinkTime;
        if (!bHasNativeFutureDeadline)
        {
            float WaitDuration = 0.f;
            float ShrinkDuration = 0.f;
            if (TryEvaluateLegacySafeZonePhaseDurations(GameState, ActiveSafeZonePhase,
                    WaitDuration, ShrinkDuration))
            {
                Indicator->SafeZoneStartShrinkTime = TimeSeconds + WaitDuration;
                Indicator->SafeZoneFinishShrinkTime =
                    Indicator->SafeZoneStartShrinkTime + ShrinkDuration;
                Indicator->ForceNetUpdate();
                SDK::DbgLog("[SafeZone] armed missing native countdown "
                    "version=%.2f phase=%d wait=%.2f shrink=%.2f "
                    "start=%.2f finish=%.2f\n", VersionInfo.FortniteVersion, ActiveSafeZonePhase,
                    WaitDuration, ShrinkDuration, Indicator->SafeZoneStartShrinkTime,
                    Indicator->SafeZoneFinishShrinkTime);
            }
        }
    }

    bMovingCustomZone = TryPublishMovingZone();
    if (!bMovingCustomZone && VersionInfo.FortniteVersion >= 7.00 && FConfiguration::bLateGame &&
        FConfiguration::bCustomSafeZone)
    {
        ApplyCustomSafeZoneState(GameMode, "native-phase-change-fallback");
    }

    if (!bMovingCustomZone && VersionInfo.FortniteVersion < 7.00 && FConfiguration::bLateGame &&
        FConfiguration::bCustomSafeZone)
    {
        ApplyLegacyCustomSafeZoneAtTargetPhase(GameMode, ActiveSafeZonePhase);
    }
    else if (!bMovingCustomZone && VersionInfo.FortniteVersion < 7.00 &&
        FConfiguration::bLateGame &&
        (SafeZoneLoc.X != 0 || SafeZoneLoc.Y != 0 || SafeZoneLoc.Z != 0))
    {
        if (!ApplyLegacyFallbackSafeZonePlan(GameMode, ActiveSafeZonePhase))
        {
            if (GameMode->SafeZoneIndicator->HasNextCenter())
                GameMode->SafeZoneIndicator->NextCenter = SafeZoneLoc;
            if (GameMode->SafeZoneIndicator->HasLastCenter())
                GameMode->SafeZoneIndicator->LastCenter = SafeZoneLoc;
        }
    }

    if (FConfiguration::bLateGame && ActiveSafeZonePhase == FConfiguration::LateGameZone &&
        FConfiguration::bLateGameLongZone)
    {
        UFortGameStateComponent_BattleRoyaleGamePhaseLogic::SetSafeZonePaused(true);
    }

    if (ActiveSafeZonePhase > (FConfiguration::bLateGame.load()
            ? FConfiguration::LateGameZone.load() : 1))
    {
        for (auto& UncastedPlayer : GameMode->AlivePlayers)
        {
            auto PlayerController = (AFortPlayerControllerAthena*)UncastedPlayer;

            UFortQuestManager::TrySendStatEvent(PlayerController,
                EFortQuestObjectiveStatEvent::GetStormPhase(), 1, false);
        }
    }
}

int16_t WorldPlayerId = 0;
void AFortGameMode::HandleStartingNewPlayer_(UObject* Context, FFrame& Stack)
{
    AFortPlayerControllerAthena* NewPlayer;
    Stack.StepCompiledIn(&NewPlayer);
    Stack.IncrementCode();
    auto GameMode = (AFortGameMode*)Context;
    auto GameState = (AFortGameStateAthena*)GameMode->GameState;
    AFortPlayerStateAthena* PlayerState = (AFortPlayerStateAthena*)NewPlayer->PlayerState;
    const bool bIsBot = PlayerState && PlayerState->HasbIsABot() && PlayerState->bIsABot;
    const bool bRepairLateSeasonTeam = ShouldRepairLateSeasonTeams() && !bIsBot;
    uint8 ReservedLateSeasonTeam = 0;

    if (bRepairLateSeasonTeam)
    {
        auto Playlist = ResolveActivePlaylist(GameState);
        ReservedLateSeasonTeam = ReserveLateSeasonHumanTeam(
                GameMode, NewPlayer, PlayerState, Playlist);
        ApplyLateSeasonHumanTeam(GameState, NewPlayer, PlayerState, ReservedLateSeasonTeam,
            GLateSeasonHumanTeams.FirstTeam, false, "pre-native");
    }

    if (VersionInfo.FortniteVersion <= 2.5)
    {
        NewPlayer->QuickBars = UWorld::SpawnActor<AFortQuickBars>(FVector{});
        NewPlayer->QuickBars->SetOwner(NewPlayer);
    }

    if (!bRepairLateSeasonTeam && PlayerState->HasSquadId())
    {
        PlayerState->SquadId = PlayerState->TeamIndex - 3;
        PlayerState->OnRep_SquadId();
    }

    if (!bRepairLateSeasonTeam && GameState->HasGameMemberInfoArray())
    {
        auto Member = (FGameMemberInfo*)malloc(FGameMemberInfo::Size());
        memset((PBYTE)Member, 0, FGameMemberInfo::Size());

        Member->MostRecentArrayReplicationKey = -1;
        Member->ReplicationID = -1;
        Member->ReplicationKey = -1;
        Member->TeamIndex = PlayerState->TeamIndex;
        Member->SquadId = PlayerState->SquadId;
        Member->MemberUniqueId = PlayerState->HasUniqueID() ? PlayerState->UniqueID : PlayerState->UniqueId;

        auto& NewMember = GameState->GameMemberInfoArray.Members.Add(*Member, FGameMemberInfo::Size());
        GameState->GameMemberInfoArray.MarkItemDirty(NewMember);

        auto NotifyGameMemberAdded = (void(*)(AFortGameStateAthena*, uint8_t, uint8_t,
            FUniqueNetIdRepl*)) NotifyGameMemberAdded_;
        if (NotifyGameMemberAdded)
            NotifyGameMemberAdded(GameState, Member->SquadId, Member->TeamIndex, &Member->MemberUniqueId);

        free(Member);
    }

    if (!NewPlayer->WorldInventory)
    {
        NewPlayer->WorldInventory = UWorld::SpawnActor<AFortInventory>(
            NewPlayer->WorldInventoryClass, FVector{}, FRotator{}, NewPlayer);
        NewPlayer->WorldInventory->InventoryType = 0;
    }

    if (PlayerState->HasWorldPlayerId())
        PlayerState->WorldPlayerId = WorldPlayerId++;

    if (wcsstr(FConfiguration::Playlist, L"/Game/Athena/Playlists/Creative/Playlist_PlaygroundV2.Playlist_PlaygroundV2"))
        AFortAthenaCreativePortal::Create(NewPlayer);

    callOG(GameMode, Stack.GetCurrentNativeFunction(), HandleStartingNewPlayer, NewPlayer);

    if (bRepairLateSeasonTeam && IsSaneObject(NewPlayer) && NewPlayer->PlayerState)
    {
        GameState = (AFortGameStateAthena*)GameMode->GameState;
        PlayerState = (AFortPlayerStateAthena*)NewPlayer->PlayerState;
        const bool bAppliedTeam = ApplyLateSeasonHumanTeam(GameState, NewPlayer, PlayerState,
            ReservedLateSeasonTeam, GLateSeasonHumanTeams.FirstTeam, true, "post-native");
        if (bAppliedTeam)
        {
            UpsertLateSeasonGameMemberInfo(GameState, PlayerState);
            auto Playlist = ResolveActivePlaylist(GameState);
            ApplyLateSeasonDBNOSettings(GameMode, GameState, Playlist, "post-native");
        }
    }

    // Native startup and any late-season team repair are now complete, so the
    // Arena reporter snapshots the final authoritative identity/team values.
    ArenaTelemetry::RegisterPlayer(NewPlayer);

    return;
}

bool AFortGameMode::AssignCheatBotIsolatedTeam(AFortGameMode* GameMode,
    AFortPlayerControllerAthena* BotController, AActor* Instigator, uint8& OutTeamIndex)
{
    OutTeamIndex = 0;
    // Playlist-backed team graphs did not exist before FN 3.5.
    if (VersionInfo.FortniteVersion < 3.5 ||
        !IsSaneObject(GameMode) || !IsSaneObject(BotController))
    {
        return false;
    }

    auto RawPlayerState = BotController->PlayerState;
    if (!IsSaneObject(RawPlayerState))
        return false;

    auto PlayerState = RawPlayerState->Cast<AFortPlayerStateAthena>();
    auto GameState = GameMode->GameState;
    if (!IsSaneObject(PlayerState) || !IsSaneObject(GameState) || !PlayerState->HasTeamIndex())
    {
        return false;
    }

    std::array<bool, 256> UsedTeams{};
    auto MarkControllerTeam = [&](AActor* Actor)
        {
            if (!IsSaneObject(Actor) || (void*)Actor == (void*)BotController)
            {
                return;
            }

            auto Controller = Actor->Cast<AFortPlayerControllerAthena>();
            auto RawState = IsSaneObject(Controller) ? Controller->PlayerState : nullptr;
            auto State = IsSaneObject(RawState) ? RawState->Cast<AFortPlayerStateAthena>()
                : nullptr;
            if (IsSaneObject(State) && State->HasTeamIndex())
                UsedTeams[State->TeamIndex] = true;
        };
    if (GameMode->HasAlivePlayers())
    {
        for (auto Actor : GameMode->AlivePlayers)
            MarkControllerTeam(Actor);
    }
    if (GameMode->HasAliveBots())
    {
        for (auto Actor : GameMode->AliveBots)
            MarkControllerTeam(Actor);
    }
    if (GameState->HasPlayerArray())
    {
        for (auto State : GameState->PlayerArray)
        {
            if (IsSaneObject(State) && State != PlayerState && State->HasTeamIndex())
            {
                UsedTeams[State->TeamIndex] = true;
            }
        }
    }

    auto Playlist = GetPublishedPlaylist(GameState);
    const uint8 FirstTeam = GetPlaylistFirstTeam(Playlist);
    int32 LastTeamExclusive = 250;
    bool bHasActiveTeamBound = false;
    if (Playlist)
    {
        const int32 LastTeamOffset = (int32)Playlist->GetOffset("DefaultLastTeam");
        if (LastTeamOffset >= 0 && SDK::MemReadable((const uint8*)Playlist + LastTeamOffset,
                sizeof(uint8)))
        {
            const uint8 LastTeam = GetFromOffset<uint8>(Playlist, LastTeamOffset);
            if (LastTeam >= FirstTeam && LastTeam < 250)
            {
                LastTeamExclusive = (int32)LastTeam + 1;
                bHasActiveTeamBound = true;
            }
        }
    }

    int32 PlaylistTeamCount = GetLateSeasonIntProperty(Playlist, "MaxTeamCount", 0);
    int32 GameStateTeamCount = GetLateSeasonIntProperty(GameState, "TeamCount", 0);
    auto ApplyTeamCountBound = [&](int32 TeamCount)
        {
            if (TeamCount < 1 || TeamCount > 247)
                return;
            LastTeamExclusive = std::min<int32>(LastTeamExclusive, (int32)FirstTeam + TeamCount);
            bHasActiveTeamBound = true;
        };
    ApplyTeamCountBound(PlaylistTeamCount);
    ApplyTeamCountBound(GameStateTeamCount);
    if (!bHasActiveTeamBound && Playlist)
    {
        int32 TeamSize = Playlist->HasMaxSquadSize() ? Playlist->MaxSquadSize : 1;
        if (TeamSize < 1)
            TeamSize = 1;
        if (Playlist->HasMaxPlayers() && Playlist->MaxPlayers > 0)
        {
            const int32 DerivedTeamCount = (Playlist->MaxPlayers + TeamSize - 1) / TeamSize;
            ApplyTeamCountBound(DerivedTeamCount);
        }
    }
    if (!bHasActiveTeamBound || LastTeamExclusive <= FirstTeam)
    {
        SDK::DbgLog("[SpawnBot] no validated active team range first=%u "
            "playlistCount=%d gameStateCount=%d version=%.2f\n", (unsigned)FirstTeam,
            PlaylistTeamCount, GameStateTeamCount, VersionInfo.FortniteVersion);
        return false;
    }

    uint8 CandidateTeam = 0;
    UObject* CandidateTeamInfo = nullptr;
    const int32 TeamsOffset = (int32)GameState->GetOffset("Teams");
    if (TeamsOffset >= 0 && SDK::MemReadable((const uint8*)GameState + TeamsOffset,
            sizeof(TArray<UObject*>)))
    {
        auto& Teams = GetFromOffset<TArray<UObject*>>(GameState, TeamsOffset);
        if (Teams.Num() > 0 && Teams.Num() <= 256 && SDK::MemReadable(Teams.GetData(),
                sizeof(UObject*) * Teams.Num()))
        {
            for (auto TeamInfo : Teams)
            {
                if (!IsSaneObject(TeamInfo))
                    continue;
                const int32 TeamOffset = (int32)TeamInfo->GetOffset("Team");
                if (TeamOffset < 0 || !SDK::MemReadable((const uint8*)TeamInfo + TeamOffset,
                        sizeof(uint8)))
                {
                    continue;
                }

                const uint8 Team = GetFromOffset<uint8>(TeamInfo, TeamOffset);
                auto Members = GetLateSeasonTeamMembers(TeamInfo);
                if (Team >= FirstTeam && Team < LastTeamExclusive && !UsedTeams[Team] && Members &&
                    Members->Num() == 0 && (!CandidateTeam || Team < CandidateTeam))
                {
                    CandidateTeam = Team;
                    CandidateTeamInfo = TeamInfo;
                }
            }
        }
    }
    if (CandidateTeam < FirstTeam || !IsSaneObject(CandidateTeamInfo))
        return false;

    struct FObjectReferenceField
    {
        uint32 Offset = uint32(-1);
        bool bWeak = false;
    };

    auto ResolveObjectReferenceField = [](UObject* Owner, const char* Name,
            FObjectReferenceField& OutField)
        {
            OutField = {};
            if (!IsSaneObject(Owner))
            {
                return false;
            }

            auto Property = Owner->GetProperty(Name, 0x8010000);
            if (!Property || !SDK::MemReadable(Property, std::max<size_t>(
                        Offsets::Offset_Internal + sizeof(uint32),
                        Offsets::ElementSize + sizeof(uint32))))
            {
                return false;
            }

            uint64 FieldFlags = 0;
            if (VersionInfo.FortniteVersion >= 12.10)
            {
                if (!SDK::MemReadable((const uint8*)Property + 0x8, sizeof(void*)))
                {
                    return false;
                }
                auto FieldClass = GetFromOffset<void*>(Property, 0x8);
                if (!FieldClass || !SDK::MemReadable((const uint8*)FieldClass + 0x10,
                        sizeof(uint64)))
                {
                    return false;
                }
                FieldFlags = GetFromOffset<uint64>(FieldClass, 0x10);
            }
            else
            {
                if (!Property->Class || !SDK::MemReadable(Property->Class, sizeof(UClass)))
                {
                    return false;
                }
                FieldFlags = Property->Class->GetCastFlags();
            }

            constexpr uint64 ObjectReferenceFlags = 0x8010000;
            constexpr uint64 WeakObjectPropertyFlag = 0x8000000;
            if (!(FieldFlags & ObjectReferenceFlags))
                return false;

            const uint32 Offset = SDK::ReadPropertyOffset(GetFromOffset<uint32>(
                    Property, Offsets::Offset_Internal));
            const uint32 ElementSize = GetFromOffset<uint32>(Property, Offsets::ElementSize);
            const int32 OwnerSize = Owner->Class->GetPropertiesSize();
            if (Offset == uint32(-1) || ElementSize != sizeof(void*) || (OwnerSize > 0 &&
                    Offset + sizeof(void*) > (uint32)OwnerSize) || !SDK::MemReadable(
                    (const uint8*)Owner + Offset, sizeof(void*)))
            {
                return false;
            }

            OutField.Offset = Offset;
            OutField.bWeak = (FieldFlags & WeakObjectPropertyFlag) != 0;
            return true;
        };

    auto ReadObjectReference = [](UObject* Owner, const FObjectReferenceField& Field,
            UObject*& OutObject)
        {
            OutObject = nullptr;
            if (!IsSaneObject(Owner) || Field.Offset == uint32(-1) || !SDK::MemReadable(
                    (const uint8*)Owner + Field.Offset, sizeof(void*)))
            {
                return false;
            }

            if (Field.bWeak)
            {
                const auto Weak = GetFromOffset<TWeakObjectPtr<UObject>>(Owner, Field.Offset);
                OutObject = Weak.Get();
            }
            else
            {
                OutObject = GetFromOffset<UObject*>(Owner, Field.Offset);
            }
            return !OutObject || IsSaneObject(OutObject);
        };

    auto WriteObjectReference = [](UObject* Owner, const FObjectReferenceField& Field,
            UObject* Value)
        {
            if (!IsSaneObject(Owner) || Field.Offset == uint32(-1) || !SDK::MemReadable(
                    (const uint8*)Owner + Field.Offset, sizeof(void*)))
            {
                return false;
            }

            if (Field.bWeak)
            {
                GetFromOffset<TWeakObjectPtr<UObject>>(Owner, Field.Offset) =
                    TWeakObjectPtr<UObject>(Value);
            }
            else
            {
                GetFromOffset<UObject*>(Owner, Field.Offset) = Value;
            }
            return true;
        };

    FObjectReferenceField PlayerTeamField{};
    const bool bCanReadPlayerTeam = ResolveObjectReferenceField(
        PlayerState, "PlayerTeam", PlayerTeamField);
    FObjectReferenceField PlayerTeamPrivateField{};
    FObjectReferenceField TeamPrivateInfoField{};
    const bool bCanReadPlayerTeamPrivate = ResolveObjectReferenceField(
            PlayerState, "PlayerTeamPrivate", PlayerTeamPrivateField);
    const bool bCanReadTeamPrivateInfo = ResolveObjectReferenceField(
            CandidateTeamInfo, "PrivateInfo", TeamPrivateInfoField);
    UObject* OriginalPlayerTeam = nullptr;
    const bool bReadOriginalPlayerTeam = bCanReadPlayerTeam && ReadObjectReference(
            PlayerState, PlayerTeamField, OriginalPlayerTeam);
    UObject* OriginalPlayerTeamPrivate = nullptr;
    const bool bReadOriginalPlayerTeamPrivate = bCanReadPlayerTeamPrivate && ReadObjectReference(
            PlayerState, PlayerTeamPrivateField, OriginalPlayerTeamPrivate);
    UObject* CandidatePrivateInfo = nullptr;
    const bool bReadCandidatePrivateInfo = bCanReadTeamPrivateInfo && ReadObjectReference(
            CandidateTeamInfo, TeamPrivateInfoField, CandidatePrivateInfo) &&
        IsSaneObject(CandidatePrivateInfo);
    const uint8 OriginalTeamIndex = PlayerState->TeamIndex;
    const uint8 OriginalSquadId = PlayerState->HasSquadId() ? PlayerState->SquadId : 0;
    auto OriginalTeamMembers = GetLateSeasonTeamMembers(OriginalPlayerTeam);
    const bool bWasInOriginalTeam = OriginalTeamMembers &&
        OriginalTeamMembers->Contains((AActor*)BotController);
    auto OriginalPlayerState = PlayerState;
    auto OriginalPawn = BotController->Pawn;

    auto TeamGraphMatches = [&]()
        {
            if (!IsSaneObject(BotController) || BotController->Pawn != OriginalPawn ||
                !IsSaneObject(OriginalPawn) || BotController->PlayerState != OriginalPlayerState)
            {
                return false;
            }

            PlayerState = BotController->PlayerState->Cast<AFortPlayerStateAthena>();
            auto Members = GetLateSeasonTeamMembers(CandidateTeamInfo);
            if (!IsSaneObject(PlayerState) || !PlayerState->HasTeamIndex() ||
                PlayerState->TeamIndex != CandidateTeam || !Members ||
                !Members->Contains((AActor*)BotController))
            {
                return false;
            }

            if (bCanReadPlayerTeam)
            {
                UObject* CurrentPlayerTeam = nullptr;
                if (!ReadObjectReference(PlayerState, PlayerTeamField, CurrentPlayerTeam) ||
                    CurrentPlayerTeam != CandidateTeamInfo)
                {
                    return false;
                }
            }
            if (bReadCandidatePrivateInfo && bCanReadPlayerTeamPrivate)
            {
                UObject* CurrentPlayerTeamPrivate = nullptr;
                if (!ReadObjectReference(PlayerState, PlayerTeamPrivateField,
                        CurrentPlayerTeamPrivate) || CurrentPlayerTeamPrivate !=
                        CandidatePrivateInfo)
                {
                    return false;
                }
            }
            return true;
        };

    auto TeamGraphChanged = [&]()
        {
            if (!IsSaneObject(BotController) || BotController->PlayerState != OriginalPlayerState ||
                BotController->Pawn != OriginalPawn)
            {
                return true;
            }
            PlayerState = BotController->PlayerState->Cast<AFortPlayerStateAthena>();
            if (!IsSaneObject(PlayerState) || !PlayerState->HasTeamIndex() ||
                PlayerState->TeamIndex != OriginalTeamIndex)
            {
                return true;
            }
            auto Members = GetLateSeasonTeamMembers(CandidateTeamInfo);
            if (Members && Members->Contains((AActor*)BotController))
            {
                return true;
            }
            auto CurrentOriginalMembers = GetLateSeasonTeamMembers(OriginalPlayerTeam);
            const bool bCurrentlyInOriginalTeam = CurrentOriginalMembers &&
                CurrentOriginalMembers->Contains((AActor*)BotController);
            if (bCurrentlyInOriginalTeam != bWasInOriginalTeam)
                return true;
            if (bReadOriginalPlayerTeam)
            {
                UObject* CurrentPlayerTeam = nullptr;
                if (!ReadObjectReference(PlayerState, PlayerTeamField, CurrentPlayerTeam) ||
                    CurrentPlayerTeam != OriginalPlayerTeam)
                {
                    return true;
                }
            }
            if (bReadOriginalPlayerTeamPrivate)
            {
                UObject* CurrentPlayerTeamPrivate = nullptr;
                if (!ReadObjectReference(PlayerState, PlayerTeamPrivateField,
                        CurrentPlayerTeamPrivate) || CurrentPlayerTeamPrivate !=
                        OriginalPlayerTeamPrivate)
                {
                    return true;
                }
            }
            return false;
        };

    auto FinalizeTeamAssignment = [&](const char* Method)
        {
            if (!TeamGraphMatches())
                return false;

            RemoveLateSeasonMemberFromOtherTeams(GameState, CandidateTeamInfo,
                (AActor*)BotController);
            if (!TeamGraphMatches())
                return false;

            if (PlayerState->HasSquadId())
            {
                PlayerState->SquadId = CandidateTeam >= FirstTeam
                    ? (uint8)(CandidateTeam - FirstTeam) : 0;
                PlayerState->OnRep_SquadId();
                VersionFeatureAdapter::MarkReplicatedPropertyDirty(PlayerState, L"SquadId");
            }
            VersionFeatureAdapter::MarkReplicatedPropertyDirty(PlayerState, L"TeamIndex");
            VersionFeatureAdapter::MarkReplicatedPropertyDirty(PlayerState, L"PlayerTeam");
            VersionFeatureAdapter::MarkReplicatedPropertyDirty(PlayerState, L"PlayerTeamPrivate");
            PlayerState->ForceNetUpdate();
            BotController->ForceNetUpdate();
            GameState->ForceNetUpdate();
            OutTeamIndex = CandidateTeam;
            SDK::DbgLog("[SpawnBot] isolated team assigned bot=%p team=%u "
                "method=%s version=%.2f\n", (void*)BotController, (unsigned)CandidateTeam, Method,
                VersionInfo.FortniteVersion);
            return true;
        };

    constexpr uint64 CPF_Parm = 0x80;
    constexpr uint64 CPF_OutParm = 0x100;
    constexpr uint64 CPF_ReturnParm = 0x400;
    auto IsInputParam = [&](const UFunction::ParamNamed* Param, uint32 Offset, uint32 Size)
        {
            return Param && Param->Offset == Offset && Param->ElementSize == Size &&
                (Param->PropertyFlags & CPF_Parm) && !(Param->PropertyFlags &
                    (CPF_OutParm | CPF_ReturnParm));
        };

    constexpr uint32 ChangeTeamParamsSize = 0x38;
    auto Library = UFortKismetLibrary::GetDefaultObj();
    auto ChangeTeamFunction = IsSaneObject((UObject*)Library) ? Library->GetFunction("ChangeTeam")
            : nullptr;
    bool bChangeTeamSchemaValid = false;
    if (ChangeTeamFunction)
    {
        const auto Params = ChangeTeamFunction->GetParamsNamed();
        const UFunction::ParamNamed* PlayerParam = nullptr;
        const UFunction::ParamNamed* InstigatorParam = nullptr;
        const UFunction::ParamNamed* TeamParam = nullptr;
        const UFunction::ParamNamed* TagsParam = nullptr;
        for (const auto& Param : Params.NameOffsetMap)
        {
            if (Param.Name == "PlayerToSwitch")
                PlayerParam = &Param;
            else if (Param.Name == "Instigator")
                InstigatorParam = &Param;
            else if (Param.Name == "NewTeam")
                TeamParam = &Param;
            else if (Param.Name == "ChangeTeamTags")
                TagsParam = &Param;
        }
        bChangeTeamSchemaValid = Params.NameOffsetMap.size() == 4 &&
            IsInputParam(PlayerParam, 0x00, sizeof(AActor*)) &&
            IsInputParam(InstigatorParam, 0x08, sizeof(AActor*)) &&
            IsInputParam(TeamParam, 0x10, sizeof(uint8)) && IsInputParam(TagsParam, 0x18,
                sizeof(FGameplayTagContainer)) && Params.Size == ChangeTeamParamsSize &&
            ChangeTeamFunction->GetPropertiesSize() == ChangeTeamParamsSize;
        if (!bChangeTeamSchemaValid)
        {
            SDK::DbgLog("[SpawnBot] native ChangeTeam schema rejected "
                "function=%p size=0x%X fields=%d version=%.2f\n", (void*)ChangeTeamFunction,
                Params.Size, (int)Params.NameOffsetMap.size(), VersionInfo.FortniteVersion);
        }
    }

    auto InvokeChangeTeam = [&](AActor* PlayerToSwitch, const char* TargetKind)
        {
            if (!bChangeTeamSchemaValid || !IsSaneObject(PlayerToSwitch))
            {
                return false;
            }

            std::array<uint8, ChangeTeamParamsSize> ParamMemory{};
            AActor* ChangeInstigator = IsSaneObject(Instigator) ? Instigator : PlayerToSwitch;
            memcpy(ParamMemory.data() + 0x00, &PlayerToSwitch, sizeof(PlayerToSwitch));
            memcpy(ParamMemory.data() + 0x08, &ChangeInstigator, sizeof(ChangeInstigator));
            memcpy(ParamMemory.data() + 0x10, &CandidateTeam, sizeof(CandidateTeam));
            Library->ProcessEvent(ChangeTeamFunction, ParamMemory.data());
            const bool bApplied = TeamGraphMatches();
            SDK::DbgLog("[SpawnBot] native ChangeTeam target=%s bot=%p "
                "requested=%u applied=%d mutated=%d version=%.2f\n", TargetKind,
                (void*)BotController, (unsigned)CandidateTeam, (int)bApplied,
                (int)TeamGraphChanged(), VersionInfo.FortniteVersion);
            return bApplied;
        };

    auto BotPawn = BotController->Pawn ? BotController->Pawn->Cast<AFortPlayerPawnAthena>()
        : nullptr;
    bool bGraphMutated = false;
    if (InvokeChangeTeam((AActor*)BotController, "controller"))
    {
        if (FinalizeTeamAssignment("ChangeTeam(controller)"))
            return true;
        bGraphMutated = true;
    }
    bGraphMutated = bGraphMutated || TeamGraphChanged();

    // ServerSetTeam is a WithValidation client->server RPC, and it rejects a connectionless synthetic controller.

    if (!bGraphMutated && InvokeChangeTeam((AActor*)BotPawn, "pawn"))
    {
        if (FinalizeTeamAssignment("ChangeTeam(pawn)"))
            return true;
        bGraphMutated = true;
    }
    bGraphMutated = bGraphMutated || TeamGraphChanged();

    auto ApplyReflectedTeamGraph = [&]()
        {
            if (!IsSaneObject(BotController) || BotController->PlayerState != OriginalPlayerState ||
                BotController->Pawn != OriginalPawn || !IsSaneObject(OriginalPlayerState) ||
                !IsSaneObject(OriginalPawn) || !bCanReadPlayerTeam || !bReadOriginalPlayerTeam ||
                !bCanReadPlayerTeamPrivate || !bReadOriginalPlayerTeamPrivate ||
                !bReadCandidatePrivateInfo)
            {
                return false;
            }

            auto CandidateMembers = GetLateSeasonTeamMembers(CandidateTeamInfo);
            if (!CandidateMembers)
                return false;

            RemoveLateSeasonMemberFromOtherTeams(GameState, CandidateTeamInfo,
                (AActor*)BotController);
            PlayerState->TeamIndex = CandidateTeam;
            if (PlayerState->HasSquadId())
            {
                PlayerState->SquadId = CandidateTeam >= FirstTeam
                    ? (uint8)(CandidateTeam - FirstTeam) : 0;
            }
            const bool bWroteTeam = WriteObjectReference(PlayerState, PlayerTeamField,
                CandidateTeamInfo);
            const bool bWrotePrivate = WriteObjectReference(PlayerState, PlayerTeamPrivateField,
                CandidatePrivateInfo);
            if (!CandidateMembers->Contains((AActor*)BotController))
            {
                CandidateMembers->Add((AActor*)BotController);
            }

            bool bApplied = bWroteTeam && bWrotePrivate && TeamGraphMatches();
            if (!bApplied)
            {
                RemoveLateSeasonMemberFromOtherTeams(GameState, nullptr, (AActor*)BotController);
                PlayerState->GetTeamIndex() = OriginalTeamIndex;
                if (PlayerState->HasSquadId())
                    PlayerState->GetSquadId() = OriginalSquadId;
                WriteObjectReference(PlayerState, PlayerTeamField, OriginalPlayerTeam);
                WriteObjectReference(PlayerState, PlayerTeamPrivateField,
                    OriginalPlayerTeamPrivate);
                if (bWasInOriginalTeam && OriginalTeamMembers && !OriginalTeamMembers->Contains(
                        (AActor*)BotController))
                {
                    OriginalTeamMembers->Add((AActor*)BotController);
                }
                return false;
            }

            auto CallNoParameterRepNotify = [&](const char* FunctionName)
                {
                    auto Function = PlayerState->GetFunction(FunctionName);
                    if (!Function)
                        return;
                    const auto Params = Function->GetParamsNamed();
                    if (Params.NameOffsetMap.empty() && Params.Size == 0 &&
                        Function->GetPropertiesSize() == 0)
                    {
                        PlayerState->ProcessEvent(Function, nullptr);
                    }
                };
            CallNoParameterRepNotify("OnRep_PlayerTeam");
            CallNoParameterRepNotify("OnRep_PlayerTeamPrivate");

            auto OnRepTeamIndex = PlayerState->GetFunction("OnRep_TeamIndex");
            if (OnRepTeamIndex)
            {
                const auto Params = OnRepTeamIndex->GetParamsNamed();
                if (Params.NameOffsetMap.empty() && Params.Size == 0 &&
                    OnRepTeamIndex->GetPropertiesSize() == 0)
                {
                    PlayerState->ProcessEvent(OnRepTeamIndex, nullptr);
                }
                else if (Params.NameOffsetMap.size() == 1 && IsInputParam(
                        &Params.NameOffsetMap[0], 0, sizeof(uint8)) &&
                    Params.Size == sizeof(uint8) && OnRepTeamIndex->GetPropertiesSize() ==
                        sizeof(uint8))
                {
                    uint8 PreviousTeam = OriginalTeamIndex;
                    PlayerState->ProcessEvent(OnRepTeamIndex, &PreviousTeam);
                }
            }
            return TeamGraphMatches();
        };

    if (!bGraphMutated && ApplyReflectedTeamGraph() && FinalizeTeamAssignment("reflected graph"))
    {
        return true;
    }

    RemoveLateSeasonMemberFromOtherTeams(GameState, nullptr, (AActor*)BotController);
    SDK::DbgLog("[SpawnBot] isolated team assignment failed bot=%p "
        "requested=%u nativeMutated=%d version=%.2f\n", (void*)BotController,
        (unsigned)CandidateTeam, (int)bGraphMutated, VersionInfo.FortniteVersion);
    return false;
}

uint8_t AFortGameMode::PickTeam(AFortGameMode* GameMode, uint8_t PreferredTeam,
    AFortPlayerControllerAthena* Controller)
{
    if (!GameMode->HasWarmupRequiredPlayerCount())
        return 0;

    auto Playlist = VersionInfo.FortniteVersion >= 3.5 && GameMode->HasWarmupRequiredPlayerCount()
        ? GetPublishedPlaylist((AFortGameStateAthena*)GameMode->GameState) : nullptr;

    if (ShouldRepairLateSeasonTeams() && Controller && Controller->PlayerState)
    {
        auto PlayerState = (AFortPlayerStateAthena*)Controller->PlayerState;
        const uint8 AssignedTeam = ReserveLateSeasonHumanTeam(
            GameMode, Controller, PlayerState, Playlist);
        printf("Picked repaired team %d %d\n", AssignedTeam, Playlist && Playlist->HasMaxSquadSize()
                ? Playlist->MaxSquadSize : 1);
        return AssignedTeam;
    }

    uint8_t ret = CurrentTeam;

    if (wcscmp(FConfiguration::Playlist, L"/DurianPlaylist/Playlist/Playlist_Durian.Playlist_Durian") == 0)
    {
        CurrentTeam++;
        return ret;
    }

    printf("Picked team %d %d\n", ret, Playlist ? Playlist->MaxSquadSize : 1);
    if (bIsLargeTeamGame)
    {
        if (CurrentTeam == 4)
            CurrentTeam = 3;
        else
            CurrentTeam = 4;
    }
    else
    {
        if (++PlayersOnCurTeam >= (Playlist ? Playlist->MaxSquadSize : 1))
        {
            CurrentTeam++;
            PlayersOnCurTeam = 0;
        }
    }

    return ret;
}

bool AFortGameMode::StartAircraftPhase(AFortGameMode* GameMode, char a2)
{
    auto World = UWorld::GetWorld();
    auto GameState = (AFortGameStateAthena*)GameMode->GameState;
    const uint8 PreviousGamePhase = GameState ? GameState->GamePhase : 0;
    const auto PolicyPlaylist = ResolveSupplyDropPlaylist(World);
    const bool bSkipAircraft = PolicyPlaylist && PolicyPlaylist->HasbSkipAircraft() &&
        PolicyPlaylist->bSkipAircraft;
    const bool bBeforeAircraft = !GameState || !GameState->HasGamePhase() || GameState->GamePhase <
            (uint8)EAthenaGamePhase::Aircraft;
    const bool bChapterOnePolicyManagedStart = VersionInfo.FortniteVersion < 11.00 &&
        bBeforeAircraft && !bSkipAircraft && IsAuthoritativeBusPolicySelection();

    if (bChapterOnePolicyManagedStart)
    {
        auto& State = GGameplayConfigurationPolicyState;
        const bool bAuthorized = State.World.Get() == World && State.GameState.Get() == GameState &&
            State.bAircraftStartRequested;
        if (!bAuthorized)
        {
            if (!State.bLoggedBlockedAircraftStart)
            {
                State.bLoggedBlockedAircraftStart = true;
                SDK::DbgLog("[GameplayPolicy] blocked premature "
                    "Chapter 1 aircraft start\n");
            }
            return false;
        }
    }

    GLegacyCustomZoneAppliedWorld = World;
    GLegacyCustomZoneAppliedIndicator = nullptr;
    GLegacyCustomZoneAppliedPhase = -1;
    ResetLegacyFallbackSafeZonePlan();

    if (!FConfiguration::bCustomSafeZone)
        SafeZoneLoc = FVector{};

    if (FConfiguration::bCustomSafeZone && GameState && GameState->HasMapInfo() && GameState->MapInfo)
        GUI::ResolveCustomSafeZoneForMap(GameState->MapInfo);

    EnsureLegacyLateGameSafeZoneLocations(GameMode);
    HydrateLegacyNativeSafeZoneDurations(GameMode, GameState);
    TickSupplyDropSuppression();

    if (GameState && PreviousGamePhase <(uint8)EAthenaGamePhase::Aircraft)
    {
        AFortPlayerControllerAthena::BeginAircraftInventoryCleanupForMatch(GameState);

        for (auto& Player : GameMode->AlivePlayers)
        {
            AFortPlayerControllerAthena::ClearWarmupShieldForAircraft(
                    (AFortPlayerControllerAthena*)Player, "legacy-phase-before");
        }
    }

    auto Ret = StartAircraftPhaseOG(GameMode, a2);

    const bool bAircraftPhaseObserved = GameState && GameState->GamePhase >=
            (uint8)EAthenaGamePhase::Aircraft;
    if (bChapterOnePolicyManagedStart && !Ret && !bAircraftPhaseObserved)
    {
        GGameplayConfigurationPolicyState.bAircraftStartRequested = false;
        SDK::DbgLog("[GameplayPolicy] Chapter 1 aircraft start "
            "was not accepted; retrying\n");
        return Ret;
    }

    if (GameState && GameState->GamePhase == (uint8)EAthenaGamePhase::Aircraft)
    {
        for (auto& Player : GameMode->AlivePlayers)
        {
            auto PlayerController = (AFortPlayerControllerAthena*)Player;

            AFortPlayerControllerAthena::ClearWarmupShieldForAircraft(PlayerController,
                    "legacy-phase-after");
            AFortPlayerControllerAthena::ClearDroppableInventoryForAircraft(PlayerController,
                    "legacy-phase");
        }
    }

    TickSupplyDropSuppression(true);

    if (VersionInfo.FortniteVersion < 7.00 && FConfiguration::bCustomSafeZone)
        EnsureLegacyLateGameSafeZoneLocations(GameMode);

    const auto Playlist = VersionInfo.FortniteVersion >= 3.5 &&
        GameMode->HasWarmupRequiredPlayerCount() ? ResolveActivePlaylist(GameState) : nullptr;
    if constexpr (FConfiguration::WebhookURL && *FConfiguration::WebhookURL)
    {
        auto curl = curl_easy_init();

        curl_easy_setopt(curl, CURLOPT_URL, FConfiguration::WebhookURL);
        curl_slist* headers = curl_slist_append(NULL, "Content-Type: application/json");
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

        char version[6];

        sprintf_s(version,
            VersionInfo.FortniteVersion >= 5.00 || VersionInfo.FortniteVersion < 1.2 ? "%.2f" : "%.1f",
            VersionInfo.FortniteVersion);

        auto payload = UEAllocatedString("{\"embeds\": [{\"title\": \"Match has started!\", \"fields\": [{\"name\":\"Version\",\"value\":\"") + version + "\"}, {\"name\":\"Playlist\",\"value\":\"" + (Playlist ? Playlist->PlaylistName.ToString() : "Playlist_DefaultSolo") + "\"},{\"name\":\"Players\",\"value\":\"" + std::to_string(GameMode->AlivePlayers.Num()).c_str() + "\"}], \"color\": " + "\"7237230\", \"footer\": {\"text\":\"Magnesium\", \"icon_url\":\"https://cdn.discordapp.com/attachments/1341168629378584698/1436803905119064105/L0WnFa.png.png?ex=6910ef69&is=690f9de9&hm=01a0888b46647959b38ee58df322048ab49e2a5a678e52d4502d9c5e3978d805&\"}, \"timestamp\":\"" + iso8601() + "\"}] }";

        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());

        curl_easy_perform(curl);

        curl_easy_cleanup(curl);
    }
    GUI::gsStatus = StartedMatch;

    if (FConfiguration::bAutoStartEvent)
    {
        FConfiguration::EventStartBaseTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
        FConfiguration::bEventStarted = false;
        printf("[Events] Auto-start event being called. Will begin in %.1f seconds.\n",
            FConfiguration::EventStartTime.load());
    }

    // credit to heliato
    if (FConfiguration::bJoinInProgress || (Playlist && (Playlist->HasbAllowJoinInProgress() ? Playlist->bAllowJoinInProgress : false)))
        *(bool*)(uint64_t(&GameMode->WarmupRequiredPlayerCount) - 4) = false;

    if (FConfiguration::bLateGame && VersionInfo.FortniteVersion < 25.20)
    {
        auto Aircraft = GameState->HasAircrafts() ? (GameState->Aircrafts.Num() > 0 ? GameState->Aircrafts[0] : nullptr) : GameState->Aircraft;

        if (!Aircraft)
            return Ret;

        FVector Loc;
        const int AnchorIndex = CustomSafeZoneRuntime::ResolveRuntimeStartPhase() - 1;
        const int PreviewIndex = AnchorIndex + 1;
        const bool bHasAnchorLocation = GameMode->SafeZoneLocations.IsValidIndex(AnchorIndex);

        if (!bHasAnchorLocation)
        {
            if (VersionInfo.FortniteVersion < 6.00 && !UsesLegacySafeZoneLocFallback())
            {
                SDK::DbgLog("[SafeZone] pre-S6 aircraft started without four native locations\n");
                return Ret;
            }

            if (!FindLegacyLateGameSafeZoneCenter(Loc))
                return Ret;
            SafeZoneLoc = Loc;
            if (!FConfiguration::bCustomSafeZone && VersionInfo.FortniteVersion < 7.00)
            {
                BuildLegacyFallbackSafeZonePlan(GameMode, Loc);
            }
        }
        else
        {
            Loc = GameMode->SafeZoneLocations.Get(AnchorIndex, FVector::Size());

            if (!FConfiguration::bCustomSafeZone && VersionInfo.FortniteVersion < 7.00 &&
                !GameMode->SafeZoneLocations.IsValidIndex(PreviewIndex))
            {
                SafeZoneLoc = Loc;
                BuildLegacyFallbackSafeZonePlan(GameMode, Loc);
            }
        }

        if (FConfiguration::bCustomSafeZone)
        {
            const auto LegacyCustomZone = FConfiguration::GetLegacyCustomSafeZoneNodeSnapshot();
            Loc = FVector(LegacyCustomZone.Center);
            if (CustomSafeZoneRuntime::IsMovingModeRequested())
            {
                float SourceRadius = 0.f;
                CustomSafeZoneRuntime::TryGetSourceCircle(World,
                    GameState && GameState->HasMapInfo() ? GameState->MapInfo : nullptr,
                    Loc, SourceRadius, GameMode->SafeZoneLocations.Num(),
                    VersionInfo.FortniteVersion >= 21.10 ||
                        HasNativeMovingSafeZonePhasePublisher());
            }
            if (VersionInfo.FortniteVersion >= 7.00)
                SafeZoneLoc = Loc;
        }

        SDK::DbgLog(
            "[LateGame] aircraft zone anchor version=%.2f phase=%d loc=(%.1f, %.1f, %.1f) locations=%d fallback=%d custom=%d\n",
            VersionInfo.FortniteVersion, FConfiguration::LateGameZone.load(),
            Loc.X, Loc.Y, Loc.Z, GameMode->SafeZoneLocations.Num(), (int)!SafeZoneLoc.IsZero(),
            (int)FConfiguration::bCustomSafeZone.load());

        if (FConfiguration::bMovingBus)
        {
            bool IsSmallZone = FConfiguration::IsS27() ? GameMode->GetLateSafeZoneIndex() > 3 : GameMode->GetLateSafeZoneIndex() > 4;

            if (GameState->HasDefaultParachuteDeployTraceForGroundDistance())
            {
                GameState->DefaultParachuteDeployTraceForGroundDistance = 2500.f;
            }

            if (Aircraft->HasFlightInfo())
            {
                Aircraft->FlightInfo.FlightStartLocation = Loc;
                Aircraft->FlightInfo.FlightStartLocation.Z = 25000.f;
                Aircraft->FlightInfo.FlightSpeed /= IsSmallZone ? 10 : 5;
                Aircraft->FlightInfo.TimeTillFlightEnd = 10.f;
                Aircraft->FlightInfo.TimeTillDropStart = 0.f;
                Aircraft->FlightInfo.TimeTillDropEnd = 10.f ;
            }
            else
            {
                Aircraft->FlightSpeed /= IsSmallZone ? 10 : 5;

                Aircraft->FlightStartLocation = Loc;
                Aircraft->FlightStartLocation.Z = 25000.f;

                if (Aircraft->HasTimeTillFlightEnd())
                {
                    Aircraft->TimeTillFlightEnd = 10.f;
                    Aircraft->TimeTillDropEnd = 10.f ;
                    Aircraft->TimeTillDropStart = 0.f;
                }
            }
        }
        else
        {
            Loc.Z = 17500.f;

            if (GameState->HasDefaultParachuteDeployTraceForGroundDistance())
            {
                GameState->DefaultParachuteDeployTraceForGroundDistance = 2500.f;
            }

            if (Aircraft->HasFlightInfo())
            {
                Aircraft->FlightInfo.FlightSpeed = 0.f;

                Aircraft->FlightInfo.FlightStartLocation = Loc;

                Aircraft->FlightInfo.TimeTillFlightEnd = 7.f;
                Aircraft->FlightInfo.TimeTillDropEnd = 7.f;
                Aircraft->FlightInfo.TimeTillDropStart = 0.f;
            }
            else
            {
                Aircraft->FlightSpeed = 0.f;

                Aircraft->FlightStartLocation = Loc;
            }

            if (Aircraft->HasTimeTillFlightEnd())
            {
                Aircraft->TimeTillFlightEnd = 7.f;
                Aircraft->TimeTillDropEnd = 7.f;
                Aircraft->TimeTillDropStart = 0.f;
            }
        }

        Aircraft->DropStartTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
        Aircraft->DropEndTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld()) + 7.f;
        Aircraft->FlightStartTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld());
        Aircraft->FlightEndTime = (float)UGameplayStatics::GetTimeSeconds(UWorld::GetWorld()) + 7.f;
    }

    return Ret;
}

void AFortGameMode::OnAircraftExitedDropZone_(UObject* Context, FFrame& Stack)
{
    AFortAthenaAircraft* Aircraft;
    Stack.StepCompiledIn(&Aircraft);
    Stack.IncrementCode();

    auto GameMode = (AFortGameMode*)Context;
    auto GameState = (AFortGameStateAthena*)GameMode->GameState;

    for (auto& Player : GameMode->AlivePlayers)
    {
        auto PlayerController = (AFortPlayerControllerAthena*)Player;
        if (PlayerController && PlayerController->IsInAircraft())
        {
            AFortPlayerControllerAthena::ClearDroppableInventoryForAircraft(
                    PlayerController, "drop-zone-exit", true);
        }
    }

    if (FConfiguration::bLateGame)
    {
        static auto CompClass = FindClass("FortControllerComponent_Aircraft");

        if (CompClass)
        {
            for (auto& Player : GameMode->AlivePlayers)
            {
                if (((AFortPlayerControllerAthena*)Player)->IsInAircraft())
                {
                    ((AFortPlayerControllerAthena*)Player)->GetAircraftComponent()->ServerAttemptAircraftJump(FRotator{});
                }
            }
        }
        else
        {
            for (auto& Player : GameMode->AlivePlayers)
            {
                if (((AFortPlayerControllerAthena*)Player)->IsInAircraft())
                {
                    ((AFortPlayerControllerAthena*)Player)->ServerAttemptAircraftJump(FRotator{});
                }
            }
        }
    }

    // Through Season 6 the native OnAircraftExitedDropZone must see the Aircraft phase to arm SafeZoneInsideChecks.
    const bool bDeferLegacyLateGamePhase =
        FConfiguration::bLateGame && VersionInfo.FortniteVersion < 7.00;
    const auto PreviousGamePhase = GameState->GamePhase;

    if (FConfiguration::bLateGame && !bDeferLegacyLateGamePhase)
    {
        GameState->GamePhase = 4;
        GameState->GamePhaseStep = 7;
        GameState->OnRep_GamePhase(3);
    }

    HydrateLegacyNativeSafeZoneDurations(GameMode, GameState);
    callOG(GameMode, Stack.GetCurrentNativeFunction(), OnAircraftExitedDropZone, Aircraft);

    if (bDeferLegacyLateGamePhase && GameState->GamePhase != 4)
    {
        GameState->GamePhase = 4;
        GameState->OnRep_GamePhase(PreviousGamePhase);
    }

    if (bDeferLegacyLateGamePhase)
    {
        GameState->GamePhaseStep = 7;
        float SafeZonesStartTime = -1.f;
        if (GameState->HasSafeZonesStartTime())
        {
            SafeZonesStartTime = (float)UGameplayStatics::GetTimeSeconds(GameState);
            GameState->SafeZonesStartTime = SafeZonesStartTime;
        }

        SDK::DbgLog("[SafeZone] legacy lategame aircraft-exit phase %d -> %d step=%d start=%.2f indicator=%p active=%d effect=%p\n",
            (int)PreviousGamePhase, (int)GameState->GamePhase, (int)GameState->GamePhaseStep,
            SafeZonesStartTime,
            (void*)(GameMode->HasSafeZoneIndicator() ? GameMode->SafeZoneIndicator : nullptr),
            (int)(GameMode->HasbSafeZoneActive() ? GameMode->bSafeZoneActive : false),
            (void*)(GameMode->HasGE_OutsideSafeZone() ? GameMode->GE_OutsideSafeZone : nullptr));
    }
}

AFortSafeZoneIndicator* SetupSafeZoneIndicator(AFortGameMode* GameMode)
{
    // thanks heliato
    auto GameState = (AFortGameStateAthena*)GameMode->GameState;

    if (!GameMode->SafeZoneIndicator)
    {
        AFortSafeZoneIndicator* SafeZoneIndicator = UWorld::SpawnActor<AFortSafeZoneIndicator>(GameMode->SafeZoneIndicatorClass, FVector{});

        if (SafeZoneIndicator)
        {
            if (FConfiguration::bCustomSafeZone && GameState->HasMapInfo())
                GUI::ResolveCustomSafeZoneForMap(GameState->MapInfo);
            const auto LegacyCustomZone = FConfiguration::GetLegacyCustomSafeZoneNodeSnapshot();
            FFortSafeZoneDefinition& SafeZoneDefinition = GameState->MapInfo->SafeZoneDefinition;
            float SafeZoneCount = SafeZoneDefinition.Count.Evaluate();

            auto& Array = SafeZoneIndicator->HasSafeZonePhases() ? SafeZoneIndicator->SafeZonePhases : Phases;
            const bool bUsesStableProcessArray = &Array == &Phases;
            GManagedSafeZonePhasesWorld = TWeakObjectPtr<UWorld>{};
            GManagedSafeZonePhasesMapInfo = TWeakObjectPtr<AFortAthenaMapInfo>{};

            if (Array.IsValid())
                Array.Free();

            const float Time = (float)UGameplayStatics::GetTimeSeconds(GameState);

            const bool bMovingCustomZone = CustomSafeZoneRuntime::IsMovingModeRequested();
            for (float i = 0; i < SafeZoneCount; i++)
            {
                auto PhaseInfo = (FFortSafeZonePhaseInfo*)malloc(FFortSafeZonePhaseInfo::Size());
                memset((PBYTE)PhaseInfo, 0, FFortSafeZonePhaseInfo::Size());

                PhaseInfo->Radius = SafeZoneDefinition.Radius.Evaluate(i);
                PhaseInfo->WaitTime = SafeZoneDefinition.WaitTime.Evaluate(i);
                PhaseInfo->ShrinkTime = SafeZoneDefinition.ShrinkTime.Evaluate(i);
                PhaseInfo->PlayerCap = (int)SafeZoneDefinition.PlayerCapSolo.Evaluate(i);

                UDataTableFunctionLibrary::EvaluateCurveTableRow(GameState->AthenaGameDataTable,
                    FName(L"Default.SafeZone.Damage"), i, nullptr, &PhaseInfo->DamageInfo.Damage,
                    FString());
                if (i == 0.f)
                    PhaseInfo->DamageInfo.Damage = 0.01f;
                PhaseInfo->DamageInfo.bPercentageBasedDamage = true;
                PhaseInfo->TimeBetweenStormCapDamage = GameMode->TimeBetweenStormCapDamage.Evaluate(i);
                PhaseInfo->StormCapDamagePerTick = GameMode->StormCapDamagePerTick.Evaluate(i);
                PhaseInfo->StormCampingIncrementTimeAfterDelay = GameMode->StormCampingIncrementTimeAfterDelay.Evaluate(i);
                PhaseInfo->StormCampingInitialDelayTime = GameMode->StormCampingInitialDelayTime.Evaluate(i);
                PhaseInfo->MegaStormGridCellThickness = (int)SafeZoneDefinition.MegaStormGridCellThickness.Evaluate(i);

                if (FFortSafeZonePhaseInfo::HasUsePOIStormCenter())
                    PhaseInfo->UsePOIStormCenter = false;

                if (GameMode->SafeZoneLocations.GetData() && GameMode->SafeZoneLocations.Num() > i)
                    PhaseInfo->Center = GameMode->SafeZoneLocations.Get((int)i, FVector::Size());

                if (FConfiguration::bLateGame && FConfiguration::bCustomSafeZone &&
                    !bMovingCustomZone)
                {
                    PhaseInfo->Center = FVector(LegacyCustomZone.Center);
                    PhaseInfo->Radius = float(LegacyCustomZone.RadiusCm);
                    if (i == 0.f)
                        SDK::DbgLog("[SafeZoneMap] applying custom zone center=(%.1f, %.1f, %.1f) radius=%.1f\n",
                            PhaseInfo->Center.X, PhaseInfo->Center.Y, PhaseInfo->Center.Z,
                            PhaseInfo->Radius);
                }

                Array.Add(*PhaseInfo, FFortSafeZonePhaseInfo::Size());
                free(PhaseInfo);

                SafeZoneIndicator->PhaseCount++;
            }
            if (bUsesStableProcessArray)
            {
                GManagedSafeZonePhasesWorld = TWeakObjectPtr<UWorld>(UWorld::GetWorld());
                GManagedSafeZonePhasesMapInfo =
                    TWeakObjectPtr<AFortAthenaMapInfo>(GameState->MapInfo);
            }

            bool bMovingCustomZoneApplied = false;
            if (bMovingCustomZone)
            {
                bMovingCustomZoneApplied = CustomSafeZoneRuntime::ApplyToPhaseArray(
                    UWorld::GetWorld(), GameState->MapInfo, SafeZoneIndicator, Array,
                    "gamemode-managed-setup", bUsesStableProcessArray);
            }
            if (bMovingCustomZone && !bMovingCustomZoneApplied && FConfiguration::bLateGame &&
                FConfiguration::bCustomSafeZone)
            {
                for (int32 PhaseIndex = 0;
                    PhaseIndex < Array.Num(); ++PhaseIndex)
                {
                    auto& PhaseInfo = Array.Get(PhaseIndex, FFortSafeZonePhaseInfo::Size());
                    PhaseInfo.Center = FVector(LegacyCustomZone.Center);
                    PhaseInfo.Radius = float(LegacyCustomZone.RadiusCm);
                }
            }

            SafeZoneIndicator->OnRep_PhaseCount();

            SafeZoneIndicator->SafeZoneStartShrinkTime = Time + Array[0].WaitTime;
            SafeZoneIndicator->SafeZoneFinishShrinkTime = SafeZoneIndicator->SafeZoneStartShrinkTime + Array[0].ShrinkTime;

            SafeZoneIndicator->CurrentPhase = 0;
            SafeZoneIndicator->OnRep_CurrentPhase();
        }

        GameMode->SafeZoneIndicator = SafeZoneIndicator;
        GameState->SafeZoneIndicator = SafeZoneIndicator;
        GameState->OnRep_SafeZoneIndicator();
    }

    return GameMode->SafeZoneIndicator;
}

void StartNewSafeZonePhase(AFortGameMode* GameMode, int NewSafeZonePhase, bool bInitial = false)
{
    auto GameState = (AFortGameStateAthena*)GameMode->GameState;
    float TimeSeconds = (float)UGameplayStatics::GetTimeSeconds(GameState);
    auto& Array = GameMode->SafeZoneIndicator->HasSafeZonePhases() ? GameMode->SafeZoneIndicator->SafeZonePhases : Phases;
    const bool bMovingCustomZoneRequested = CustomSafeZoneRuntime::IsMovingModeRequested();
    bool bMovingCustomZone = bMovingCustomZoneRequested;

    if (Array.IsValidIndex(NewSafeZonePhase))
    {
        if (Array.IsValidIndex(NewSafeZonePhase - 1))
        {
            auto& PreviousPhaseInfo = Array.Get(NewSafeZonePhase - 1, FFortSafeZonePhaseInfo::Size());

            GameMode->SafeZoneIndicator->PreviousCenter = PreviousPhaseInfo.Center;
            GameMode->SafeZoneIndicator->PreviousRadius = PreviousPhaseInfo.Radius;
        }

        auto& PhaseInfo = Array.Get(NewSafeZonePhase, FFortSafeZonePhaseInfo::Size());
        if (FConfiguration::bLateGame && FConfiguration::bCustomSafeZone && !bMovingCustomZone)
        {
            if (GameState->HasMapInfo() && GameState->MapInfo)
                GUI::ResolveCustomSafeZoneForMap(GameState->MapInfo);
            const auto LegacyCustomZone = FConfiguration::GetLegacyCustomSafeZoneNodeSnapshot();
            PhaseInfo.Center = FVector(LegacyCustomZone.Center);
            PhaseInfo.Radius = float(LegacyCustomZone.RadiusCm);
        }

        GameMode->SafeZoneIndicator->NextCenter = PhaseInfo.Center;
        GameMode->SafeZoneIndicator->NextRadius = PhaseInfo.Radius;
        GameMode->SafeZoneIndicator->NextMegaStormGridCellThickness = PhaseInfo.MegaStormGridCellThickness;

        if (Array.IsValidIndex(NewSafeZonePhase + 1))
        {
            auto& NextPhaseInfo = Array.Get(NewSafeZonePhase + 1, FFortSafeZonePhaseInfo::Size());

            if (GameMode->SafeZoneIndicator->HasFutureReplicator() &&
                GameMode->SafeZoneIndicator->FutureReplicator)
            {
                if (GameMode->SafeZoneIndicator->FutureReplicator->HasNextNextCenter())
                {
                    GameMode->SafeZoneIndicator->FutureReplicator
                        ->NextNextCenter = NextPhaseInfo.Center;
                }
                if (GameMode->SafeZoneIndicator->FutureReplicator->HasNextNextRadius())
                {
                    GameMode->SafeZoneIndicator->FutureReplicator
                        ->NextNextRadius = NextPhaseInfo.Radius;
                }
            }

            GameMode->SafeZoneIndicator->NextNextCenter = NextPhaseInfo.Center;
            GameMode->SafeZoneIndicator->NextNextRadius = NextPhaseInfo.Radius;
            GameMode->SafeZoneIndicator->NextNextMegaStormGridCellThickness = NextPhaseInfo.MegaStormGridCellThickness;
        }

        if (bMovingCustomZoneRequested)
        {
            bMovingCustomZone = CustomSafeZoneRuntime::PublishManagedPhase(UWorld::GetWorld(),
                GameState && GameState->HasMapInfo() ? GameState->MapInfo : nullptr,
                GameMode->SafeZoneIndicator, NewSafeZonePhase, "gamemode-managed-phase-start",
                &Array, &Array == &Phases);
        }

        GameMode->SafeZoneIndicator->SafeZoneStartShrinkTime = TimeSeconds + PhaseInfo.WaitTime;
        GameMode->SafeZoneIndicator->SafeZoneFinishShrinkTime = GameMode->SafeZoneIndicator->SafeZoneStartShrinkTime + PhaseInfo.ShrinkTime;
        if (bMovingCustomZone)
        {
            VersionFeatureAdapter::MarkReplicatedPropertyDirty(GameMode->SafeZoneIndicator,
                L"SafeZoneStartShrinkTime");
            VersionFeatureAdapter::MarkReplicatedPropertyDirty(GameMode->SafeZoneIndicator,
                L"SafeZoneFinishShrinkTime");
            GameMode->SafeZoneIndicator->ForceNetUpdate();
        }

        GameMode->SafeZoneIndicator->CurrentDamageInfo = PhaseInfo.DamageInfo;
        GameMode->SafeZoneIndicator->OnRep_CurrentDamageInfo();

        GameMode->SafeZoneIndicator->CurrentPhase = NewSafeZonePhase;
        GameMode->SafeZoneIndicator->OnRep_CurrentPhase();

        GameMode->SafeZoneIndicator->OnSafeZonePhaseChanged.Process();

        auto& SafeZoneState = *(uint8_t*)(__int64(&GameMode->SafeZoneIndicator->FutureReplicator) - 0x4);
        SafeZoneState = 2;

        GameMode->SafeZoneIndicator->OnSafeZoneStateChange(2, false);
        if (GameMode->SafeZoneIndicator->HasSafezoneStateChangedDelegate())
            GameMode->SafeZoneIndicator->SafezoneStateChangedDelegate.Process(GameMode->SafeZoneIndicator, 2);

        if (FConfiguration::bLateGame && FConfiguration::bCustomSafeZone && !bMovingCustomZone)
            ApplyCustomSafeZoneState(GameMode, "managed-phase-start");

        if (FConfiguration::bLateGame && FConfiguration::bLateGameLongZone)
        {
            UFortGameStateComponent_BattleRoyaleGamePhaseLogic::SetSafeZonePaused(true);
        }

        if (!bInitial)
            for (auto& UncastedPlayer : GameMode->AlivePlayers)
            {
                auto PlayerController = (AFortPlayerControllerAthena*)UncastedPlayer;

                UFortQuestManager::TrySendStatEvent(PlayerController,
                    EFortQuestObjectiveStatEvent::GetStormPhase(), 1, false);
            }
    }
}

void (*SpawnInitialSafeZoneOG)(AFortGameMode* GameMode);
void SpawnInitialSafeZone(AFortGameMode* GameMode)
{
    GameMode->bSafeZoneActive = true;
    auto SafeZoneIndicator = SetupSafeZoneIndicator(GameMode);

    SafeZoneIndicator->OnSafeZonePhaseChanged.Bind(GameMode, FName(L"HandlePostSafeZonePhaseChanged"));
    GameMode->OnSafeZoneIndicatorSpawned.Process(SafeZoneIndicator);

    StartNewSafeZonePhase(GameMode, FConfiguration::bLateGame
            ? CustomSafeZoneRuntime::ResolveRuntimeStartPhase() : 1, true);
}

bool AFortGameMode::EnsureLateGameSafeZoneStarted(AFortGameMode* GameMode)
{
    if (!GameMode)
        return false;

    auto GameState = (AFortGameStateAthena*)GameMode->GameState;
    if (!GameState)
        return false;

    auto AdoptIndicator = [&](AFortSafeZoneIndicator* Indicator) -> bool
    {
        if (!Indicator)
            return false;

        if (GameMode->HasSafeZoneIndicator() && !GameMode->SafeZoneIndicator)
            GameMode->SafeZoneIndicator = Indicator;
        if (GameMode->HasbSafeZoneActive())
            GameMode->bSafeZoneActive = true;
        if (GameState->HasSafeZoneIndicator() && !GameState->SafeZoneIndicator)
        {
            GameState->SafeZoneIndicator = Indicator;
            GameState->OnRep_SafeZoneIndicator();
        }
        return true;
    };

    if (GameMode->HasSafeZoneIndicator() && GameMode->SafeZoneIndicator)
        return true;
    if (GameState->HasSafeZoneIndicator() && GameState->SafeZoneIndicator)
        return AdoptIndicator((AFortSafeZoneIndicator*)GameState->SafeZoneIndicator);

    auto World = UWorld::GetWorld();
    if (!World || !GameState->HasMapInfo() || !GameState->MapInfo)
        return false;

    const int StartPhase = FConfiguration::bLateGame
            ? CustomSafeZoneRuntime::ResolveRuntimeStartPhase() : 1;

    UFortGameStateComponent_BattleRoyaleGamePhaseLogic* PhaseLogic = nullptr;
    if (VersionInfo.FortniteVersion >= 25.20f)
        PhaseLogic = CustomSafeZoneRuntime::ResolveLiveComponentPhaseLogic(World);

    if (PhaseLogic && !PhaseLogic->IsDefaultObject())
    {
        if (PhaseLogic->HasSafeZoneIndicator() && PhaseLogic->SafeZoneIndicator)
            return AdoptIndicator(PhaseLogic->SafeZoneIndicator);

        auto Indicator = PhaseLogic->SetupSafeZoneIndicator();
        if (!Indicator)
            return false;

        if (!PhaseLogic->SafeZoneIndicator)
            PhaseLogic->SafeZoneIndicator = Indicator;
        if (PhaseLogic->HasbSafeZoneActive())
            PhaseLogic->bSafeZoneActive = true;
        AdoptIndicator(Indicator);

        PhaseLogic->StartNewSafeZonePhase(StartPhase, true);
        return true;
    }

    if (GameMode->HasSafeZoneIndicatorClass() && GameMode->SafeZoneIndicatorClass)
    {
        auto Indicator = SetupSafeZoneIndicator(GameMode);
        if (!Indicator)
            return false;

        if (GameMode->HasbSafeZoneActive())
            GameMode->bSafeZoneActive = true;
        StartNewSafeZonePhase(GameMode, StartPhase, true);
        return true;
    }

    return false;
}

void (*UpdateSafeZonesPhaseOG)(AFortGameMode* GameMode);
void UpdateSafeZonesPhase(AFortGameMode* GameMode)
{
    auto& Array = GameMode->SafeZoneIndicator && GameMode->SafeZoneIndicator->HasSafeZonePhases() ? GameMode->SafeZoneIndicator->SafeZonePhases : Phases;
    if (GameMode->bSafeZoneActive &&
        UGameplayStatics::GetTimeSeconds(GameMode) >= GameMode->SafeZoneIndicator->SafeZoneFinishShrinkTime &&
        !UFortGameStateComponent_BattleRoyaleGamePhaseLogic::IsSafeZonePaused() &&
        Array.IsValidIndex(GameMode->SafeZoneIndicator->CurrentPhase + 1))
        StartNewSafeZonePhase(GameMode, GameMode->SafeZoneIndicator->CurrentPhase + 1);

    return UpdateSafeZonesPhaseOG(GameMode);
}

void GetPhaseInfo(UObject* Context, FFrame& Stack, bool* Ret)
{
    auto& OutSafeZonePhase = Stack.StepCompiledInRef<FFortSafeZonePhaseInfo>();
    int32 InPhaseToGet;
    Stack.StepCompiledIn(&InPhaseToGet);
    Stack.IncrementCode();
    auto SafeZoneIndicator = (AFortSafeZoneIndicator*)Context;
    auto& Array = SafeZoneIndicator->HasSafeZonePhases() ? SafeZoneIndicator->SafeZonePhases : Phases;

    if (Array.IsValidIndex(InPhaseToGet))
    {
        OutSafeZonePhase = Array[InPhaseToGet];

        *Ret = true;
        return;
    }
    *Ret = false;
}

class AFortNavMesh : public AActor
{
public:
    UCLASS_COMMON_MEMBERS(AFortNavMesh);

    DEFINE_PROP(HotSpotManager, const UObject*);
};
void (*OnWorldInitDoneOG)(UNavigationSystem* NavSys, char Mode);
void OnWorldInitDone(UNavigationSystem* NavSys, char Mode)
{
    printf("OnWorldInitDone\n");
}

void AFortGameMode::FinishWorldInitialization(AFortGameMode* _this, AActor* WorldManager)
{
    auto GameMode = (AFortGameModeAthena*)_this;
    auto GameState = (AFortGameStateAthena*)GameMode->GameState;

    SDK::DbgLog("[GameMode] FinishWorldInitialization entered (this=%p GameState=%p) pre-OG\n",
        (void*)_this, (void*)GameState);
    FinishWorldInitializationOG(_this, WorldManager);
    SDK::DbgLog("[GameMode] FinishWorldInitialization post-OG\n");

    if (GameState && VersionInfo.EngineVersion >= 4.22 && VersionInfo.EngineVersion < 4.26)
    {
        const auto Playlist = GetPublishedPlaylist(GameState);
        if (FFortAthenaNativeLTMCompatibility::IsTargetPlaylist(Playlist))
        {
            PublishNative1040Playlist(GameState, Playlist);
            SDK::DbgLog("[NativeLTM] skipped duplicate post-world playlist "
                "callback\n");
        }
        else
        {
            GameState->OnRep_CurrentPlaylistInfo();
        }
    }

    auto AddToTierData = [&](const UDataTable* Table, TArray<FFortLootTierData*>& TempArr)
        {
            if (!Table)
                return;

            Table->AddToRoot();
            if (VersionInfo.FortniteVersion >= 20)
            {
                if (auto CompositeTable = Table->Cast<UCompositeDataTable>())
                    for (auto& ParentTable : CompositeTable->ParentTables)
                        if (ParentTable)
                            for (auto& [Key, Val] : *(TMap<int32, FFortLootTierData*>*) (__int64(ParentTable) + 0x30))
                                TempArr.Add(Val);

                for (auto& [Key, Val] : *(TMap<int32, FFortLootTierData*>*) (__int64(Table) + 0x30))
                {
                    bool bFound = false;

                    for (auto& TierData : TempArr)
                        if (TierData->TierGroup == Val->TierGroup && TierData->LootPackage == Val->LootPackage)
                        {
                            TierData = Val;
                            bFound = true;
                            break;
                        }

                    if (!bFound)
                        TempArr.Add(Val);
                }
            }
            else
            {
                if (auto CompositeTable = Table->Cast<UCompositeDataTable>())
                    for (auto& ParentTable : CompositeTable->ParentTables)
                        if (ParentTable)
                            for (auto& [Key, Val] : (TMap<FName, FFortLootTierData*>) ParentTable->RowMap)
                                TempArr.Add(Val);

                for (auto& [Key, Val] : (TMap<FName, FFortLootTierData*>) Table->RowMap)
                {
                    bool bFound = false;

                    for (auto& TierData : TempArr)
                        if (TierData->TierGroup == Val->TierGroup && TierData->LootPackage == Val->LootPackage)
                        {
                            TierData = Val;
                            bFound = true;
                            break;
                        }

                    if (!bFound)
                        TempArr.Add(Val);
                }
            }
        };

    auto AddToPackages = [&](const UDataTable* Table, std::unordered_map<int32,
        FFortLootPackageData*>& TempArr)
        {
            if (!Table)
                return;

            Table->AddToRoot();
            if (VersionInfo.FortniteVersion >= 20)
            {
                if (auto CompositeTable = Table->Cast<UCompositeDataTable>())
                    for (auto& ParentTable : CompositeTable->ParentTables)
                        if (ParentTable)
                            for (auto& [Key, Val] : *(TMap<int32, FFortLootPackageData*>*) (__int64(ParentTable) + 0x30))
                                TempArr[Key] = Val;

                for (auto& [Key, Val] : *(TMap<int32, FFortLootPackageData*>*) (__int64(Table) + 0x30))
                    TempArr[Key] = Val;
            }
            else
            {
                if (auto CompositeTable = Table->Cast<UCompositeDataTable>())
                    for (auto& ParentTable : CompositeTable->ParentTables)
                        if (ParentTable)
                            for (auto& [Key, Val] : (TMap<FName, FFortLootPackageData*>) ParentTable->RowMap)
                                TempArr[Key.ComparisonIndex] = Val;

                for (auto& [Key, Val] : (TMap<FName, FFortLootPackageData*>) Table->RowMap)
                {
                    TempArr[Key.ComparisonIndex] = Val;
                }
            }
        };

    auto Playlist = FindObject<UFortPlaylistAthena>(FConfiguration::Playlist);

    if (!Playlist)
        Playlist = FindObject<UFortPlaylistAthena>(L"/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");

    TArray<FFortLootTierData*> LootTierDataTempArr;
    auto LootTierData = Playlist ? Playlist->LootTierData.Get() : nullptr;
    if (!LootTierData)
        LootTierData = FindObject<UDataTable>(GameMode->HasWarmupRequiredPlayerCount() ? L"/Game/Items/Datatables/AthenaLootTierData_Client.AthenaLootTierData_Client" : L"/Game/Items/Datatables/LootTierData_Client.LootTierData_Client");
    if (LootTierData)
        AddToTierData(LootTierData, LootTierDataTempArr);

    for (auto& Val : LootTierDataTempArr)
        TierDataMap[Val->TierGroup.ComparisonIndex].Add(Val);

    std::unordered_map<int32, FFortLootPackageData*> LootPackageTempArr;
    auto LootPackages = Playlist ? Playlist->LootPackages.Get() : nullptr;
    if (!LootPackages)
        LootPackages = FindObject<UDataTable>(GameMode->HasWarmupRequiredPlayerCount() ? L"/Game/Items/Datatables/AthenaLootPackages_Client.AthenaLootPackages_Client" : L"/Game/Items/Datatables/LootPackages_Client.LootPackages_Client");
    if (LootPackages)
        AddToPackages(LootPackages, LootPackageTempArr);

    for (auto& [_, Val] : LootPackageTempArr)
        LootPackageMap[Val->LootPackageID.ComparisonIndex].Add(Val);

    auto GameFeatureDataClass = FindClass("FortGameFeatureData");
    if (GameFeatureDataClass)
        for (int i = 0; i < TUObjectArray::Num(); i++)
        {
            auto Object = TUObjectArray::GetObjectByIndex(i);

            if (!Object || !Object->Class || Object->IsDefaultObject())
                continue;

            if (Object->IsA(GameFeatureDataClass))
            {
                static auto DefaultLootTableDataOffset = Object->GetOffset("DefaultLootTableData");
                static auto PlaylistOverrideLootTableDataOffset = Object->GetOffset("PlaylistOverrideLootTableData");

                auto& LootTableData = GetFromOffset<FFortGameFeatureLootTableData>(Object, DefaultLootTableDataOffset);
                auto& LootTableDataUE53 = GetFromOffset<FFortGameFeatureLootTableData_UE53>(Object, DefaultLootTableDataOffset);
                auto& PlaylistOverrideLootTableData = GetFromOffset<TMap<FGameplayTag, FFortGameFeatureLootTableData>>(Object, PlaylistOverrideLootTableDataOffset);
                auto& PlaylistOverrideLootTableDataLWC = GetFromOffset<TMap<int32, FFortGameFeatureLootTableData>>(Object, PlaylistOverrideLootTableDataOffset);
                auto& PlaylistOverrideLootTableDataUE53 = GetFromOffset<TMap<int32, FFortGameFeatureLootTableData_UE53>>(Object, PlaylistOverrideLootTableDataOffset);
                auto LTDFeatureData = VersionInfo.EngineVersion >= 5.3 ? LootTableDataUE53.LootTierData.Get() : LootTableData.LootTierData.Get();
                auto LootPackageData = VersionInfo.EngineVersion >= 5.3 ? LootTableDataUE53.LootPackageData.Get() : LootTableData.LootPackageData.Get();

                if (LTDFeatureData)
                {
                    TArray<FFortLootTierData*> LTDTempData;

                    AddToTierData(LTDFeatureData, LTDTempData);

                    if (Playlist)
                    {
                        if (VersionInfo.EngineVersion >= 5.3)
                        {
                        }
                        else if (VersionInfo.FortniteVersion < 20.00)
                        {
                            for (auto& Tag : Playlist->GameplayTagContainer.GameplayTags)
                                for (auto& Override : PlaylistOverrideLootTableData)
                                    if (Tag.TagName == Override.First.TagName)
                                        AddToTierData(Override.Second.LootTierData.Get(), LTDTempData);
                        }
                        else
                            for (auto& Tag : Playlist->GameplayTagContainer.GameplayTags)
                                for (auto& Override : PlaylistOverrideLootTableDataLWC)
                                    if (Tag.TagName.ComparisonIndex == Override.First)
                                        AddToTierData(Override.Second.LootTierData.Get(), LTDTempData);
                    }

                    for (auto& Val : LTDTempData)
                        TierDataMap[Val->TierGroup.ComparisonIndex].Add(Val);
                }

                if (LootPackageData)
                {
                    std::unordered_map<int32, FFortLootPackageData*> LPTempData;

                    AddToPackages(LootPackageData, LPTempData);

                    if (Playlist)
                    {
                        if (VersionInfo.EngineVersion >= 5.3)
                        {
                        }
                        else if (VersionInfo.FortniteVersion < 20.00)
                        {
                            for (auto& Tag : Playlist->GameplayTagContainer.GameplayTags)
                                for (auto& Override : PlaylistOverrideLootTableData)
                                    if (Tag.TagName == Override.First.TagName)
                                        AddToPackages(Override.Second.LootPackageData.Get(), LPTempData);
                        }
                        else
                            for (auto& Tag : Playlist->GameplayTagContainer.GameplayTags)
                                for (auto& Override : PlaylistOverrideLootTableDataLWC)
                                    if (Tag.TagName.ComparisonIndex == Override.First)
                                        AddToPackages(Override.Second.LootPackageData.Get(), LPTempData);
                    }

                    for (auto& [_, Val] : LPTempData)
                        LootPackageMap[Val->LootPackageID.ComparisonIndex].Add(Val);
                }
            }
        }

    if (_this->HasOnPlaylistLootTablesAppliedDelegate())
    {
        *(bool*)(__int64(&_this->OnPlaylistLootTablesAppliedDelegate) + 0x10) = true;
        _this->OnPlaylistLootTablesAppliedDelegate.Process();
    }

    UFortLootPackage::SpawnFloorLootForContainer(FindObject<UClass>(L"/Game/Athena/Environments/Blueprints/Tiered_Athena_FloorLoot_Warmup.Tiered_Athena_FloorLoot_Warmup_C"));
    UFortLootPackage::SpawnFloorLootForContainer(FindObject<UClass>(L"/Game/Athena/Environments/Blueprints/Tiered_Athena_FloorLoot_01.Tiered_Athena_FloorLoot_01_C"));

    TArray<ABGAConsumableSpawner*> ConsumableSpawners{};
    Utils::GetAll<ABGAConsumableSpawner>(ConsumableSpawners);

    for (auto& Spawner : ConsumableSpawners)
        UFortLootPackage::SpawnConsumableActor(Spawner);

    ConsumableSpawners.Free();

    BeginDeferredVehicleSpawnDiscovery();

    if (VersionInfo.FortniteVersion > 3.4)
    {
        TArray<ABuildingItemCollectorActor*> Collectors{};
        Utils::GetAll<ABuildingItemCollectorActor>(Collectors);
        for (auto& CollectorActor : Collectors)
        {
            if (Sum > Weight)
            {
            PickNum: auto RandomNum = (float)rand() / (RAND_MAX / TotalWeight);

                int Rarity = 0;
                bool found = false;

                for (auto& Element : WeightMap)
                {
                    float Weight = Element.second;

                    if (Weight == 0)
                        continue;

                    if (RandomNum <= Weight)
                    {
                        Rarity = Element.first;

                        found = true;
                        break;
                    }

                    RandomNum -= Weight;
                }

                if (!found)
                    goto PickNum;

                if (Rarity == 0)
                {
                    CollectorActor->K2_DestroyActor();
                    continue;
                }

                int AttemptsToGetItem = 0;
                for (int i = 0; i < CollectorActor->ItemCollections.Num(); i++)
                {
                    if (AttemptsToGetItem > 10)
                    {
                        AttemptsToGetItem = 0;
                        goto PickNum;
                    }

                    auto& Collection = CollectorActor->ItemCollections.Get(i, FCollectorUnitInfo::Size());

                    if (Collection.bUseDefinedOutputItem)
                        continue;

                    TArray<FFortItemEntry*> LootDrops{};

                    UFortLootPackage::ChooseLootForContainer(LootDrops,
                        CollectorActor->DefaultItemLootTierGroupName, Rarity);

                    if (Collection.OutputItemEntry.Num() > 0)
                    {
                        Collection.OutputItemEntry.ResetNum();
                        Collection.OutputItem = nullptr;
                    }

                    for (auto& LootDrop : LootDrops)
                    {
                        if (!Collection.OutputItem && AFortInventory::IsPrimaryQuickbar(LootDrop->ItemDefinition))
                            Collection.OutputItem = LootDrop->ItemDefinition;

                        Collection.OutputItemEntry.Add(*LootDrop, FFortItemEntry::Size());
                        free(LootDrop);
                    }

                    if (!Collection.OutputItem)
                    {
                        i--;
                        AttemptsToGetItem++;

                        continue;
                    }

                    AttemptsToGetItem = 0;
                }

                CollectorActor->StartingGoalLevel = Rarity;
            }
            else
                CollectorActor->K2_DestroyActor();
        }
        Collectors.Free();

        Utils::ExecHook(
            (UFunction*)FindObject<UFunction>(L"/Game/Athena/Items/Gameplay/VendingMachine/B_Athena_VendingMachine.B_Athena_VendingMachine_C:VendWobble__FinishedFunc"),
            VendWobble__FinishedFunc, VendWobble__FinishedFuncOG);
    }
}

void PlayerCanRestart(UObject* Context, FFrame& Stack, bool* Ret)
{
    AFortPlayerControllerAthena* Controller;

    Stack.StepCompiledIn(&Controller);
    Stack.IncrementCode();

    *Ret = true;
}

void AFortGameMode::Hook()
{
    auto _rtsmFn = GetDefaultObj()->GetFunction("ReadyToStartMatch");
    SDK::DbgLog("[GameMode] Hook: ReadyToStartMatch UFunction=%p (CDO=%p)\n", (void*)_rtsmFn,
        (void*)GetDefaultObj());
    Utils::ExecHook(_rtsmFn, ReadyToStartMatch_, ReadyToStartMatch_OG);
    SDK::DbgLog("[GameMode] Hook: FindFinishWorldInitialization=%p\n", (void*)FindFinishWorldInitialization());
    Utils::Hook(FindFinishWorldInitialization(), FinishWorldInitialization, FinishWorldInitializationOG);
}

void AFortGameMode::PostLoadHook()
{
    ApplyCharacterCustomization = FindApplyCharacterCustomization();
    NotifyGameMemberAdded_ = FindNotifyGameMemberAdded();

    auto spdf = GetDefaultObj()->GetFunction("SpawnDefaultPawnFor");
    SpawnDefaultPawnForIdx = spdf->GetVTableIndex();

    Utils::ExecHook(spdf, SpawnDefaultPawnFor);
    Utils::ExecHook(GetDefaultObj()->GetFunction("HandleStartingNewPlayer"),
        HandleStartingNewPlayer_, HandleStartingNewPlayer_OG);
    Utils::Hook(FindPickTeam(), PickTeam, PickTeamOG);
    if (FFortAthenaHeistCompatibility::IsSupportedBuild())
    {
        SDK::DbgLog("[Heist] native StartEndGamePhase left unhooked\n");
    }
    if (VersionInfo.FortniteVersion < 25.20)
    {
        Utils::Hook(FindStartAircraftPhase(), StartAircraftPhase, StartAircraftPhaseOG);
        auto HandlePostSafeZonePhaseChangedAddress = FindHandlePostSafeZonePhaseChanged();
        if (HandlePostSafeZonePhaseChangedAddress)
        {
            const auto ModuleBase = Memcury::PE::GetModuleBase();
            const auto ModuleEnd = ModuleBase +
                Memcury::PE::GetNTHeaders()->OptionalHeader.SizeOfImage;
            if (HandlePostSafeZonePhaseChangedAddress < ModuleBase ||
                HandlePostSafeZonePhaseChangedAddress >= ModuleEnd ||
                !SDK::MemReadable((void*)HandlePostSafeZonePhaseChangedAddress, 6))
            {
                SDK::DbgLog("[SafeZone] rejected invalid native phase handler address=%p\n",
                    (void*)HandlePostSafeZonePhaseChangedAddress);
                HandlePostSafeZonePhaseChangedAddress = 0;
            }
        }
        if (HandlePostSafeZonePhaseChangedAddress)
        {
            Utils::Hook(HandlePostSafeZonePhaseChangedAddress,
                HandlePostSafeZonePhaseChanged, HandlePostSafeZonePhaseChangedOG);
        }
        GHasNativeLateGameSafeZonePhaseHook = HandlePostSafeZonePhaseChangedOG != nullptr;
        if (!GHasNativeLateGameSafeZonePhaseHook &&
            (VersionInfo.FortniteVersion == 2.50 || VersionInfo.FortniteVersion == 7.30))
        {
            SDK::DbgLog(
                "[SafeZone] native phase hook unavailable on %.2f; using bounded late-game fallback\n",
                VersionInfo.FortniteVersion);
        }
    }
    Utils::ExecHook(AFortGameModeAthena::GetDefaultObj()->GetFunction("OnAircraftExitedDropZone"),
        OnAircraftExitedDropZone_, OnAircraftExitedDropZone_OG);

    if (VersionInfo.FortniteVersion >= 21.10)
    {
        if (VersionInfo.FortniteVersion < 25.20)
        {
            const auto SpawnInitialSafeZoneAddress = FindSpawnInitialSafeZone();
            const auto UpdateSafeZonesPhaseAddress = FindUpdateSafeZonesPhase();
            Utils::Hook(SpawnInitialSafeZoneAddress, SpawnInitialSafeZone, SpawnInitialSafeZoneOG);
            Utils::Hook(UpdateSafeZonesPhaseAddress, UpdateSafeZonesPhase, UpdateSafeZonesPhaseOG);
            GHasManagedMovingSafeZonePhaseHooks = SpawnInitialSafeZoneAddress != 0 &&
                UpdateSafeZonesPhaseAddress != 0 && SpawnInitialSafeZoneOG != nullptr &&
                UpdateSafeZonesPhaseOG != nullptr;
            if (!GHasManagedMovingSafeZonePhaseHooks)
            {
                SDK::DbgLog("[CustomSafeZonePlan] managed phase owner unavailable "
                    "version=%.2f spawn=%p update=%p spawnOG=%p updateOG=%p\n",
                    VersionInfo.FortniteVersion, (void*)SpawnInitialSafeZoneAddress,
                    (void*)UpdateSafeZonesPhaseAddress, (void*)SpawnInitialSafeZoneOG,
                    (void*)UpdateSafeZonesPhaseOG);
            }
        }
        Utils::ExecHook(L"/Script/FortniteGame.FortSafeZoneIndicator.GetPhaseInfo", GetPhaseInfo);
    }

    const bool bHasAuthoritativeMovingZonePublisher = VersionInfo.FortniteVersion >= 25.20 ? true
            : (VersionInfo.FortniteVersion >= 21.10 ? GHasManagedMovingSafeZonePhaseHooks
                : HasNativeMovingSafeZonePhasePublisher());
    ECustomSafeZoneLegacyPhaseOwnerPath LegacyOwnerPath =
        ECustomSafeZoneLegacyPhaseOwnerPath::Unavailable;
    if (VersionInfo.FortniteVersion < 21.10)
    {
        if (GHasNativeLateGameSafeZonePhaseHook)
        {
            LegacyOwnerPath = ECustomSafeZoneLegacyPhaseOwnerPath::NativePhaseHook;
        }
        else if (VersionInfo.FortniteVersion == 2.50 || VersionInfo.FortniteVersion == 7.30)
        {
            LegacyOwnerPath = ECustomSafeZoneLegacyPhaseOwnerPath::DeadlineFallback;
        }
    }
    CustomSafeZoneRuntime::SetLegacyPhaseOwnerPath(LegacyOwnerPath);
    CustomSafeZoneRuntime::SetAuthoritativePhasePublisherAvailable(
        bHasAuthoritativeMovingZonePublisher);
}

namespace
{
    struct FBotSdkSpawnCandidate
    {
        UObject* Object = nullptr;
        UFunction* Function = nullptr;
        std::string FunctionName;
        std::string ClassName;
        std::string Source;

        bool IsValid() const
        {
            return Object && Function && !FunctionName.empty();
        }

        void Reset()
        {
            Object = nullptr;
            Function = nullptr;
            FunctionName.clear();
            ClassName.clear();
            Source.clear();
        }
    };

    struct FNativeBotsRuntimeState
    {
        UWorld* World = nullptr;
        UObject* GameState = nullptr;
        ULONGLONG LastStateLogMs = 0;
        ULONGLONG LastTickLogMs = 0;
        ULONGLONG NextAttemptMs = 0;
        std::string LoggedUnavailableReason;
        bool bDiscoveryDone = false;
        bool bSpawnAttemptDone = false;
        FBotSdkSpawnCandidate SpawnCandidate;
        int Spawned = 0;
        int Failed = 0;
        int Streak = 0;
        int SpawnAiOk = 0;
        int SpawnAiFail = 0;
        int SpawnerOk = 0;
        int SpawnerFail = 0;
        int ReflectionOk = 0;
        int ReflectionFail = 0;
        UObject* AIService = nullptr;
        std::string AIServiceSource;
        bool bServiceLogged = false;
        bool bServiceUnavailableLogged = false;
        bool bFailedTerminal = false;
        bool bIdentityBaselineDone = false;
        bool bIdentityGapLogged = false;
        int NameCounter = 0;
        bool bCustomizationScanDone = false;
        bool bComponentScanDone = false;
        UObject* BotCustomizationData = nullptr;
        UObject* ComponentList = nullptr;
        UObject* SpawnAiComponentList = nullptr;
        bool bSpawnAiListTried = false;
        std::string SpawnAiListReason;
        std::unordered_set<AFortPlayerStateAthena*> KnownBotStates;
    };

    FNativeBotsRuntimeState GNativeBotsState;

    // R8: staggered direct spawn (1/s, max BotCount, stop after 5 failures).
    constexpr bool kBotSdkDirectSpawnEnabled = true;

    struct FBotSdkLayoutState
    {
        bool bChecked = false;
        bool bManagerOk = false;
        bool bSystemOk = false;
        bool bSpawnerOk = false;
        bool bControllerOk = false;
        bool bPlayerStateOk = false;
        bool bWorldAISystemOk = false;
        bool bServiceOk = false;
    };

    FBotSdkLayoutState GBotSdkLayoutState;

    void ResetNativeBotsMatchState()
    {
        GNativeBotsState.LastStateLogMs = 0;
        GNativeBotsState.LastTickLogMs = 0;
        GNativeBotsState.NextAttemptMs = 0;
        GNativeBotsState.LoggedUnavailableReason.clear();
        GNativeBotsState.bDiscoveryDone = false;
        GNativeBotsState.bSpawnAttemptDone = false;
        GNativeBotsState.SpawnCandidate.Reset();
        GNativeBotsState.Spawned = 0;
        GNativeBotsState.Failed = 0;
        GNativeBotsState.Streak = 0;
        GNativeBotsState.SpawnAiOk = 0;
        GNativeBotsState.SpawnAiFail = 0;
        GNativeBotsState.SpawnerOk = 0;
        GNativeBotsState.SpawnerFail = 0;
        GNativeBotsState.ReflectionOk = 0;
        GNativeBotsState.ReflectionFail = 0;
        GNativeBotsState.AIService = nullptr;
        GNativeBotsState.AIServiceSource.clear();
        GNativeBotsState.bServiceLogged = false;
        GNativeBotsState.bServiceUnavailableLogged = false;
        GNativeBotsState.bFailedTerminal = false;
        GNativeBotsState.bIdentityBaselineDone = false;
        GNativeBotsState.bIdentityGapLogged = false;
        GNativeBotsState.NameCounter = 0;
        GNativeBotsState.bCustomizationScanDone = false;
        GNativeBotsState.bComponentScanDone = false;
        GNativeBotsState.BotCustomizationData = nullptr;
        GNativeBotsState.ComponentList = nullptr;
        GNativeBotsState.SpawnAiComponentList = nullptr;
        GNativeBotsState.bSpawnAiListTried = false;
        GNativeBotsState.SpawnAiListReason.clear();
        GNativeBotsState.KnownBotStates.clear();
        NativeBots::GStreak.store(0, std::memory_order_release);
    }

    void WriteNativeBotsEventLog(const char* Format, ...)
    {
        if (!FConfiguration::bPlayerBots.load(std::memory_order_acquire))
            return;

        char Line[900]{};
        va_list Args;
        va_start(Args, Format);
        vsnprintf_s(Line, sizeof(Line), _TRUNCATE, Format, Args);
        va_end(Args);
        if (!Line[0])
            return;

        SDK::DbgLog("%s\n", Line);
        DiagLog::WriteLine("%s", Line);
    }

    void WriteNativeBotsLog(const char* Format, ...)
    {
        if (!FConfiguration::bPlayerBots.load(std::memory_order_acquire) ||
            !FConfiguration::bVerboseDiag.load(std::memory_order_acquire))
        {
            return;
        }

        char Line[900]{};
        va_list Args;
        va_start(Args, Format);
        vsnprintf_s(Line, sizeof(Line), _TRUNCATE, Format, Args);
        va_end(Args);
        if (!Line[0])
            return;

        SDK::DbgLog("%s\n", Line);
        DiagLog::WriteLine("%s", Line);
    }

    // R9: compact bot SDK report written next to Magnesium.dll.
    struct FBotReportState
    {
        bool bActive = false;
        bool bEndFlushed = false;
        UWorld* World = nullptr;
        UObject* GameState = nullptr;
        std::vector<std::string> HeaderLines;
        std::string LayoutSummary;
        std::vector<std::string> LayoutMismatches;
        std::vector<std::string> ClassLines;
        std::vector<std::string> PathLines;
        std::string ServiceLine = "service=nicht gefunden";
        std::string PathCountersLine = "spawnai=0/0 spawner=0/0 reflection=0/0";
        std::vector<std::string> SpawnAiListLines;
        std::vector<std::string> LivingWorldLines;
        std::string LivingWorldLastTickLine = "none";
        std::string LivingWorldStatusLine = "status=disabled";
        std::vector<std::string> IdentityLines;
        std::string LastTickLine = "none";
        int MaxAlive = 0;
        int MaxSpawned = 0;
        std::string StatusLine = "status=unknown";
    };

    FBotReportState GBotReportState;

    std::string BotReportSanitize(const std::string& Value, size_t MaxLength = 190)
    {
        std::string Out;
        Out.reserve((std::min)(Value.size(), MaxLength));
        for (unsigned char Character : Value)
        {
            if (Out.size() >= MaxLength)
                break;
            if (Character == '\r' || Character == '\n' || Character == '\t')
                Character = ' ';
            if (Character < 0x20 || Character > 0x7e)
                Character = '?';
            Out.push_back(static_cast<char>(Character));
        }
        return Out;
    }

    std::string BotReportFName(const FName& Name)
    {
        std::string Result = Name.ToSDKString().c_str();
        if (Result.size() > 128)
            Result.resize(128);
        return BotReportSanitize(Result, 128);
    }

    std::string BotReportWideToAscii(const wchar_t* Text)
    {
        std::string Out;
        if (!Text)
            return "unknown";
        for (size_t Index = 0; Text[Index] && Out.size() < 170; ++Index)
        {
            const unsigned int Character = static_cast<unsigned int>(Text[Index]);
            Out.push_back(Character >= 0x20 && Character <= 0x7e
                ? static_cast<char>(Character) : '?');
        }
        return BotReportSanitize(Out, 170);
    }

    std::string BotReportBuildHash()
    {
        static bool bComputed = false;
        static std::string Cached = "unknown";
        if (bComputed)
            return Cached;
        bComputed = true;

        HMODULE Module = nullptr;
        wchar_t Buffer[MAX_PATH]{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(reinterpret_cast<uintptr_t>(&BotReportBuildHash)),
                &Module) || !Module)
            return Cached;
        const DWORD Length = GetModuleFileNameW(Module, Buffer, MAX_PATH);
        if (Length == 0 || Length >= MAX_PATH)
            return Cached;

        FILE* File = nullptr;
        if (_wfopen_s(&File, Buffer, L"rb") != 0 || !File)
            return Cached;
        unsigned long long Hash = 14695981039346656037ULL;
        unsigned char Chunk[65536];
        size_t Read = 0;
        while ((Read = std::fread(Chunk, 1, sizeof(Chunk), File)) > 0)
        {
            for (size_t Index = 0; Index < Read; ++Index)
            {
                Hash ^= static_cast<unsigned long long>(Chunk[Index]);
                Hash *= 1099511628211ULL;
            }
        }
        std::fclose(File);
        char Out[32]{};
        std::snprintf(Out, sizeof(Out), "%016llX", Hash);
        Cached = Out;
        return Cached;
    }

    std::wstring BotReportWidePath()
    {
        const std::wstring Directory = DiagLog::ModuleDirectory();
        if (Directory.empty())
            return L"Magnesium_BotSDK.txt";
        return Directory + L"\\Magnesium_BotSDK.txt";
    }

    void BotReportWriteFile()
    {
        if (!GBotReportState.bActive)
            return;
        if ((!FConfiguration::bPlayerBots.load(std::memory_order_acquire) &&
                !FConfiguration::bSpawnBosses.load(std::memory_order_acquire)) ||
            !FConfiguration::bVerboseDiag.load(std::memory_order_acquire))
            return;

        std::string Text;
        Text.reserve(8192);
        auto Append = [&Text](const std::string& Line)
        {
            Text += BotReportSanitize(Line, 190);
            Text += '\n';
        };
        for (const std::string& Line : GBotReportState.HeaderLines)
            Append(Line);

        Append("[layout check]");
        Append("summary: " + (GBotReportState.LayoutSummary.empty()
            ? std::string("none") : GBotReportState.LayoutSummary));
        if (GBotReportState.LayoutMismatches.empty())
            Append("mismatch: none");
        else
            for (const std::string& Line : GBotReportState.LayoutMismatches)
                Append("mismatch: " + Line);

        Append("[classes]");
        if (GBotReportState.ClassLines.empty())
            Append("none");
        else
            for (const std::string& Line : GBotReportState.ClassLines)
                Append(Line);

        Append("[livingworld]");
        if (GBotReportState.LivingWorldLines.empty())
            Append("none");
        else
            for (const std::string& Line : GBotReportState.LivingWorldLines)
                Append(Line);
        Append("last_tick: " + GBotReportState.LivingWorldLastTickLine);
        Append(GBotReportState.LivingWorldStatusLine);

        Append("[paths]");
        Append(GBotReportState.ServiceLine);
        if (GBotReportState.PathLines.empty())
            Append("none");
        else
            for (const std::string& Line : GBotReportState.PathLines)
                Append(Line);

        Append("[spawnailist]");
        if (GBotReportState.SpawnAiListLines.empty())
            Append("none");
        else
            for (const std::string& Line : GBotReportState.SpawnAiListLines)
                Append(Line);

        Append("[counters]");
        Append(GBotReportState.PathCountersLine);
        Append("last_tick: " + GBotReportState.LastTickLine);
        Append("max_alive: " + std::to_string(GBotReportState.MaxAlive));
        Append("max_spawned: " + std::to_string(GBotReportState.MaxSpawned));
        Append(GBotReportState.StatusLine);

        Append("[identity]");
        if (GBotReportState.IdentityLines.empty())
            Append("none");
        else
            for (const std::string& Line : GBotReportState.IdentityLines)
                Append(Line);

        const std::wstring Target = BotReportWidePath();
        const std::wstring Temp = Target + L".tmp";
        FILE* File = nullptr;
        if (_wfopen_s(&File, Temp.c_str(), L"wb") != 0 || !File)
            return;
        const size_t Written = std::fwrite(Text.data(), 1, Text.size(), File);
        std::fflush(File);
        std::fclose(File);
        if (Written != Text.size() ||
            !MoveFileExW(Temp.c_str(), Target.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            DeleteFileW(Temp.c_str());
        }
    }

    void BotReportFlush()
    {
        if (!GBotReportState.bActive)
            return;
        if ((!FConfiguration::bPlayerBots.load(std::memory_order_acquire) &&
                !FConfiguration::bSpawnBosses.load(std::memory_order_acquire)) ||
            !FConfiguration::bVerboseDiag.load(std::memory_order_acquire))
            return;
        BotReportWriteFile();
    }

    void BotReportResetForMatch()
    {
        GBotReportState.bActive = false;
        GBotReportState.bEndFlushed = false;
        GBotReportState.World = nullptr;
        GBotReportState.GameState = nullptr;
        GBotReportState.HeaderLines.clear();
        GBotReportState.ClassLines.clear();
        GBotReportState.PathLines.clear();
        GBotReportState.ServiceLine = "service=nicht gefunden";
        GBotReportState.PathCountersLine = "spawnai=0/0 spawner=0/0 reflection=0/0";
        GBotReportState.SpawnAiListLines.clear();
        GBotReportState.LivingWorldLines.clear();
        GBotReportState.LivingWorldLastTickLine = "none";
        GBotReportState.LivingWorldStatusLine = "status=disabled";
        GBotReportState.IdentityLines.clear();
        GBotReportState.LastTickLine = "none";
        GBotReportState.MaxAlive = 0;
        GBotReportState.MaxSpawned = 0;
        GBotReportState.StatusLine = "status=unknown";
    }

    bool BotReportIsTerminal(AFortGameMode* GameMode, AFortGameStateAthena* GameState);

    void BotReportEnsure(UWorld* World, AFortGameMode* GameMode,
        AFortGameStateAthena* GameState)
    {
        if (!World || !GameMode || !GameState)
            return;
        if ((!FConfiguration::bPlayerBots.load(std::memory_order_acquire) &&
                !FConfiguration::bSpawnBosses.load(std::memory_order_acquire)) ||
            !FConfiguration::bVerboseDiag.load(std::memory_order_acquire))
            return;
        if (GBotReportState.bActive && GBotReportState.World == World &&
            GBotReportState.GameState == reinterpret_cast<UObject*>(GameState))
        {
            if (!GBotReportState.bEndFlushed || BotReportIsTerminal(GameMode, GameState))
                return;
            BotReportResetForMatch();
        }
        if (GBotReportState.bActive)
            BotReportResetForMatch();

        GBotReportState.bActive = true;
        GBotReportState.bEndFlushed = false;
        GBotReportState.World = World;
        GBotReportState.GameState = reinterpret_cast<UObject*>(GameState);

        SYSTEMTIME Now{};
        GetLocalTime(&Now);
        char Date[64]{};
        std::snprintf(Date, sizeof(Date), "%04u-%02u-%02u %02u:%02u:%02u",
            Now.wYear, Now.wMonth, Now.wDay, Now.wHour, Now.wMinute, Now.wSecond);
        char Version[32]{};
        std::snprintf(Version, sizeof(Version), "%.2f", VersionInfo.FortniteVersion);

        std::string Playlist = "unknown";
        const UFortPlaylistAthena* ActivePlaylist = AFortGameMode::GetActivePlaylist(GameState);
        if (ActivePlaylist && IsSaneObject(const_cast<UFortPlaylistAthena*>(ActivePlaylist)))
        {
            const std::string PlaylistName = BotReportFName(ActivePlaylist->Name);
            if (!PlaylistName.empty())
                Playlist = PlaylistName;
        }
        if (Playlist == "unknown" && FConfiguration::Playlist)
            Playlist = BotReportWideToAscii(FConfiguration::Playlist);

        const int Phase = GameState->HasGamePhase()
            ? static_cast<int>(GameState->GamePhase) : -1;
        const int Step = GameState->HasGamePhaseStep()
            ? static_cast<int>(GameState->GamePhaseStep) : -1;
        const std::string MatchState = GameMode->HasMatchState()
            ? BotReportFName(GameMode->MatchState) : std::string("unknown");
        char PhaseLine[192]{};
        std::snprintf(PhaseLine, sizeof(PhaseLine), "phase_at_start=%d step=%d match_state=%s",
            Phase, Step, MatchState.c_str());

        auto& Header = GBotReportState.HeaderLines;
        Header.push_back("Magnesium BotSDK Report");
        Header.push_back(std::string("date=") + Date);
        Header.push_back("build_hash=" + BotReportBuildHash());
        Header.push_back(std::string("version=") + Version);
        Header.push_back("map=" + BotReportFName(World->Name));
        Header.push_back("playlist=" + Playlist);
        Header.push_back("bot_count=" + std::to_string(
            FConfiguration::BotCount.load(std::memory_order_acquire)));
        Header.push_back(PhaseLine);
        BotReportWriteFile();
    }

    void BotReportSetLayoutSummary(const char* Summary)
    {
        GBotReportState.LayoutSummary = BotReportSanitize(Summary ? Summary : "", 190);
        BotReportFlush();
    }

    void BotReportAddLayoutMismatch(const char* Line)
    {
        GBotReportState.LayoutMismatches.push_back(
            BotReportSanitize(Line ? Line : "", 170));
        BotReportFlush();
    }

    void BotReportAddClassHeader(const std::string& ClassName, const char* Source,
        const std::string& SuperName)
    {
        GBotReportState.ClassLines.push_back(BotReportSanitize(
            "class=" + ClassName + " source=" + (Source ? Source : "unknown") +
            " super=" + SuperName, 185));
    }

    void BotReportAddClassFunction(const std::string& FunctionName,
        const std::string& OwnerName, const std::string& ParamsText)
    {
        auto& Lines = GBotReportState.ClassLines;
        Lines.push_back(BotReportSanitize(
            "  fn=" + FunctionName + " owner=" + OwnerName, 185));
        const std::string Params = ParamsText.empty() ? std::string("none") : ParamsText;
        size_t Position = 0;
        bool bFirst = true;
        while (Position < Params.size())
        {
            const size_t Count = (std::min)(static_cast<size_t>(160), Params.size() - Position);
            std::string Line = bFirst ? "    params=" : "    params+=";
            Line.append(Params, Position, Count);
            Lines.push_back(BotReportSanitize(Line, 190));
            Position += Count;
            bFirst = false;
        }
    }

    void BotReportAddClassProperty(const std::string& PropertyName,
        const std::string& TypeName, uint32 Offset, uint32 ElementSize,
        const std::string& OwnerName)
    {
        char Buffer[320]{};
        std::snprintf(Buffer, sizeof(Buffer),
            "  prop=%s offset=0x%X size=%u type=%s owner=%s",
            BotReportSanitize(PropertyName, 64).c_str(), Offset, ElementSize,
            BotReportSanitize(TypeName, 40).c_str(),
            BotReportSanitize(OwnerName, 32).c_str());
        GBotReportState.ClassLines.push_back(BotReportSanitize(Buffer, 185));
    }

    void BotReportAddPath(const std::string& Line)
    {
        GBotReportState.PathLines.push_back(BotReportSanitize(Line, 185));
        BotReportFlush();
    }

    void BotReportSetService(const std::string& Line)
    {
        GBotReportState.ServiceLine = BotReportSanitize(Line, 185);
        BotReportFlush();
    }

    void BotReportSetPathCounters(const std::string& Line)
    {
        GBotReportState.PathCountersLine = BotReportSanitize(Line, 185);
    }

    void BotReportSetSpawnAiList(const std::vector<std::string>& Lines)
    {
        GBotReportState.SpawnAiListLines.clear();
        for (const std::string& Line : Lines)
            GBotReportState.SpawnAiListLines.push_back(BotReportSanitize(Line, 185));
        BotReportFlush();
    }

    void BotReportAddIdentity(const std::string& Line)
    {
        GBotReportState.IdentityLines.push_back(BotReportSanitize(Line, 185));
        BotReportFlush();
    }

    void BotReportAddIdentity(const char* Line)
    {
        BotReportAddIdentity(std::string(Line ? Line : ""));
    }

    void BotReportUpdateCounters(int Alive, int Requested, int Spawned, int Failed,
        int Streak, const char* StatusText, bool bFlush)
    {
        if (!GBotReportState.bActive)
            return;
        GBotReportState.MaxAlive = (std::max)(GBotReportState.MaxAlive, Alive);
        GBotReportState.MaxSpawned = (std::max)(GBotReportState.MaxSpawned, Spawned);
        char Buffer[256]{};
        std::snprintf(Buffer, sizeof(Buffer),
            "[Bots] tick alive=%d requested=%d spawned=%d failed=%d streak=%d",
            Alive, Requested, Spawned, Failed, Streak);
        GBotReportState.LastTickLine = BotReportSanitize(Buffer, 185);
        GBotReportState.StatusLine = BotReportSanitize(
            std::string("status=") + (StatusText ? StatusText : "unknown"), 185);
        if (bFlush)
            BotReportFlush();
    }

    void BotReportSetUnavailable(const char* Reason)
    {
        if (!GBotReportState.bActive)
            return;
        GBotReportState.StatusLine = BotReportSanitize(
            std::string("status=unavailable reason=") + (Reason ? Reason : "unknown"), 185);
        BotReportFlush();
    }

    bool BotReportIsTerminal(AFortGameMode* GameMode, AFortGameStateAthena* GameState)
    {
        if (GameMode && GameMode->HasMatchState() &&
            BotReportFName(GameMode->MatchState) == "WaitingPostMatch")
            return true;
        if (GameState)
        {
            if (GameState->HasGamePhase() &&
                GameState->GamePhase == static_cast<uint8>(EAthenaGamePhase::EndGame))
                return true;
            if (GameState->HasGamePhaseStep() &&
                GameState->GamePhaseStep == static_cast<uint8>(EAthenaGamePhaseStep::EndGame))
                return true;
        }
        return false;
    }

    void BotReportObserveMatchEnd(AFortGameMode* GameMode, AFortGameStateAthena* GameState)
    {
        if (!GBotReportState.bActive || GBotReportState.bEndFlushed)
            return;
        if (!BotReportIsTerminal(GameMode, GameState))
            return;
        GBotReportState.bEndFlushed = true;
        BotReportFlush();
    }

    void LogBotSdkLayoutMismatch(const char* ClassName, const char* FieldName,
        uint32 Expected, uint32 Real)
    {
        char Line[256]{};
        std::snprintf(Line, sizeof(Line),
            "[BotSDK] layout mismatch class=%s field=%s expected=0x%X real=0x%X",
            ClassName ? ClassName : "<none>", FieldName ? FieldName : "<none>",
            Expected, Real);
        WriteNativeBotsEventLog("%s", Line);
        BotReportAddLayoutMismatch(Line);
    }

    bool ValidateBotSdkLayoutUnsafe(FBotSdkLayoutState& OutState)
    {
        OutState = FBotSdkLayoutState();
        OutState.bChecked = true;
        OutState.bManagerOk = true;
        OutState.bSystemOk = true;
        OutState.bSpawnerOk = true;
        OutState.bControllerOk = true;
        OutState.bPlayerStateOk = true;
        OutState.bWorldAISystemOk = true;
        OutState.bServiceOk = true;

        auto MarkClassFailed = [&OutState](const char* ClassName)
        {
            if (!ClassName)
                return;
            if (std::strcmp(ClassName, "UFortServerBotManagerAthena") == 0)
                OutState.bManagerOk = false;
            else if (std::strcmp(ClassName, "UAthenaAISystem") == 0 ||
                std::strcmp(ClassName, "UFortAISystem") == 0)
                OutState.bSystemOk = false;
            else if (std::strcmp(ClassName, "UAthenaAISpawner") == 0)
                OutState.bSpawnerOk = false;
            else if (std::strcmp(ClassName, "AFortAthenaAIBotController") == 0)
                OutState.bControllerOk = false;
            else if (std::strcmp(ClassName, "AFortPlayerStateAthena") == 0)
                OutState.bPlayerStateOk = false;
            else if (std::strcmp(ClassName, "UWorld") == 0)
                OutState.bWorldAISystemOk = false;
            else if (std::strcmp(ClassName, "UAthenaAIServicePlayerBots") == 0 ||
                std::strcmp(ClassName, "UAthenaAIServiceManager") == 0)
                OutState.bServiceOk = false;
        };

        const char* RequiredClasses[] = {
            "UFortServerBotManagerAthena", "UAthenaAISystem", "UFortAISystem",
            "UAthenaAISpawner", "AFortAthenaAIBotController", "AFortPlayerStateAthena",
            "UWorld", "UAthenaAIServicePlayerBots", "UAthenaAIServiceManager"
        };
        for (const char* WrapperName : RequiredClasses)
        {
            const UClass* Class = SDK::FindClass(WrapperName + 1);
            if (!Class || !SDK::MemReadable(Class, sizeof(UClass)) || Class->GetPropertiesSize() <= 0)
            {
                LogBotSdkLayoutMismatch(WrapperName, "<class>", 0x1, 0x0);
                MarkClassFailed(WrapperName);
            }
        }

        for (int32 Index = 0; Index < BotSdkLayout::GFieldCount; ++Index)
        {
            const auto& Rule = BotSdkLayout::GFields[Index];
            const UClass* Class = SDK::FindClass(Rule.ClassName + 1);
            if (!Class || !SDK::MemReadable(Class, sizeof(UClass)))
            {
                if (!Rule.bOptional)
                    LogBotSdkLayoutMismatch(Rule.ClassName, Rule.FieldName, 0x1, 0x0);
                MarkClassFailed(Rule.ClassName);
                continue;
            }

            const UField* Property = Class->GetProperty(Rule.FieldName);
            if (!Property)
            {
                if (!Rule.bOptional)
                {
                    LogBotSdkLayoutMismatch(Rule.ClassName, Rule.FieldName, 0x1, 0x0);
                    MarkClassFailed(Rule.ClassName);
                }
                continue;
            }
            if (!SDK::MemReadable(Property, 0x40))
            {
                LogBotSdkLayoutMismatch(Rule.ClassName, Rule.FieldName, 0x1, 0x0);
                MarkClassFailed(Rule.ClassName);
                continue;
            }

            const uint32 RealOffset = SDK::ReadPropertyOffset(
                GetFromOffset<uint32>(Property, Offsets::Offset_Internal));
            const uint32 RealSize = GetFromOffset<uint32>(Property, Offsets::ElementSize);
            const int32 ClassSize = Class->GetPropertiesSize();
            bool bOk = true;

            if (Rule.ExpectedOffset != 0 && RealOffset != Rule.ExpectedOffset)
            {
                LogBotSdkLayoutMismatch(Rule.ClassName, Rule.FieldName,
                    Rule.ExpectedOffset, RealOffset);
                bOk = false;
            }
            else if (RealSize != Rule.ExpectedSize)
            {
                LogBotSdkLayoutMismatch(Rule.ClassName, Rule.FieldName,
                    Rule.ExpectedSize, RealSize);
                bOk = false;
            }
            else if (Rule.Alignment > 1 && (RealOffset % Rule.Alignment) != 0)
            {
                const uint32 ExpectedAligned = RealOffset - (RealOffset % Rule.Alignment);
                LogBotSdkLayoutMismatch(Rule.ClassName, Rule.FieldName,
                    ExpectedAligned, RealOffset);
                bOk = false;
            }
            else if (ClassSize > 0 && (RealOffset > static_cast<uint32>(ClassSize) ||
                RealSize > static_cast<uint32>(ClassSize) - RealOffset))
            {
                const uint32 MaxOffset = ClassSize >= static_cast<int32>(RealSize)
                    ? static_cast<uint32>(ClassSize) - RealSize : 0;
                LogBotSdkLayoutMismatch(Rule.ClassName, Rule.FieldName,
                    MaxOffset, RealOffset);
                bOk = false;
            }

            if (!bOk)
                MarkClassFailed(Rule.ClassName);
        }

        char Summary[256]{};
        std::snprintf(Summary, sizeof(Summary),
            "[BotSDK] layout check manager=%d system=%d spawner=%d controller=%d playerstate=%d world_ai=%d service=%d",
            OutState.bManagerOk ? 1 : 0, OutState.bSystemOk ? 1 : 0,
            OutState.bSpawnerOk ? 1 : 0, OutState.bControllerOk ? 1 : 0,
            OutState.bPlayerStateOk ? 1 : 0, OutState.bWorldAISystemOk ? 1 : 0,
            OutState.bServiceOk ? 1 : 0);
        WriteNativeBotsEventLog("%s", Summary);
        BotReportSetLayoutSummary(Summary);
        return OutState.bManagerOk && OutState.bSystemOk && OutState.bSpawnerOk &&
            OutState.bControllerOk && OutState.bPlayerStateOk &&
            OutState.bWorldAISystemOk && OutState.bServiceOk;
    }

    void RunBotSdkLayoutCheck() noexcept
    {
        if (GBotSdkLayoutState.bChecked)
            return;
        GBotSdkLayoutState.bChecked = true;
        __try
        {
            ValidateBotSdkLayoutUnsafe(GBotSdkLayoutState);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            GBotSdkLayoutState = FBotSdkLayoutState();
            GBotSdkLayoutState.bChecked = true;
            LogBotSdkLayoutMismatch("BotSDK", "layout_check", 0x1, 0x0);
        }
    }

    int CountNativeAliveBots(AFortGameMode* GameMode, AFortGameStateAthena* GameState)
    {
        int Alive = 0;
        if (GameState && GameState->HasPlayerArray())
        {
            for (int32 Index = 0; Index < GameState->PlayerArray.Num(); ++Index)
            {
                auto PlayerState = GameState->PlayerArray[Index];
                if (PlayerState && PlayerState->HasbIsABot() && PlayerState->bIsABot)
                    ++Alive;
            }
        }

        if (Alive == 0 && GameMode && GameMode->HasAliveBots())
            Alive = GameMode->AliveBots.Num();
        return Alive;
    }

    bool ContainsAsciiInsensitive(const std::string& Value, const char* Token)
    {
        if (!Token || !Token[0] || Value.size() < std::strlen(Token))
            return false;
        const size_t TokenLength = std::strlen(Token);
        for (size_t Start = 0; Start + TokenLength <= Value.size(); ++Start)
        {
            bool bMatch = true;
            for (size_t Offset = 0; Offset < TokenLength; ++Offset)
            {
                const unsigned char Left = static_cast<unsigned char>(Value[Start + Offset]);
                const unsigned char Right = static_cast<unsigned char>(Token[Offset]);
                if (std::tolower(Left) != std::tolower(Right))
                {
                    bMatch = false;
                    break;
                }
            }
            if (bMatch)
                return true;
        }
        return false;
    }

    bool IsBotSdkNameMatch(const std::string& Name)
    {
        return ContainsAsciiInsensitive(Name, "AISystem") ||
            ContainsAsciiInsensitive(Name, "AISpawner") ||
            ContainsAsciiInsensitive(Name, "BotManager") ||
            ContainsAsciiInsensitive(Name, "PlayerBots") ||
            ContainsAsciiInsensitive(Name, "Phoebe");
    }

    bool EqualsAsciiInsensitive(const std::string& Value, const char* Expected)
    {
        if (!Expected || Value.size() != std::strlen(Expected))
            return false;
        for (size_t Index = 0; Index < Value.size(); ++Index)
        {
            const unsigned char Left = static_cast<unsigned char>(Value[Index]);
            const unsigned char Right = static_cast<unsigned char>(Expected[Index]);
            if (std::tolower(Left) != std::tolower(Right))
                return false;
        }
        return true;
    }

    bool IsExactBotSpawnFunctionName(const std::string& Name)
    {
        return EqualsAsciiInsensitive(Name, "SpawnBot") ||
            EqualsAsciiInsensitive(Name, "SpawnPlayerBot") ||
            EqualsAsciiInsensitive(Name, "RequestBotSpawn") ||
            EqualsAsciiInsensitive(Name, "SpawnAI");
    }

    std::string SafeSdkName(const FName& Name)
    {
        std::string Result = Name.ToSDKString().c_str();
        if (Result.size() > 128)
            Result.resize(128);
        return Result;
    }

    std::string GetSdkObjectName(const UObject* Object)
    {
        if (!Object || !SDK::MemReadable(Object, sizeof(UObject)))
            return {};
        return SafeSdkName(Object->Name);
    }

    std::string GetSdkClassName(const UClass* Class)
    {
        if (!Class || !SDK::MemReadable(Class, sizeof(UClass)))
            return {};
        return SafeSdkName(Class->Name);
    }

    bool TryReadModernFieldClassNameUnsafe(const UField* Field, char* Out, size_t OutSize)
    {
        if (!Field || !Out || OutSize < 2)
            return false;
        Out[0] = '\0';
        if (!SDK::MemReadable(Field, 0x10))
            return false;

        // Typical FField layout: FFieldClass* at +0x8, FFieldClass::Name (FName) at +0.
        void* FieldClass = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8*>(Field) + 0x8);
        if (!FieldClass || !SDK::MemReadable(FieldClass, 0x30))
            return false;

        const FName Candidate = *reinterpret_cast<const FName*>(FieldClass);
        if (Candidate.ComparisonIndex <= 0 || Candidate.ComparisonIndex > 0x1000000)
            return false;

        auto Text = Candidate.ToSDKString();
        const size_t Length = Text.size();
        if (Length < 4 || Length >= OutSize)
            return false;
        for (size_t Index = 0; Index < Length; ++Index)
        {
            const unsigned char Character = static_cast<unsigned char>(Text[Index]);
            if (Character < 0x20 || Character > 0x7e)
                return false;
        }

        const char* Raw = Text.c_str();
        if (!std::strstr(Raw, "Property") && !std::strstr(Raw, "Field") &&
            !std::strstr(Raw, "Struct") && !std::strstr(Raw, "Class") &&
            !std::strstr(Raw, "Delegate") && !std::strstr(Raw, "Enum"))
        {
            return false;
        }

        std::memcpy(Out, Raw, Length + 1);
        return true;
    }

    bool TryReadModernFieldClassName(const UField* Field, char* Out, size_t OutSize) noexcept
    {
        __try
        {
            return TryReadModernFieldClassNameUnsafe(Field, Out, OutSize);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            if (Out && OutSize)
                Out[0] = '\0';
            return false;
        }
    }

    std::string GetBotSdkPropertyTypeLabel(const UField* Field, bool bModern)
    {
        if (bModern)
        {
            char Buffer[96]{};
            if (TryReadModernFieldClassName(Field, Buffer, sizeof(Buffer)))
                return Buffer;
            return "unknown";
        }

        if (Field && SDK::MemReadable(Field, sizeof(UObject)) && Field->Class &&
            SDK::MemReadable(Field->Class, sizeof(UClass)))
        {
            return SafeSdkName(Field->Class->Name);
        }
        return "unknown";
    }

    std::string BuildBotSdkParamSummary(const UFunction* Function)
    {
        if (!Function)
            return "none";

        auto Params = Function->GetParamsNamed();
        std::string Summary;
        size_t Count = 0;
        for (const auto& Param : Params.NameOffsetMap)
        {
            if (Count >= 8)
            {
                Summary += ";+more";
                break;
            }
            if (Count)
                Summary += ";";

            std::string Name = Param.Name.c_str();
            if (Name.size() > 40)
                Name.resize(40);

            char Buffer[192]{};
            std::snprintf(Buffer, sizeof(Buffer), "%s:size=%u:flags=0x%llx:off=%u",
                Name.c_str(), Param.ElementSize, (unsigned long long)Param.PropertyFlags,
                Param.Offset);
            Summary += Buffer;
            ++Count;
        }

        if (Summary.empty())
            return "none";
        if (Summary.size() > 300)
        {
            Summary.resize(300);
            Summary += "...";
        }
        return Summary;
    }

    struct FBotSdkDiscoveryContext
    {
        std::unordered_set<const UClass*> DumpedClasses;
        std::unordered_set<const UClass*> MatchedClasses;
        int32 DumpedClassCount = 0;
        int32 SkippedClassCount = 0;
        int32 FoundObjectCount = 0;
        int32 OmittedObjectCount = 0;
        FBotSdkSpawnCandidate Candidate;
    };

    void DumpBotSdkClassUnsafe(const UClass* Class, const char* Source,
        FBotSdkDiscoveryContext& Context)
    {
        if (!Class || !SDK::MemReadable(Class, sizeof(UClass)))
            return;
        if (Context.DumpedClasses.contains(Class))
            return;
        if (Context.DumpedClassCount >= 24)
        {
            ++Context.SkippedClassCount;
            return;
        }

        Context.DumpedClasses.insert(Class);
        ++Context.DumpedClassCount;

        const std::string ClassName = GetSdkClassName(Class);
        const UStruct* Super = Class->GetSuper();
        const std::string SuperName = Super ? GetSdkObjectName(reinterpret_cast<const UObject*>(Super)) : std::string();
        WriteNativeBotsLog("[BotSDK] class=%s source=%s super=%s", ClassName.c_str(),
            Source ? Source : "unknown", SuperName.c_str());
        BotReportAddClassHeader(ClassName, Source, SuperName);

        int32 EmittedLines = 0;
        int32 OmittedLines = 0;
        auto CanEmit = [&]() -> bool
        {
            if (EmittedLines < 200)
            {
                ++EmittedLines;
                return true;
            }
            ++OmittedLines;
            return false;
        };

        const bool bModernFields = VersionInfo.FortniteVersion >= 12.10f;
        int32 SuperDepth = 0;
        for (const UStruct* Current = Class; Current && SuperDepth < 32;
            Current = Current->GetSuper(), ++SuperDepth)
        {
            if (!SDK::MemReadable(Current, sizeof(UStruct)))
                break;

            const std::string OwnerName = SafeSdkName(Current->Name);
            const UField* Child = Current->GetChildren();
            for (int32 Guard = 0; Child && Guard < 100000; ++Guard)
            {
                if (!SDK::MemReadable(Child, sizeof(UObject)))
                    break;
                const UClass* ChildClass = Child->Class;
                if (!ChildClass || !SDK::MemReadable(ChildClass, sizeof(UClass)))
                    break;
                const UField* Next = Child->GetNext();

                if ((ChildClass->GetCastFlags() & 0x80000) != 0)
                {
                    const UFunction* Function = reinterpret_cast<const UFunction*>(Child);
                    const std::string FunctionName = SafeSdkName(Function->GetName());
                    const std::string ParamsText = BuildBotSdkParamSummary(Function);
                    if (CanEmit())
                    {
                        WriteNativeBotsLog("[BotSDK] class=%s fn=%s owner=%s params=%s",
                            ClassName.c_str(), FunctionName.c_str(), OwnerName.c_str(),
                            ParamsText.c_str());
                        BotReportAddClassFunction(FunctionName, OwnerName, ParamsText);
                    }
                }
                Child = Next;
            }

            if (bModernFields)
            {
                const UField* Property = Current->GetChildProperties();
                for (int32 Guard = 0; Property && Guard < 100000; ++Guard)
                {
                    if (!SDK::MemReadable(Property, 0x40))
                        break;

                    const FName PropertyNameName = Property->FField_GetName();
                    const std::string PropertyName = SafeSdkName(PropertyNameName);
                    const uint32 Offset = SDK::ReadPropertyOffset(
                        GetFromOffset<uint32>(Property, Offsets::Offset_Internal));
                    const uint32 ElementSize = GetFromOffset<uint32>(Property, Offsets::ElementSize);
                    const uint64 PropertyFlags = GetFromOffset<uint64>(Property, Offsets::PropertyFlags);
                    const std::string TypeName = GetBotSdkPropertyTypeLabel(Property, true);
                    const UField* Next = Property->FField_GetNext();

                    if (CanEmit())
                    {
                        WriteNativeBotsLog(
                            "[BotSDK] prop=%s type=%s class=%s owner=%s offset=0x%X size=%u flags=0x%llx",
                            PropertyName.c_str(), TypeName.c_str(), ClassName.c_str(),
                            OwnerName.c_str(), Offset, ElementSize,
                            (unsigned long long)PropertyFlags);
                        BotReportAddClassProperty(PropertyName, TypeName, Offset,
                            ElementSize, OwnerName);
                    }
                    Property = Next;
                }
            }
            else
            {
                const UField* Property = Current->GetChildren();
                for (int32 Guard = 0; Property && Guard < 100000; ++Guard)
                {
                    if (!SDK::MemReadable(Property, sizeof(UObject)))
                        break;
                    const UClass* PropertyClass = Property->Class;
                    if (!PropertyClass || !SDK::MemReadable(PropertyClass, sizeof(UClass)))
                        break;
                    const UField* Next = Property->GetNext();

                    if ((PropertyClass->GetCastFlags() & 0x80000) == 0)
                    {
                        const std::string PropertyName = SafeSdkName(Property->GetName());
                        const uint32 Offset = SDK::ReadPropertyOffset(
                            GetFromOffset<uint32>(Property, Offsets::Offset_Internal));
                        const uint32 ElementSize = GetFromOffset<uint32>(Property, Offsets::ElementSize);
                        const uint64 PropertyFlags = GetFromOffset<uint64>(Property, Offsets::PropertyFlags);
                        const std::string TypeName = GetBotSdkPropertyTypeLabel(Property, false);

                        if (CanEmit())
                        {
                            WriteNativeBotsLog(
                                "[BotSDK] prop=%s type=%s class=%s owner=%s offset=0x%X size=%u flags=0x%llx",
                                PropertyName.c_str(), TypeName.c_str(), ClassName.c_str(),
                                OwnerName.c_str(), Offset, ElementSize,
                                (unsigned long long)PropertyFlags);
                            BotReportAddClassProperty(PropertyName, TypeName, Offset,
                                ElementSize, OwnerName);
                        }
                    }
                    Property = Next;
                }
            }
        }

        if (OmittedLines > 0)
        {
            WriteNativeBotsLog("[BotSDK] class=%s truncated=%d", ClassName.c_str(), OmittedLines);
            GBotReportState.ClassLines.push_back(BotReportSanitize(
                "  truncated=" + std::to_string(OmittedLines), 185));
        }
        BotReportFlush();
    }

    bool DumpBotSdkClassGuarded(const UClass* Class, const char* Source,
        FBotSdkDiscoveryContext& Context) noexcept
    {
        bool bResult = false;
        __try
        {
            DumpBotSdkClassUnsafe(Class, Source, Context);
            bResult = true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            bResult = false;
        }
        BotReportFlush();
        return bResult;
    }

    void CheckBotSpawnCandidate(UObject* Object, const std::string& ClassName,
        FBotSdkDiscoveryContext& Context)
    {
        if (Context.Candidate.IsValid() || !Object || !IsSaneObject(Object) || !Object->Class)
            return;

        int32 SuperDepth = 0;
        for (const UStruct* Current = Object->Class; Current && SuperDepth < 32;
            Current = Current->GetSuper(), ++SuperDepth)
        {
            if (!SDK::MemReadable(Current, sizeof(UStruct)))
                break;

            const UField* Child = Current->GetChildren();
            for (int32 Guard = 0; Child && Guard < 100000; ++Guard)
            {
                if (!SDK::MemReadable(Child, sizeof(UObject)))
                    break;
                const UClass* ChildClass = Child->Class;
                if (!ChildClass || !SDK::MemReadable(ChildClass, sizeof(UClass)))
                    break;
                const UField* Next = Child->GetNext();

                if ((ChildClass->GetCastFlags() & 0x80000) != 0)
                {
                    const UFunction* Function = reinterpret_cast<const UFunction*>(Child);
                    const std::string FunctionName = SafeSdkName(Function->GetName());
                    if (IsExactBotSpawnFunctionName(FunctionName))
                    {
                        Context.Candidate.Object = Object;
                        Context.Candidate.Function = const_cast<UFunction*>(Function);
                        Context.Candidate.FunctionName = FunctionName;
                        Context.Candidate.ClassName = ClassName;
                        Context.Candidate.Source = "reflection";
                        return;
                    }
                }
                Child = Next;
            }
        }
    }

    bool ObjectBelongsToWorld(UObject* Object, UWorld* World, UObject* GameMode, UObject* GameState)
    {
        if (!Object || !World)
            return false;
        if (Object == World || Object == GameMode || Object == GameState)
            return true;

        UObject* Current = Object;
        for (int32 Depth = 0; Depth < 16; ++Depth)
        {
            if (!IsSaneObject(Current))
                break;
            UObject* Outer = Current->Outer;
            if (!Outer)
                break;
            if (Outer == World || Outer == GameMode || Outer == GameState)
                return true;
            if (World->PersistentLevel && Outer == reinterpret_cast<UObject*>(World->PersistentLevel))
                return true;
            Current = Outer;
        }
        return false;
    }

    bool TryBuildWrapperSpawnCandidate(UObject* BotManager, FBotSdkSpawnCandidate& OutCandidate)
    {
        if (!GBotSdkLayoutState.bManagerOk || !IsSaneObject(BotManager) || !BotManager->Class)
            return false;

        const UClass* ManagerClass = UFortServerBotManagerAthena::StaticClass();
        if (!ManagerClass || !SDK::MemReadable(ManagerClass, sizeof(UClass)) ||
            !BotManager->IsA(ManagerClass))
        {
            return false;
        }

        auto Wrapper = reinterpret_cast<UFortServerBotManagerAthena*>(BotManager);
        UFunction* Function = Wrapper->FindSpawnBotFunction();
        if (!Function || !IsSaneObject(reinterpret_cast<UObject*>(Function)))
            return false;

        OutCandidate.Object = BotManager;
        OutCandidate.Function = Function;
        OutCandidate.FunctionName = SafeSdkName(Function->GetName());
        OutCandidate.ClassName = "FortServerBotManagerAthena";
        OutCandidate.Source = "wrapper";
        return true;
    }

    bool DiscoverBotSdkUnsafe(UWorld* World, AFortGameMode* GameMode,
        AFortGameStateAthena* GameState, UObject* BotManager, FNativeBotsRuntimeState& State)
    {
        FBotSdkDiscoveryContext Context;

        if (IsSaneObject(BotManager) && BotManager->Class)
        {
            const std::string ClassName = GetSdkClassName(BotManager->Class);
            const std::string ObjectName = GetSdkObjectName(BotManager);
            WriteNativeBotsLog("[BotSDK] class=%s source=botmanager object=%s",
                ClassName.c_str(), ObjectName.c_str());
            if (!DumpBotSdkClassGuarded(BotManager->Class, "botmanager", Context))
            {
                WriteNativeBotsLog("[BotSDK] class=%s dump=failed reason=exception",
                    ClassName.c_str());
            }
            FBotSdkSpawnCandidate WrapperCandidate;
            if (TryBuildWrapperSpawnCandidate(BotManager, WrapperCandidate))
            {
                WriteNativeBotsLog("[BotSDK] wrapper candidate fn=%s class=%s object=%s",
                    WrapperCandidate.FunctionName.c_str(),
                    WrapperCandidate.ClassName.c_str(), ObjectName.c_str());
            }
        }
        else
        {
            WriteNativeBotsLog("[BotSDK] class=<none> source=botmanager object=<missing>");
        }

        if (IsSaneObject(reinterpret_cast<UObject*>(GameState)) && GameState->Class)
        {
            const std::string ClassName = GetSdkClassName(GameState->Class);
            const std::string ObjectName = GetSdkObjectName(reinterpret_cast<UObject*>(GameState));
            WriteNativeBotsLog("[BotSDK] class=%s source=gamestate object=%s", ClassName.c_str(),
                ObjectName.c_str());
            if (!DumpBotSdkClassGuarded(GameState->Class, "gamestate", Context))
            {
                WriteNativeBotsLog("[BotSDK] class=%s dump=failed reason=exception",
                    ClassName.c_str());
            }
        }
        else
        {
            WriteNativeBotsLog("[BotSDK] class=<none> source=gamestate object=<missing>");
        }

        const UClass* ClassClass = UClass::StaticClass();
        const int32 NumObjects = TUObjectArray::Num();
        if (NumObjects <= 0 || NumObjects > 5000000)
            return false;

        std::vector<const UClass*> MatchedClasses;
        for (int32 Index = 0; Index < NumObjects; ++Index)
        {
            const FUObjectItem* Item = TUObjectArray::GetItemByIndex(Index);
            if (!Item || (Item->GetFlags() & 0x20))
                continue;
            UObject* Object = const_cast<UObject*>(Item->GetObject());
            if (!Object || !SDK::MemReadable(Object, sizeof(UObject)) || !Object->Class ||
                !SDK::MemReadable(Object->Class, sizeof(UClass)))
            {
                continue;
            }
            if (ClassClass && Object->Class != ClassClass)
                continue;

            const std::string ClassName = SafeSdkName(Object->Name);
            if (!IsBotSdkNameMatch(ClassName))
                continue;

            const UClass* MatchedClass = reinterpret_cast<const UClass*>(Object);
            if (Context.MatchedClasses.insert(MatchedClass).second)
            {
                MatchedClasses.push_back(MatchedClass);
                WriteNativeBotsLog("[BotSDK] class=%s source=staticclass", ClassName.c_str());
                if (!DumpBotSdkClassGuarded(MatchedClass, "staticclass", Context))
                {
                    WriteNativeBotsLog("[BotSDK] class=%s dump=failed reason=exception",
                        ClassName.c_str());
                }
            }
        }

        for (int32 Index = 0; Index < NumObjects; ++Index)
        {
            const FUObjectItem* Item = TUObjectArray::GetItemByIndex(Index);
            if (!Item || (Item->GetFlags() & 0x20))
                continue;
            UObject* Object = const_cast<UObject*>(Item->GetObject());
            if (!IsSaneObject(Object) || Object->IsDefaultObject() || !Object->Class)
                continue;
            if (ClassClass && Object->Class == ClassClass)
                continue;
            if (!Context.MatchedClasses.contains(Object->Class))
                continue;
            if (Object == BotManager)
                continue;

            const std::string ObjectName = SafeSdkName(Object->Name);
            const std::string ClassName = GetSdkClassName(Object->Class);
            const bool bInWorld = ObjectBelongsToWorld(Object, World,
                reinterpret_cast<UObject*>(GameMode), reinterpret_cast<UObject*>(GameState));

            if (Context.FoundObjectCount < 80)
            {
                WriteNativeBotsLog("[BotSDK] object=%s class=%s in_world=%d",
                    ObjectName.c_str(), ClassName.c_str(), bInWorld ? 1 : 0);
                ++Context.FoundObjectCount;
            }
            else
            {
                ++Context.OmittedObjectCount;
            }

            // Class was already dumped from its class object; keep the guard in case it was skipped.
            DumpBotSdkClassGuarded(Object->Class, bInWorld ? "world" : "global", Context);
            CheckBotSpawnCandidate(Object, ClassName, Context);
        }

        if (Context.OmittedObjectCount > 0)
        {
            WriteNativeBotsLog("[BotSDK] objects truncated=%d limit=80", Context.OmittedObjectCount);
        }
        if (Context.SkippedClassCount > 0)
        {
            WriteNativeBotsLog("[BotSDK] classes truncated=%d limit=24", Context.SkippedClassCount);
        }

        if (!Context.Candidate.IsValid() && IsSaneObject(reinterpret_cast<UObject*>(GameState)) &&
            GameState->Class)
        {
            CheckBotSpawnCandidate(reinterpret_cast<UObject*>(GameState),
                GetSdkClassName(GameState->Class), Context);
        }

        State.SpawnCandidate = Context.Candidate;
        if (State.SpawnCandidate.IsValid())
        {
            WriteNativeBotsLog("[BotSDK] spawn candidate source=%s fn=%s class=%s object=%s",
                State.SpawnCandidate.Source.empty() ? "unknown" : State.SpawnCandidate.Source.c_str(),
                State.SpawnCandidate.FunctionName.c_str(),
                State.SpawnCandidate.ClassName.c_str(),
                GetSdkObjectName(State.SpawnCandidate.Object).c_str());
        }
        else
        {
            WriteNativeBotsLog("[BotSDK] spawn candidate=none");
        }
        return true;
    }

    bool RunBotSdkDiscovery(UWorld* World, AFortGameMode* GameMode,
        AFortGameStateAthena* GameState, UObject* BotManager,
        FNativeBotsRuntimeState& State) noexcept
    {
        __try
        {
            return DiscoverBotSdkUnsafe(World, GameMode, GameState, BotManager, State);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

#if 0
    bool PrepareBotSpawnParams(const UFunction* Function, UWorld* World, UObject* GameMode,
        UObject* GameState, UObject* BotManager, std::vector<uint8>& OutBuffer,
        std::string& OutReason)
    {
        OutReason.clear();
        if (!Function)
        {
            OutReason = "function_missing";
            return false;
        }

        auto Params = Function->GetParamsNamed();
        if (Params.Size == 0)
            return true;
        if (Params.Size > 0x400 || Params.NameOffsetMap.size() > 32)
        {
            OutReason = "params_too_large";
            return false;
        }

        OutBuffer.assign(Params.Size, 0);
        constexpr uint64 CPF_Parm = 0x80;
        constexpr uint64 CPF_OutParm = 0x100;
        constexpr uint64 CPF_ReturnParm = 0x400;
        constexpr uint64 CPF_ReferenceParm = 0x8000000;

        for (const auto& Param : Params.NameOffsetMap)
        {
            if (!(Param.PropertyFlags & CPF_Parm))
                continue;
            if (Param.PropertyFlags & CPF_ReturnParm)
                continue;
            if ((Param.PropertyFlags & CPF_OutParm) && !(Param.PropertyFlags & CPF_ReferenceParm))
                continue;
            if (Param.Offset > Params.Size || Param.ElementSize > Params.Size - Param.Offset)
            {
                OutReason = "bad_param_layout";
                return false;
            }

            std::string Name = Param.Name.c_str();
            if (Name.size() > 48)
                Name.resize(48);
            std::string Lower = Name;
            for (char& Character : Lower)
                Character = static_cast<char>(std::tolower(static_cast<unsigned char>(Character)));

            const bool bCountName = Lower.find("count") != std::string::npos ||
                Lower.find("num") != std::string::npos ||
                Lower.find("amount") != std::string::npos ||
                Lower.find("number") != std::string::npos;

            if (bCountName && (Param.ElementSize == 1 || Param.ElementSize == 4 ||
                Param.ElementSize == 8))
            {
                int64 Value = 1;
                std::memcpy(OutBuffer.data() + Param.Offset, &Value,
                    static_cast<size_t>(Param.ElementSize));
                continue;
            }

            if (Param.ElementSize == sizeof(void*))
            {
                void* Value = nullptr;
                if (Lower.find("gamestate") != std::string::npos)
                    Value = GameState;
                else if (Lower.find("gamemode") != std::string::npos)
                    Value = GameMode;
                else if (Lower.find("botmanager") != std::string::npos || Lower == "manager" ||
                    Lower.find("serverbot") != std::string::npos)
                    Value = BotManager;
                else if (Lower.find("world") != std::string::npos)
                    Value = World;
                else
                {
                    OutReason = "unknown_pointer_param:" + Name;
                    return false;
                }
                std::memcpy(OutBuffer.data() + Param.Offset, &Value, sizeof(void*));
                continue;
            }

            if (Param.ElementSize == 1)
            {
                uint8 Value = 0;
                if (!Lower.empty() && Lower[0] == 'b' &&
                    (Lower.find("enable") != std::string::npos ||
                        Lower.find("spawn") != std::string::npos ||
                        Lower.find("force") != std::string::npos ||
                        Lower.find("async") != std::string::npos))
                {
                    Value = 1;
                }
                OutBuffer[Param.Offset] = Value;
                continue;
            }

            if (Param.ElementSize == 4)
            {
                int32 Value = 0;
                if (Lower.find("team") != std::string::npos)
                    Value = 0;
                std::memcpy(OutBuffer.data() + Param.Offset, &Value, sizeof(Value));
                continue;
            }

            if (Param.ElementSize == 8)
            {
                int64 Value = 0;
                std::memcpy(OutBuffer.data() + Param.Offset, &Value, sizeof(Value));
                continue;
            }

            OutReason = "unsupported_param:" + Name;
            return false;
        }

        return true;
    }

    bool InvokeBotSpawnUnsafe(UObject* Object, UFunction* Function, void* Params)
    {
        Object->ProcessEvent(Function, Params);
        return true;
    }

    bool InvokeBotSpawnGuarded(UObject* Object, UFunction* Function, void* Params) noexcept
    {
        __try
        {
            return InvokeBotSpawnUnsafe(Object, Function, Params);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    void RunBotSdkSpawnAttempt(UWorld* World, UObject* GameMode, UObject* GameState,
        UObject* BotManager, FNativeBotsRuntimeState& State)
    {
        FBotSdkSpawnCandidate Candidate = State.SpawnCandidate;
        if (!Candidate.IsValid() || !IsSaneObject(Candidate.Object) ||
            !IsSaneObject(reinterpret_cast<UObject*>(Candidate.Function)))
        {
            WriteNativeBotsLog("[BotSDK] try fn=none result=failed reason=no_matching_function");
            return;
        }

        if (Candidate.Source == "wrapper" && !kBotSdkDirectSpawnEnabled)
        {
            WriteNativeBotsLog(
                "[BotSDK] spawn prepared source=wrapper fn=%s result=deferred reason=r8_direct_spawn_disabled",
                Candidate.FunctionName.c_str());
            return;
        }

        std::vector<uint8> ParamsBuffer;
        std::string Reason;
        if (!PrepareBotSpawnParams(Candidate.Function, World, GameMode, GameState, BotManager,
                ParamsBuffer, Reason))
        {
            WriteNativeBotsLog("[BotSDK] try fn=%s result=failed reason=%s",
                Candidate.FunctionName.c_str(), Reason.c_str());
            return;
        }

        const bool bSucceeded = InvokeBotSpawnGuarded(Candidate.Object, Candidate.Function,
            ParamsBuffer.empty() ? nullptr : ParamsBuffer.data());
        if (bSucceeded)
        {
            WriteNativeBotsLog("[BotSDK] try fn=%s result=ok", Candidate.FunctionName.c_str());
        }
        else
        {
            WriteNativeBotsLog("[BotSDK] try fn=%s result=failed reason=exception",
                Candidate.FunctionName.c_str());
        }
    }

    void NativeBotsTickUnsafe()
    {
        if (!FConfiguration::bPlayerBots.load(std::memory_order_acquire))
        {
            NativeBots::GStatus.store(static_cast<int>(NativeBots::EStatus::Disabled),
                std::memory_order_release);
            NativeBots::GAlive.store(0, std::memory_order_release);
            NativeBots::GRequested.store(0, std::memory_order_release);
            NativeBots::GSpawned.store(0, std::memory_order_release);
            NativeBots::GFailed.store(0, std::memory_order_release);
            GNativeBotsState.LastStateLogMs = 0;
            GNativeBotsState.LoggedUnavailableReason.clear();
            return;
        }

        RunBotSdkLayoutCheck();

        UWorld* World = UWorld::GetWorld();
        AFortGameMode* GameMode = World && World->AuthorityGameMode
                ? (AFortGameMode*)World->AuthorityGameMode : nullptr;
        AFortGameStateAthena* GameState = World ? (AFortGameStateAthena*)World->GameState : nullptr;
        if (GameMode && GameMode->GameState)
            GameState = GameMode->GameState;

        if (World != GNativeBotsState.World)
        {
            GNativeBotsState.World = World;
            GNativeBotsState.GameState = nullptr;
            ResetNativeBotsMatchState();
        }

        if (!World || !GameMode || !GameState)
        {
            NativeBots::GStatus.store(static_cast<int>(NativeBots::EStatus::Unavailable),
                std::memory_order_release);
            NativeBots::GAlive.store(0, std::memory_order_release);
            NativeBots::GRequested.store(0, std::memory_order_release);
            NativeBots::GSpawned.store(0, std::memory_order_release);
            NativeBots::GFailed.store(0, std::memory_order_release);
            return;
        }

        if ((UObject*)GameState != GNativeBotsState.GameState)
        {
            GNativeBotsState.GameState = (UObject*)GameState;
            ResetNativeBotsMatchState();
        }

        int Requested = FConfiguration::BotCount.load(std::memory_order_acquire);
        if (Requested < 0)
            Requested = 0;
        if (Requested > 100)
            Requested = 100;

        UObject* BotManager = GameMode->HasServerBotManager()
                ? GameMode->ServerBotManager : nullptr;
        const char* Reason = "sdk_missing_athena_ai";
        if (!IsSaneObject(BotManager))
            Reason = "server_bot_manager_missing";
        else if (!BotManager->GetFunction("SpawnBot"))
            Reason = "spawnbot_function_missing";

        const bool bVerbose = FConfiguration::bVerboseDiag.load(std::memory_order_acquire);
        if (bVerbose)
        {
            if (!GNativeBotsState.bDiscoveryDone)
            {
                GNativeBotsState.bDiscoveryDone = true;
                GNativeBotsState.SpawnCandidate.Reset();
                if (!RunBotSdkDiscovery(World, GameMode, GameState, BotManager,
                        GNativeBotsState))
                {
                    GNativeBotsState.SpawnCandidate.Reset();
                    WriteNativeBotsLog("[BotSDK] discovery failed reason=exception");
                }
            }
            if (!GNativeBotsState.bSpawnAttemptDone)
            {
                GNativeBotsState.bSpawnAttemptDone = true;
                RunBotSdkSpawnAttempt(World, reinterpret_cast<UObject*>(GameMode),
                    reinterpret_cast<UObject*>(GameState), BotManager, GNativeBotsState);
            }
        }

        // Analysis round: one reflected spawn attempt at most; status stays unavailable.
        NativeBots::GStatus.store(static_cast<int>(NativeBots::EStatus::Unavailable),
            std::memory_order_release);
        NativeBots::GAlive.store(CountNativeAliveBots(GameMode, GameState),
            std::memory_order_release);
        NativeBots::GRequested.store(Requested, std::memory_order_release);
        NativeBots::GSpawned.store(0, std::memory_order_release);
        NativeBots::GFailed.store(0, std::memory_order_release);

        if (!bVerbose)
        {
            GNativeBotsState.LastStateLogMs = 0;
            GNativeBotsState.LoggedUnavailableReason.clear();
            return;
        }

        const ULONGLONG Now = GetTickCount64();
        if (GNativeBotsState.LoggedUnavailableReason != Reason)
        {
            WriteNativeBotsLog("[Bots] native unavailable reason=%s", Reason);
            GNativeBotsState.LoggedUnavailableReason = Reason;
        }

        if (GNativeBotsState.LastStateLogMs == 0 ||
            Now >= GNativeBotsState.LastStateLogMs + 10000)
        {
            WriteNativeBotsLog("[Bots] alive=%d requested=%d spawned=%d failed=%d",
                NativeBots::GAlive.load(std::memory_order_acquire), Requested, 0, 0);
            GNativeBotsState.LastStateLogMs = Now;
        }
    }

    void NativeBotsHandleException()
    {
        NativeBots::GStatus.store(static_cast<int>(NativeBots::EStatus::Unavailable),
            std::memory_order_release);
        NativeBots::GAlive.store(0, std::memory_order_release);
        NativeBots::GRequested.store(0, std::memory_order_release);
        NativeBots::GSpawned.store(0, std::memory_order_release);
        NativeBots::GFailed.store(0, std::memory_order_release);

        static ULONGLONG LastExceptionLogMs = 0;
        const ULONGLONG Now = GetTickCount64();
        if (FConfiguration::bPlayerBots.load(std::memory_order_acquire) &&
            FConfiguration::bVerboseDiag.load(std::memory_order_acquire) &&
            (LastExceptionLogMs == 0 || Now >= LastExceptionLogMs + 10000))
        {
            LastExceptionLogMs = Now;
            WriteNativeBotsLog("[Bots] native unavailable reason=exception");
        }
    }
#endif

    struct FBotSpawnReturnParam
    {
        uint32 Offset = 0;
        uint32 Size = 0;
        uint64 Flags = 0;
        bool bFound = false;
    };

    struct FBotSpawnInvocationContext
    {
        UWorld* World = nullptr;
        UObject* GameMode = nullptr;
        UObject* GameState = nullptr;
        UObject* BotManager = nullptr;
        UObject* Spawner = nullptr;
        UObject* BotCustomizationData = nullptr;
        UObject* ComponentList = nullptr;
        AActor* HostController = nullptr;
        AActor* HostPawn = nullptr;
        const UClass* ActorClass = nullptr;
        FVector SpawnLocation{};
        FRotator SpawnRotation{};
    };

    std::string LowerAscii(std::string Value)
    {
        for (char& Character : Value)
            Character = static_cast<char>(std::tolower(static_cast<unsigned char>(Character)));
        return Value;
    }

    bool WriteVectorParam(uint8* Dest, uint32 Size, const FVector& Value)
    {
        if (!Dest)
            return false;
        if (Size == 0x18)
        {
            const double X = Value.X, Y = Value.Y, Z = Value.Z;
            std::memcpy(Dest, &X, sizeof(double));
            std::memcpy(Dest + 8, &Y, sizeof(double));
            std::memcpy(Dest + 16, &Z, sizeof(double));
            return true;
        }
        if (Size == 0x0c)
        {
            const float X = static_cast<float>(Value.X), Y = static_cast<float>(Value.Y),
                Z = static_cast<float>(Value.Z);
            std::memcpy(Dest, &X, sizeof(float));
            std::memcpy(Dest + 4, &Y, sizeof(float));
            std::memcpy(Dest + 8, &Z, sizeof(float));
            return true;
        }
        return false;
    }

    bool WriteRotatorParam(uint8* Dest, uint32 Size, const FRotator& Value)
    {
        if (!Dest)
            return false;
        if (Size == 0x18)
        {
            const double Pitch = Value.Pitch, Yaw = Value.Yaw, Roll = Value.Roll;
            std::memcpy(Dest, &Pitch, sizeof(double));
            std::memcpy(Dest + 8, &Yaw, sizeof(double));
            std::memcpy(Dest + 16, &Roll, sizeof(double));
            return true;
        }
        if (Size == 0x0c)
        {
            const float Pitch = static_cast<float>(Value.Pitch), Yaw = static_cast<float>(Value.Yaw),
                Roll = static_cast<float>(Value.Roll);
            std::memcpy(Dest, &Pitch, sizeof(float));
            std::memcpy(Dest + 4, &Yaw, sizeof(float));
            std::memcpy(Dest + 8, &Roll, sizeof(float));
            return true;
        }
        return false;
    }

    bool WriteTransformParam(uint8* Dest, uint32 Size, const FVector& Location,
        const FRotator& Rotation)
    {
        if (!Dest)
            return false;
        FRotator RotCopy = Rotation;
        FQuat RotationQuat = RotCopy;
        FTransform Transform(Location, RotationQuat, FVector(1.0, 1.0, 1.0));
        const uint32 TransformSize = static_cast<uint32>(Transform.Size());
        if (Size < TransformSize || TransformSize > 0x100)
            return false;
        std::memcpy(Dest, &Transform, TransformSize);
        return true;
    }

    bool PrepareBotSpawnParams(const UFunction* Function,
        const FBotSpawnInvocationContext& Context, std::vector<uint8>& OutBuffer,
        FBotSpawnReturnParam& OutReturn, std::string& OutReason)
    {
        OutReason.clear();
        OutReturn = FBotSpawnReturnParam();
        if (!Function)
        {
            OutReason = "function_missing";
            return false;
        }

        auto Params = Function->GetParamsNamed();
        if (Params.Size == 0)
            return true;
        if (Params.Size > 0x400 || Params.NameOffsetMap.size() > 32)
        {
            OutReason = "params_too_large";
            return false;
        }

        OutBuffer.assign(Params.Size, 0);
        constexpr uint64 CPF_Parm = 0x80;
        constexpr uint64 CPF_OutParm = 0x100;
        constexpr uint64 CPF_ReturnParm = 0x400;
        constexpr uint64 CPF_ReferenceParm = 0x8000000;

        // R12: 28.30-CL-31511038 dump confirms this exact parameter list:
        // int32 RequestSpawn(UFortAthenaAISpawnerDataComponentList* AISpawnerComponentList,
        //     FTransform& SpawnTransform, bool bUrgentRequest)
        // Match names and sizes exactly; reject any other layout.
        const std::string FunctionName = LowerAscii(SafeSdkName(Function->GetName()));
        if (FunctionName == "requestspawn")
        {
            bool bSeenList = false;
            bool bSeenTransform = false;
            bool bSeenUrgent = false;
            for (const auto& Param : Params.NameOffsetMap)
            {
                if (!(Param.PropertyFlags & CPF_Parm))
                    continue;
                if (Param.Offset > Params.Size || Param.ElementSize > Params.Size - Param.Offset)
                {
                    OutReason = "bad_param_layout";
                    return false;
                }
                if (Param.PropertyFlags & CPF_ReturnParm)
                {
                    if (Param.ElementSize != 4)
                    {
                        OutReason = "requestspawn_bad_return";
                        return false;
                    }
                    OutReturn.bFound = true;
                    OutReturn.Offset = Param.Offset;
                    OutReturn.Size = Param.ElementSize;
                    OutReturn.Flags = Param.PropertyFlags;
                    continue;
                }

                const std::string Name = Param.Name.c_str();
                const std::string Lower = LowerAscii(Name);
                uint8* Dest = OutBuffer.data() + Param.Offset;
                if (Lower == "aispawnercomponentlist")
                {
                    if (Param.ElementSize != sizeof(void*) || bSeenList)
                    {
                        OutReason = "requestspawn_bad_param:" + Name;
                        return false;
                    }
                    if (!Context.ComponentList)
                    {
                        OutReason = "component_list_missing";
                        return false;
                    }
                    void* Value = Context.ComponentList;
                    std::memcpy(Dest, &Value, sizeof(void*));
                    bSeenList = true;
                }
                else if (Lower == "spawntransform")
                {
                    if (Param.ElementSize != 0x60 || bSeenTransform)
                    {
                        OutReason = "requestspawn_bad_param:" + Name;
                        return false;
                    }
                    if (!WriteTransformParam(Dest, Param.ElementSize, Context.SpawnLocation,
                            Context.SpawnRotation))
                    {
                        OutReason = "transform_write_failed:" + Name;
                        return false;
                    }
                    bSeenTransform = true;
                }
                else if (Lower == "burgentrequest")
                {
                    if (Param.ElementSize != 1 || bSeenUrgent)
                    {
                        OutReason = "requestspawn_bad_param:" + Name;
                        return false;
                    }
                    *Dest = 1;
                    bSeenUrgent = true;
                }
                else
                {
                    OutReason = "requestspawn_unexpected_param:" + Name;
                    return false;
                }
            }
            if (!OutReturn.bFound)
            {
                OutReason = "requestspawn_bad_return";
                return false;
            }
            if (!bSeenList || !bSeenTransform || !bSeenUrgent)
            {
                OutReason = "requestspawn_missing_param";
                return false;
            }
            return true;
        }

        // R13: 28.30-CL-31511038 dump confirms this exact signature:
        // APawn* SpawnAI(FVector& InSpawnLocation, FRotator& InSpawnRotation,
        //     UFortAthenaAISpawnerDataComponentList* AISpawnerComponentList)
        // Match names and sizes exactly; reject any other layout.
        if (FunctionName == "spawnai")
        {
            bool bSeenLocation = false;
            bool bSeenRotation = false;
            bool bSeenList = false;
            for (const auto& Param : Params.NameOffsetMap)
            {
                if (!(Param.PropertyFlags & CPF_Parm))
                    continue;
                if (Param.Offset > Params.Size || Param.ElementSize > Params.Size - Param.Offset)
                {
                    OutReason = "layout_mismatch";
                    return false;
                }
                if (Param.PropertyFlags & CPF_ReturnParm)
                {
                    if (Param.ElementSize != sizeof(void*))
                    {
                        OutReason = "layout_mismatch";
                        return false;
                    }
                    OutReturn.bFound = true;
                    OutReturn.Offset = Param.Offset;
                    OutReturn.Size = Param.ElementSize;
                    OutReturn.Flags = Param.PropertyFlags;
                    continue;
                }

                const std::string Name = Param.Name.c_str();
                uint8* Dest = OutBuffer.data() + Param.Offset;
                if (Name == "InSpawnLocation")
                {
                    if (Param.ElementSize != 0x18 || bSeenLocation ||
                        !WriteVectorParam(Dest, Param.ElementSize, Context.SpawnLocation))
                    {
                        OutReason = "layout_mismatch";
                        return false;
                    }
                    bSeenLocation = true;
                }
                else if (Name == "InSpawnRotation")
                {
                    if (Param.ElementSize != 0x18 || bSeenRotation ||
                        !WriteRotatorParam(Dest, Param.ElementSize, Context.SpawnRotation))
                    {
                        OutReason = "layout_mismatch";
                        return false;
                    }
                    bSeenRotation = true;
                }
                else if (Name == "AISpawnerComponentList")
                {
                    if (Param.ElementSize != sizeof(void*) || bSeenList)
                    {
                        OutReason = "layout_mismatch";
                        return false;
                    }
                    if (!Context.ComponentList)
                    {
                        OutReason = "component_list_missing";
                        return false;
                    }
                    void* Value = Context.ComponentList;
                    std::memcpy(Dest, &Value, sizeof(void*));
                    bSeenList = true;
                }
                else
                {
                    OutReason = "layout_mismatch";
                    return false;
                }
            }
            if (!OutReturn.bFound || !bSeenLocation || !bSeenRotation || !bSeenList)
            {
                OutReason = "layout_mismatch";
                return false;
            }
            return true;
        }

        for (const auto& Param : Params.NameOffsetMap)
        {
            if (!(Param.PropertyFlags & CPF_Parm))
                continue;
            if (Param.Offset > Params.Size || Param.ElementSize > Params.Size - Param.Offset)
            {
                OutReason = "bad_param_layout";
                return false;
            }
            if (Param.PropertyFlags & CPF_ReturnParm)
            {
                OutReturn.bFound = true;
                OutReturn.Offset = Param.Offset;
                OutReturn.Size = Param.ElementSize;
                OutReturn.Flags = Param.PropertyFlags;
                continue;
            }
            if ((Param.PropertyFlags & CPF_OutParm) && !(Param.PropertyFlags & CPF_ReferenceParm))
                continue;

            const std::string Name = Param.Name.c_str();
            const std::string Lower = LowerAscii(Name);
            uint8* Dest = OutBuffer.data() + Param.Offset;

            if (Param.ElementSize == sizeof(void*))
            {
                void* Value = nullptr;
                if (Lower.find("component") != std::string::npos ||
                    Lower.find("spawnerdata") != std::string::npos)
                {
                    if (!Context.ComponentList)
                    {
                        OutReason = "component_list_missing";
                        return false;
                    }
                    Value = Context.ComponentList;
                }
                else if (Lower.find("class") != std::string::npos)
                    Value = const_cast<UClass*>(Context.ActorClass);
                else if (Lower.find("custom") != std::string::npos ||
                    Lower.find("botdata") != std::string::npos ||
                    Lower.find("data") != std::string::npos)
                    Value = Context.BotCustomizationData;
                else if (Lower.find("gamestate") != std::string::npos)
                    Value = Context.GameState;
                else if (Lower.find("gamemode") != std::string::npos)
                    Value = Context.GameMode;
                else if (Lower.find("botmanager") != std::string::npos ||
                    Lower == "manager" || Lower.find("serverbot") != std::string::npos)
                    Value = Context.BotManager;
                else if (Lower.find("spawner") != std::string::npos)
                    Value = Context.Spawner;
                else if (Lower.find("world") != std::string::npos)
                    Value = Context.World;
                else if (Lower.find("controller") != std::string::npos ||
                    Lower.find("instigator") != std::string::npos ||
                    Lower.find("owner") != std::string::npos ||
                    Lower.find("requester") != std::string::npos ||
                    Lower.find("player") != std::string::npos || Lower == "pc")
                    Value = Context.HostController;
                else if (Lower.find("pawn") != std::string::npos)
                    Value = Context.HostPawn;
                // Unknown pointer parameters (callbacks/delegates/optional) stay null.
                std::memcpy(Dest, &Value, sizeof(void*));
                continue;
            }

            if (Lower.find("transform") != std::string::npos &&
                (Param.ElementSize == 0x60 || Param.ElementSize == 0x30))
            {
                if (!WriteTransformParam(Dest, Param.ElementSize, Context.SpawnLocation,
                        Context.SpawnRotation))
                {
                    OutReason = "transform_write_failed:" + Name;
                    return false;
                }
                continue;
            }

            if (Lower.find("location") != std::string::npos ||
                Lower.find("position") != std::string::npos || Lower == "loc" ||
                Lower.find("origin") != std::string::npos)
            {
                if (!WriteVectorParam(Dest, Param.ElementSize, Context.SpawnLocation))
                {
                    OutReason = "location_write_failed:" + Name;
                    return false;
                }
                continue;
            }

            if (Lower.find("rotation") != std::string::npos ||
                Lower.find("rotator") != std::string::npos || Lower == "rot" ||
                Lower.find("facing") != std::string::npos)
            {
                if (!WriteRotatorParam(Dest, Param.ElementSize, Context.SpawnRotation))
                {
                    OutReason = "rotation_write_failed:" + Name;
                    return false;
                }
                continue;
            }

            if (Param.ElementSize == 1)
            {
                uint8 Value = 0;
                if (Lower.find("force") != std::string::npos ||
                    Lower.find("urgent") != std::string::npos ||
                    Lower.find("async") != std::string::npos ||
                    Lower.find("enable") != std::string::npos)
                    Value = 1;
                *Dest = Value;
                continue;
            }

            if (Param.ElementSize == 4)
            {
                int32 Value = 0;
                if (Lower.find("count") != std::string::npos ||
                    Lower.find("num") != std::string::npos ||
                    Lower.find("amount") != std::string::npos ||
                    Lower.find("number") != std::string::npos)
                    Value = 1;
                std::memcpy(Dest, &Value, sizeof(Value));
                continue;
            }

            if (Param.ElementSize <= 0x400)
            {
                // Structs (runtime customization data, tags, small params) start zeroed.
                continue;
            }

            OutReason = "unsupported_param:" + Name;
            return false;
        }
        return true;
    }

    void CollectBotStates(AFortGameStateAthena* GameState,
        std::vector<AFortPlayerStateAthena*>& OutStates)
    {
        OutStates.clear();
        if (!IsSaneObject(reinterpret_cast<UObject*>(GameState)) ||
            !GameState->HasPlayerArray())
            return;
        const int32 Count = GameState->PlayerArray.Num();
        if (Count <= 0 || Count > 4096)
            return;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            auto State = GameState->PlayerArray[Index];
            if (IsSaneObject(reinterpret_cast<UObject*>(State)) &&
                State->HasbIsABot() && State->bIsABot)
                OutStates.push_back(State);
        }
    }

    AFortPlayerStateAthena* FindNewBotState(AFortGameStateAthena* GameState,
        const std::vector<AFortPlayerStateAthena*>& Before)
    {
        std::vector<AFortPlayerStateAthena*> After;
        CollectBotStates(GameState, After);
        for (auto State : After)
        {
            if (std::find(Before.begin(), Before.end(), State) == Before.end())
                return State;
        }
        return nullptr;
    }

    UObject* ScanFirstObjectOfClass(const char* BaseClassName)
    {
        const UClass* BaseClass = SDK::FindClass(BaseClassName);
        if (!BaseClass || !SDK::MemReadable(BaseClass, sizeof(UClass)))
            return nullptr;
        const UClass* ClassClass = UClass::StaticClass();
        const int32 NumObjects = TUObjectArray::Num();
        if (NumObjects <= 0 || NumObjects > 5000000)
            return nullptr;
        for (int32 Index = 0; Index < NumObjects; ++Index)
        {
            const FUObjectItem* Item = TUObjectArray::GetItemByIndex(Index);
            if (!Item || (Item->GetFlags() & 0x20))
                continue;
            UObject* Object = const_cast<UObject*>(Item->GetObject());
            if (!IsSaneObject(Object) || Object->IsDefaultObject() || !Object->Class)
                continue;
            if (ClassClass && Object->Class == ClassClass)
                continue;
            if (Object->Class->IsA(BaseClass))
                return Object;
        }
        return nullptr;
    }

    UObject* GetBotCustomizationData(FNativeBotsRuntimeState& State)
    {
        if (State.bCustomizationScanDone)
            return State.BotCustomizationData;
        State.bCustomizationScanDone = true;
        State.BotCustomizationData = ScanFirstObjectOfClass("FortAthenaAIBotCustomizationData");
        if (!State.BotCustomizationData)
        {
            const UClass* Class = SDK::FindClass("FortAthenaAIBotCustomizationData");
            if (Class && SDK::MemReadable(Class, sizeof(UClass)))
                State.BotCustomizationData = const_cast<UObject*>(Class->GetDefaultObj());
        }
        return State.BotCustomizationData;
    }

    bool InvokeBotSpawnGuarded(UObject* Object, UFunction* Function, void* Params) noexcept
    {
        __try
        {
            Object->ProcessEvent(Function, Params);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool BuildCreateComponentParams(UFunction* Function, void* ClassArg, void* OuterArg,
        std::vector<uint8>& OutBuffer, FBotSpawnReturnParam& OutReturn)
    {
        OutReturn = FBotSpawnReturnParam();
        if (!Function)
            return false;
        auto Params = Function->GetParamsNamed();
        if (Params.Size == 0 || Params.Size > 0x100 || Params.NameOffsetMap.size() > 8)
            return false;
        OutBuffer.assign(Params.Size, 0);
        constexpr uint64 CPF_Parm = 0x80;
        constexpr uint64 CPF_OutParm = 0x100;
        constexpr uint64 CPF_ReturnParm = 0x400;
        constexpr uint64 CPF_ReferenceParm = 0x8000000;
        for (const auto& Param : Params.NameOffsetMap)
        {
            if (!(Param.PropertyFlags & CPF_Parm))
                continue;
            if (Param.Offset > Params.Size || Param.ElementSize > Params.Size - Param.Offset)
                return false;
            if (Param.PropertyFlags & CPF_ReturnParm)
            {
                OutReturn.bFound = true;
                OutReturn.Offset = Param.Offset;
                OutReturn.Size = Param.ElementSize;
                OutReturn.Flags = Param.PropertyFlags;
                continue;
            }
            if ((Param.PropertyFlags & CPF_OutParm) && !(Param.PropertyFlags & CPF_ReferenceParm))
                continue;
            if (Param.ElementSize != sizeof(void*))
                continue;
            const std::string Lower = LowerAscii(std::string(Param.Name.c_str()));
            void* Value = nullptr;
            if (Lower.find("class") != std::string::npos ||
                Lower.find("spawnerdata") != std::string::npos)
                Value = ClassArg;
            else if (Lower.find("outer") != std::string::npos ||
                Lower.find("world") != std::string::npos ||
                Lower.find("object") != std::string::npos)
                Value = OuterArg;
            std::memcpy(OutBuffer.data() + Param.Offset, &Value, sizeof(void*));
        }
        return true;
    }

    bool ReadPointerReturn(const FBotSpawnReturnParam& ReturnParam,
        const std::vector<uint8>& Buffer, void*& OutValue)
    {
        OutValue = nullptr;
        if (!ReturnParam.bFound || ReturnParam.Size != sizeof(void*) ||
            ReturnParam.Offset > Buffer.size() ||
            ReturnParam.Size > Buffer.size() - ReturnParam.Offset)
            return false;
        std::memcpy(&OutValue, Buffer.data() + ReturnParam.Offset, sizeof(void*));
        return true;
    }

    // R14: strict buffer for UFortAthenaAISpawnerData::CreateComponentListFromClass(
    //     UFortAthenaAISpawnerData* AISpawnerDataClass, UObject* OuterObject)
    bool BuildCreateFromClassParams(UFunction* Function, void* DataClassArg, void* OuterArg,
        std::vector<uint8>& OutBuffer, FBotSpawnReturnParam& OutReturn, std::string& OutReason)
    {
        OutReason.clear();
        OutReturn = FBotSpawnReturnParam();
        if (!Function)
        {
            OutReason = "function_missing";
            return false;
        }
        auto Params = Function->GetParamsNamed();
        if (Params.Size < 0x18 || Params.Size > 0x40 || Params.NameOffsetMap.size() != 3)
        {
            OutReason = "layout_mismatch";
            return false;
        }
        OutBuffer.assign(Params.Size, 0);
        constexpr uint64 CPF_Parm = 0x80;
        constexpr uint64 CPF_OutParm = 0x100;
        constexpr uint64 CPF_ReturnParm = 0x400;
        constexpr uint64 CPF_ReferenceParm = 0x8000000;
        bool bSeenClass = false;
        bool bSeenOuter = false;
        bool bSeenReturn = false;
        for (const auto& Param : Params.NameOffsetMap)
        {
            if (!(Param.PropertyFlags & CPF_Parm))
                continue;
            if (Param.Offset > Params.Size || Param.ElementSize > Params.Size - Param.Offset)
            {
                OutReason = "layout_mismatch";
                return false;
            }
            if (Param.PropertyFlags & CPF_ReturnParm)
            {
                if (Param.ElementSize != sizeof(void*) || bSeenReturn ||
                    Param.Name != "ReturnValue")
                {
                    OutReason = "layout_mismatch";
                    return false;
                }
                bSeenReturn = true;
                OutReturn.bFound = true;
                OutReturn.Offset = Param.Offset;
                OutReturn.Size = Param.ElementSize;
                OutReturn.Flags = Param.PropertyFlags;
                continue;
            }
            if (Param.PropertyFlags & (CPF_OutParm | CPF_ReferenceParm))
            {
                OutReason = "layout_mismatch";
                return false;
            }
            const std::string Name = Param.Name.c_str();
            if (Name == "AISpawnerDataClass")
            {
                if (Param.ElementSize != sizeof(void*) || bSeenClass)
                {
                    OutReason = "layout_mismatch";
                    return false;
                }
                void* Value = DataClassArg;
                std::memcpy(OutBuffer.data() + Param.Offset, &Value, sizeof(void*));
                bSeenClass = true;
            }
            else if (Name == "OuterObject")
            {
                if (Param.ElementSize != sizeof(void*) || bSeenOuter)
                {
                    OutReason = "layout_mismatch";
                    return false;
                }
                void* Value = OuterArg;
                std::memcpy(OutBuffer.data() + Param.Offset, &Value, sizeof(void*));
                bSeenOuter = true;
            }
            else
            {
                OutReason = "layout_mismatch";
                return false;
            }
        }
        if (!bSeenClass || !bSeenOuter || !bSeenReturn)
        {
            OutReason = "layout_mismatch";
            return false;
        }
        return true;
    }

    // R14 fallback: UFortAthenaAISpawnerData::CreateComponentList(UObject* OuterObject)
    bool BuildCreateListParams(UFunction* Function, void* OuterArg,
        std::vector<uint8>& OutBuffer, FBotSpawnReturnParam& OutReturn, std::string& OutReason)
    {
        OutReason.clear();
        OutReturn = FBotSpawnReturnParam();
        if (!Function)
        {
            OutReason = "function_missing";
            return false;
        }
        auto Params = Function->GetParamsNamed();
        if (Params.Size < 0x10 || Params.Size > 0x30 || Params.NameOffsetMap.size() != 2)
        {
            OutReason = "layout_mismatch";
            return false;
        }
        OutBuffer.assign(Params.Size, 0);
        constexpr uint64 CPF_Parm = 0x80;
        constexpr uint64 CPF_OutParm = 0x100;
        constexpr uint64 CPF_ReturnParm = 0x400;
        constexpr uint64 CPF_ReferenceParm = 0x8000000;
        bool bSeenOuter = false;
        bool bSeenReturn = false;
        for (const auto& Param : Params.NameOffsetMap)
        {
            if (!(Param.PropertyFlags & CPF_Parm))
                continue;
            if (Param.Offset > Params.Size || Param.ElementSize > Params.Size - Param.Offset)
            {
                OutReason = "layout_mismatch";
                return false;
            }
            if (Param.PropertyFlags & CPF_ReturnParm)
            {
                if (Param.ElementSize != sizeof(void*) || bSeenReturn ||
                    Param.Name != "ReturnValue")
                {
                    OutReason = "layout_mismatch";
                    return false;
                }
                bSeenReturn = true;
                OutReturn.bFound = true;
                OutReturn.Offset = Param.Offset;
                OutReturn.Size = Param.ElementSize;
                OutReturn.Flags = Param.PropertyFlags;
                continue;
            }
            if (Param.PropertyFlags & (CPF_OutParm | CPF_ReferenceParm))
            {
                OutReason = "layout_mismatch";
                return false;
            }
            if (Param.Name != "OuterObject" || Param.ElementSize != sizeof(void*) || bSeenOuter)
            {
                OutReason = "layout_mismatch";
                return false;
            }
            void* Value = OuterArg;
            std::memcpy(OutBuffer.data() + Param.Offset, &Value, sizeof(void*));
            bSeenOuter = true;
        }
        if (!bSeenOuter || !bSeenReturn)
        {
            OutReason = "layout_mismatch";
            return false;
        }
        return true;
    }

    // R14: strict buffer for
    // UFortAthenaAISpawnerDataComponentList::OverrideComponentClass(
    //     UFortAthenaAISpawnerDataComponent* NewComponentSubClass)
    bool BuildOverrideComponentClassParams(UFunction* Function, void* ComponentClassArg,
        std::vector<uint8>& OutBuffer, FBotSpawnReturnParam& OutReturn, std::string& OutReason)
    {
        OutReason.clear();
        OutReturn = FBotSpawnReturnParam();
        if (!Function)
        {
            OutReason = "function_missing";
            return false;
        }
        auto Params = Function->GetParamsNamed();
        if (Params.Size < 0x10 || Params.Size > 0x30 || Params.NameOffsetMap.size() != 2)
        {
            OutReason = "layout_mismatch";
            return false;
        }
        OutBuffer.assign(Params.Size, 0);
        constexpr uint64 CPF_Parm = 0x80;
        constexpr uint64 CPF_OutParm = 0x100;
        constexpr uint64 CPF_ReturnParm = 0x400;
        constexpr uint64 CPF_ReferenceParm = 0x8000000;
        bool bSeenClass = false;
        bool bSeenReturn = false;
        for (const auto& Param : Params.NameOffsetMap)
        {
            if (!(Param.PropertyFlags & CPF_Parm))
                continue;
            if (Param.Offset > Params.Size || Param.ElementSize > Params.Size - Param.Offset)
            {
                OutReason = "layout_mismatch";
                return false;
            }
            if (Param.PropertyFlags & CPF_ReturnParm)
            {
                if (Param.ElementSize != sizeof(void*) || bSeenReturn ||
                    Param.Name != "ReturnValue")
                {
                    OutReason = "layout_mismatch";
                    return false;
                }
                bSeenReturn = true;
                OutReturn.bFound = true;
                OutReturn.Offset = Param.Offset;
                OutReturn.Size = Param.ElementSize;
                OutReturn.Flags = Param.PropertyFlags;
                continue;
            }
            if (Param.PropertyFlags & (CPF_OutParm | CPF_ReferenceParm))
            {
                OutReason = "layout_mismatch";
                return false;
            }
            if (Param.Name != "NewComponentSubClass" ||
                Param.ElementSize != sizeof(void*) || bSeenClass)
            {
                OutReason = "layout_mismatch";
                return false;
            }
            void* Value = ComponentClassArg;
            std::memcpy(OutBuffer.data() + Param.Offset, &Value, sizeof(void*));
            bSeenClass = true;
        }
        if (!bSeenClass || !bSeenReturn)
        {
            OutReason = "layout_mismatch";
            return false;
        }
        return true;
    }

    const UClass* FindSpawnAiDataClass(const char*& OutName)
    {
        OutName = nullptr;
        const char* Candidates[] = {
            "FortAthenaPlayerBotSpawnerData",
            "FortAthenaAIBotSpawnerData",
            "FortAthenaAISpawnerData"
        };
        for (const char* Name : Candidates)
        {
            const UClass* Class = SDK::FindClass(Name);
            if (!Class || !SDK::MemReadable(Class, sizeof(UClass)) ||
                Class->GetPropertiesSize() <= 0)
                continue;
            UObject* DefaultObject = const_cast<UClass*>(Class)->GetDefaultObj();
            if (!IsSaneObject(DefaultObject))
                continue;
            if (!DefaultObject->GetFunction("CreateComponentListFromClass") &&
                !DefaultObject->GetFunction("CreateComponentList"))
                continue;
            OutName = Name;
            return Class;
        }
        return nullptr;
    }

    UObject* GetSpawnAiComponentList(FNativeBotsRuntimeState& State, UWorld* World)
    {
        if (State.bSpawnAiListTried)
            return IsSaneObject(State.SpawnAiComponentList)
                ? State.SpawnAiComponentList : nullptr;
        State.bSpawnAiListTried = true;
        State.SpawnAiComponentList = nullptr;
        State.SpawnAiListReason.clear();

        std::vector<std::string> Lines;
        auto AddLine = [&Lines](const std::string& Line)
        {
            Lines.push_back(Line);
            WriteNativeBotsEventLog("[Bots] spawnailist %s", Line.c_str());
        };
        auto Fail = [&](const std::string& Line, const char* Reason) -> UObject*
        {
            AddLine(Line);
            State.SpawnAiListReason = Reason ? Reason : "spawnailist_failed";
            BotReportSetSpawnAiList(Lines);
            return nullptr;
        };

        const UClass* ListClass = SDK::FindClass("FortAthenaAISpawnerDataComponentList");
        if (!ListClass || !SDK::MemReadable(ListClass, sizeof(UClass)))
            return Fail("result=failed reason=component_list_class_missing",
                "spawnailist_class_missing");

        const char* DataName = nullptr;
        const UClass* DataClass = FindSpawnAiDataClass(DataName);
        if (!DataClass || !DataName)
            return Fail("result=failed reason=data_class_missing",
                "spawnailist_data_class_missing");
        UObject* DataDefault = const_cast<UClass*>(DataClass)->GetDefaultObj();
        if (!IsSaneObject(DataDefault))
            return Fail(std::string("data_class=") + DataName +
                " result=failed reason=cdo_missing", "spawnailist_cdo_missing");
        AddLine(std::string("data_class=") + DataName);

        UObject* ComponentList = nullptr;
        const char* CreateFnName = "none";
        {
            UFunction* Function = DataDefault->GetFunction("CreateComponentListFromClass");
            if (IsSaneObject(reinterpret_cast<UObject*>(Function)))
            {
                CreateFnName = "CreateComponentListFromClass";
                std::vector<uint8> Buffer;
                FBotSpawnReturnParam ReturnParam;
                std::string Reason;
                if (!BuildCreateFromClassParams(Function,
                        const_cast<UClass*>(DataClass), World, Buffer, ReturnParam, Reason))
                {
                    WriteNativeBotsEventLog(
                        "[Bots] spawnailist failed fn=CreateComponentListFromClass reason=layout_mismatch");
                    return Fail("create_fn=CreateComponentListFromClass result=failed reason=layout_mismatch",
                        "spawnailist_layout_mismatch");
                }
                if (!InvokeBotSpawnGuarded(DataDefault, Function,
                        Buffer.empty() ? nullptr : Buffer.data()))
                    return Fail("create_fn=CreateComponentListFromClass result=failed reason=exception",
                        "spawnailist_exception");
                void* Result = nullptr;
                if (!ReadPointerReturn(ReturnParam, Buffer, Result) || !Result)
                    return Fail("create_fn=CreateComponentListFromClass result=failed reason=no_result",
                        "spawnailist_no_result");
                ComponentList = reinterpret_cast<UObject*>(Result);
            }
            else
            {
                UFunction* CreateFn = DataDefault->GetFunction("CreateComponentList");
                if (!IsSaneObject(reinterpret_cast<UObject*>(CreateFn)))
                    return Fail("create_fn=CreateComponentListFromClass missing=true CreateComponentList missing=true",
                        "spawnailist_create_missing");
                CreateFnName = "CreateComponentList";
                std::vector<uint8> Buffer;
                FBotSpawnReturnParam ReturnParam;
                std::string Reason;
                if (!BuildCreateListParams(CreateFn, World, Buffer, ReturnParam, Reason))
                {
                    WriteNativeBotsEventLog(
                        "[Bots] spawnailist failed fn=CreateComponentList reason=layout_mismatch");
                    return Fail("create_fn=CreateComponentList result=failed reason=layout_mismatch",
                        "spawnailist_layout_mismatch");
                }
                if (!InvokeBotSpawnGuarded(DataDefault, CreateFn,
                        Buffer.empty() ? nullptr : Buffer.data()))
                    return Fail("create_fn=CreateComponentList result=failed reason=exception",
                        "spawnailist_exception");
                void* Result = nullptr;
                if (!ReadPointerReturn(ReturnParam, Buffer, Result) || !Result)
                    return Fail("create_fn=CreateComponentList result=failed reason=no_result",
                        "spawnailist_no_result");
                ComponentList = reinterpret_cast<UObject*>(Result);
            }
        }
        if (!IsSaneObject(ComponentList) || !ComponentList->Class ||
            !ComponentList->Class->IsA(ListClass))
            return Fail(std::string("create_fn=") + CreateFnName +
                " result=failed reason=type_mismatch", "spawnailist_type_mismatch");
        AddLine(std::string("create_fn=") + CreateFnName + " result=ok");

        struct FSpawnAiListPart
        {
            const char* Part;
            const char* ClassName;
        };
        const FSpawnAiListPart Parts[] = {
            { "skin_cosmetic", "FortAthenaAISpawnerDataComponent_CosmeticLoadout" },
            { "team", "FortAthenaAISpawnerDataComponent_AIBotAffiliation" },
            { "name", "FortAthenaAISpawnerDataComponent_AIBotGameplay" },
            { "loadout", "FortAthenaAISpawnerDataComponent_RandomInventory" },
            { "weapons", "FortAthenaAISpawnerDataComponent_RandomInventory" },
            { "skill", "FortAthenaAISpawnerDataComponent_PlayerBotSkillset" },
        };

        UFunction* OverrideFunction = ComponentList->GetFunction("OverrideComponentClass");
        std::unordered_set<std::string> AddedClasses;
        std::vector<std::string> MissingParts;
        for (const FSpawnAiListPart& Part : Parts)
        {
            const std::string ClassName = Part.ClassName ? Part.ClassName : "none";
            const UClass* PartClass = SDK::FindClass(ClassName.c_str());
            if (!PartClass || !SDK::MemReadable(PartClass, sizeof(UClass)) ||
                PartClass->GetPropertiesSize() <= 0)
            {
                AddLine(std::string("part=") + Part.Part + " class=" + ClassName +
                    " result=missing");
                MissingParts.push_back(Part.Part);
                continue;
            }
            if (AddedClasses.count(ClassName) != 0)
            {
                AddLine(std::string("part=") + Part.Part + " class=" + ClassName +
                    " result=added_inherited");
                continue;
            }
            if (!IsSaneObject(reinterpret_cast<UObject*>(OverrideFunction)))
            {
                AddLine(std::string("part=") + Part.Part + " class=" + ClassName +
                    " result=failed reason=function_missing");
                MissingParts.push_back(Part.Part);
                continue;
            }
            std::vector<uint8> Buffer;
            FBotSpawnReturnParam ReturnParam;
            std::string Reason;
            if (!BuildOverrideComponentClassParams(OverrideFunction,
                    const_cast<UClass*>(PartClass), Buffer, ReturnParam, Reason))
            {
                WriteNativeBotsEventLog(
                    "[Bots] spawnailist failed fn=OverrideComponentClass class=%s reason=layout_mismatch",
                    ClassName.c_str());
                AddLine(std::string("part=") + Part.Part + " class=" + ClassName +
                    " result=failed reason=layout_mismatch");
                MissingParts.push_back(Part.Part);
                continue;
            }
            if (!InvokeBotSpawnGuarded(ComponentList, OverrideFunction,
                    Buffer.empty() ? nullptr : Buffer.data()))
            {
                AddLine(std::string("part=") + Part.Part + " class=" + ClassName +
                    " result=failed reason=exception");
                MissingParts.push_back(Part.Part);
                continue;
            }
            void* Result = nullptr;
            if (!ReadPointerReturn(ReturnParam, Buffer, Result) || !Result)
            {
                AddLine(std::string("part=") + Part.Part + " class=" + ClassName +
                    " result=failed reason=no_result");
                MissingParts.push_back(Part.Part);
                continue;
            }
            AddedClasses.insert(ClassName);
            AddLine(std::string("part=") + Part.Part + " class=" + ClassName +
                " result=added");
        }

        std::string MissingText;
        for (const std::string& Part : MissingParts)
        {
            if (!MissingText.empty())
                MissingText += ",";
            MissingText += Part;
        }
        AddLine("missing=" + (MissingText.empty() ? std::string("none") : MissingText));
        AddLine("not_in_dump=AddComponent,PlayerBotCosmeticComponent,PlayerBotLoadoutComponent,PlayerBotWeaponComponent,PlayerBotNameComponent");
        State.SpawnAiComponentList = ComponentList;
        BotReportSetSpawnAiList(Lines);
        return State.SpawnAiComponentList;
    }

    UObject* GetAISpawnerComponentList(FNativeBotsRuntimeState& State, UWorld* World)
    {
        if (State.bComponentScanDone)
            return State.ComponentList;
        State.bComponentScanDone = true;
        State.ComponentList = ScanFirstObjectOfClass("FortAthenaAISpawnerDataComponentList");
        if (State.ComponentList)
            return State.ComponentList;

        const UClass* ComponentListClass = SDK::FindClass("FortAthenaAISpawnerDataComponentList");
        if (!ComponentListClass || !SDK::MemReadable(ComponentListClass, sizeof(UClass)))
            return nullptr;

        UObject* SpawnerData = nullptr;
        const UClass* SpawnerDataBase = SDK::FindClass("FortAthenaAIBotSpawnerData");
        if (!SpawnerDataBase || !SDK::MemReadable(SpawnerDataBase, sizeof(UClass)))
            SpawnerDataBase = SDK::FindClass("FortAthenaAISpawnerData");
        if (SpawnerDataBase && SDK::MemReadable(SpawnerDataBase, sizeof(UClass)))
        {
            const UClass* ClassClass = UClass::StaticClass();
            const int32 NumObjects = TUObjectArray::Num();
            if (NumObjects > 0 && NumObjects <= 5000000)
            {
                for (int32 Index = 0; Index < NumObjects; ++Index)
                {
                    const FUObjectItem* Item = TUObjectArray::GetItemByIndex(Index);
                    if (!Item || (Item->GetFlags() & 0x20))
                        continue;
                    UObject* Object = const_cast<UObject*>(Item->GetObject());
                    if (!IsSaneObject(Object) || Object->IsDefaultObject() || !Object->Class)
                        continue;
                    if (ClassClass && Object->Class == ClassClass)
                        continue;
                    if (Object->Class->IsA(SpawnerDataBase))
                    {
                        SpawnerData = Object;
                        break;
                    }
                }
            }
        }
        if (!SpawnerData && SpawnerDataBase)
            SpawnerData = const_cast<UObject*>(SpawnerDataBase->GetDefaultObj());
        if (!IsSaneObject(SpawnerData) || !SpawnerData->Class)
            return nullptr;

        UFunction* Function = SpawnerData->GetFunction("CreateComponentListFromClass");
        std::vector<uint8> Buffer;
        FBotSpawnReturnParam ReturnParam;
        if (!BuildCreateComponentParams(Function,
                const_cast<UClass*>(SpawnerData->Class), World, Buffer, ReturnParam))
            return nullptr;
        if (!InvokeBotSpawnGuarded(SpawnerData, Function,
                Buffer.empty() ? nullptr : Buffer.data()))
            return nullptr;
        if (!ReturnParam.bFound || ReturnParam.Size != sizeof(void*) ||
            ReturnParam.Offset > Buffer.size() ||
            ReturnParam.Size > Buffer.size() - ReturnParam.Offset)
            return nullptr;
        void* Result = nullptr;
        std::memcpy(&Result, Buffer.data() + ReturnParam.Offset, sizeof(void*));
        UObject* ComponentList = reinterpret_cast<UObject*>(Result);
        if (!IsSaneObject(ComponentList) || !ComponentList->Class ||
            !ComponentList->Class->IsA(ComponentListClass))
            return nullptr;
        State.ComponentList = ComponentList;
        return State.ComponentList;
    }

    bool InvokeSpawnFunction(UObject* Object, UFunction* Function,
        const FBotSpawnInvocationContext& Context, const char* Path,
        AFortGameStateAthena* GameState, std::string& OutReason,
        bool* OutBufferOk = nullptr, void** OutReturnedObject = nullptr)
    {
        if (OutBufferOk)
            *OutBufferOk = false;
        if (OutReturnedObject)
            *OutReturnedObject = nullptr;
        if (!IsSaneObject(Object) || !IsSaneObject(reinterpret_cast<UObject*>(Function)))
        {
            OutReason = "invalid_function";
            return false;
        }

        std::vector<uint8> ParamsBuffer;
        FBotSpawnReturnParam ReturnParam;
        std::string PrepareReason;
        if (!PrepareBotSpawnParams(Function, Context, ParamsBuffer, ReturnParam, PrepareReason))
        {
            OutReason = PrepareReason.empty() ? "params_failed" : PrepareReason;
            return false;
        }
        if (OutBufferOk)
            *OutBufferOk = true;

        std::vector<AFortPlayerStateAthena*> BeforeStates;
        CollectBotStates(GameState, BeforeStates);
        AFortGameMode* GameMode = reinterpret_cast<AFortGameMode*>(Context.GameMode);
        const int BeforeAlive = CountNativeAliveBots(GameMode, GameState);

        if (!InvokeBotSpawnGuarded(Object, Function,
                ParamsBuffer.empty() ? nullptr : ParamsBuffer.data()))
        {
            OutReason = "exception";
            return false;
        }

        AFortPlayerStateAthena* NewState = FindNewBotState(GameState, BeforeStates);
        const int AfterAlive = CountNativeAliveBots(GameMode, GameState);
        bool bAccepted = NewState != nullptr || AfterAlive > BeforeAlive;
        bool bQueued = false;
        bool bForcedFailure = false;

        if (ReturnParam.bFound && ReturnParam.Offset <= ParamsBuffer.size() &&
            ReturnParam.Size <= ParamsBuffer.size() - ReturnParam.Offset)
        {
            const uint8* ReturnData = ParamsBuffer.data() + ReturnParam.Offset;
            if (ReturnParam.Size == sizeof(void*))
            {
                void* ReturnValue = nullptr;
                std::memcpy(&ReturnValue, ReturnData, sizeof(void*));
                if (ReturnValue == nullptr)
                {
                    // R15: a nullptr result from SpawnAI is a clean failure even if
                    // another state changed during the call.
                    bForcedFailure = true;
                    OutReason = (Path && std::strcmp(Path, "spawnai") == 0)
                        ? "returned_null" : "returned_zero";
                }
                else
                {
                    bAccepted = true;
                    if (OutReturnedObject)
                        *OutReturnedObject = ReturnValue;
                }
            }
            else if (ReturnParam.Size == 1)
            {
                if (*ReturnData != 0)
                    bAccepted = true;
            }
            else if (ReturnParam.Size == 4)
            {
                int32 ReturnValue = 0;
                std::memcpy(&ReturnValue, ReturnData, sizeof(int32));
                if (std::strcmp(Path, "spawner") == 0)
                {
                    if (ReturnValue >= 0)
                    {
                        bAccepted = true;
                        bQueued = true;
                    }
                }
                else if (ReturnValue != 0)
                {
                    bAccepted = true;
                }
            }
        }

        if (bForcedFailure)
            return false;

        if (bAccepted)
        {
            OutReason = bQueued ? "queued" : "ok";
            return true;
        }

        if (ReturnParam.bFound)
            OutReason = "returned_zero";
        else
            OutReason = "no_bot_spawned";
        return false;
    }


    AFortPlayerControllerAthena* FindHostController(UWorld* World, AFortGameMode* GameMode)
    {
        if (GameMode && GameMode->HasAlivePlayers())
        {
            for (auto Actor : GameMode->AlivePlayers)
            {
                if (!IsSaneObject(reinterpret_cast<UObject*>(Actor)))
                    continue;
                if (!Actor->IsA(AFortPlayerControllerAthena::StaticClass()))
                    continue;
                auto Controller = reinterpret_cast<AFortPlayerControllerAthena*>(Actor);
                auto State = Controller->HasPlayerState() ? Controller->PlayerState : nullptr;
                if (IsSaneObject(reinterpret_cast<UObject*>(State)) && State->HasbIsABot() &&
                    State->bIsABot)
                    continue;
                return Controller;
            }
        }
        if (World && IsSaneObject(World->NetDriver))
        {
            auto Driver = reinterpret_cast<UNetDriver*>(World->NetDriver);
            if (Driver->HasClientConnections())
            {
                for (auto Connection : Driver->ClientConnections)
                {
                    if (IsSaneObject(reinterpret_cast<UObject*>(Connection)) &&
                        IsSaneObject(reinterpret_cast<UObject*>(Connection->PlayerController)))
                        return Connection->PlayerController;
                }
            }
        }
        return nullptr;
    }

    bool IsPlayerBotsService(UObject* Object)
    {
        const UClass* ServiceClass = UAthenaAIServicePlayerBots::StaticClass();
        return IsSaneObject(Object) && ServiceClass && Object->Class &&
            Object->Class->IsA(ServiceClass);
    }

    UObject* FindAIServicePlayerBots(UWorld* World, AFortGameMode* GameMode,
        AFortPlayerControllerAthena* HostController, FNativeBotsRuntimeState& State,
        std::string& OutHow)
    {
        OutHow.clear();
        if (IsPlayerBotsService(State.AIService))
        {
            OutHow = State.AIServiceSource;
            return State.AIService;
        }
        State.AIService = nullptr;
        State.AIServiceSource.clear();

        auto Accept = [&](UObject* Service, const char* How) -> UObject*
        {
            if (!IsPlayerBotsService(Service))
                return nullptr;
            State.AIService = Service;
            State.AIServiceSource = How ? How : "unknown";
            OutHow = State.AIServiceSource;
            if (!State.bServiceLogged)
            {
                State.bServiceLogged = true;
                WriteNativeBotsEventLog("[Bots] service=gefunden how=%s", OutHow.c_str());
                BotReportSetService(std::string("service=gefunden how=") + OutHow);
            }
            return Service;
        };

        // Path 1 (28.30 dump): UFortAISystem::AIServiceManager (0x210) ->
        // UAthenaAIServiceManager::AIServices (0x50), match UAthenaAIServicePlayerBots.
        if (GBotSdkLayoutState.bSystemOk && GBotSdkLayoutState.bWorldAISystemOk &&
            GBotSdkLayoutState.bServiceOk)
        {
            UAthenaAISystem* AISystem = GetWorldAthenaAISystem(World);
            if (IsSaneObject(reinterpret_cast<UObject*>(AISystem)) &&
                AISystem->HasAIServiceManager())
            {
                UObject* ManagerObject = AISystem->AIServiceManager;
                if (IsSaneObject(ManagerObject) &&
                    ManagerObject->IsA(UAthenaAIServiceManager::StaticClass()))
                {
                    auto Manager = reinterpret_cast<UAthenaAIServiceManager*>(ManagerObject);
                    if (Manager->HasAIServices())
                    {
                        auto& Services = Manager->AIServices;
                        const int32 Count = Services.Num();
                        if (Count > 0 && Count <= 64)
                        {
                            for (int32 Index = 0; Index < Count; ++Index)
                            {
                                UObject* Service = Services[Index];
                                if (UObject* Found = Accept(Service, "aiservice_manager"))
                                    return Found;
                            }
                        }
                    }
                }
            }
        }

        // Path 2 (28.30 dump): static UAthenaAIBlueprintLibrary::GetAIServicePlayerBots(
        //     UObject* WorldContextObject) -> UAthenaAIServicePlayerBots*
        {
            const UClass* LibraryClass = SDK::FindClass("AthenaAIBlueprintLibrary");
            if (LibraryClass && SDK::MemReadable(LibraryClass, sizeof(UClass)))
            {
                UObject* Library = const_cast<UClass*>(LibraryClass)->GetDefaultObj();
                UFunction* Function = Library ? Library->GetFunction("GetAIServicePlayerBots")
                    : nullptr;
                if (IsSaneObject(Library) &&
                    IsSaneObject(reinterpret_cast<UObject*>(Function)))
                {
                    auto Params = Function->GetParamsNamed();
                    constexpr uint64 CPF_Parm = 0x80;
                    constexpr uint64 CPF_ReturnParm = 0x400;
                    bool bSchemaOk = Params.Size >= 0x10 && Params.Size <= 0x40;
                    bool bSeenWorld = false;
                    bool bSeenReturn = false;
                    uint32 ReturnOffset = 0;
                    uint32 WorldOffset = 0;
                    for (const auto& Param : Params.NameOffsetMap)
                    {
                        if (!(Param.PropertyFlags & CPF_Parm) ||
                            Param.Offset > Params.Size ||
                            Param.ElementSize > Params.Size - Param.Offset)
                        {
                            bSchemaOk = false;
                            break;
                        }
                        if (Param.PropertyFlags & CPF_ReturnParm)
                        {
                            if (Param.ElementSize != sizeof(void*) || bSeenReturn ||
                                Param.Name != "ReturnValue")
                            {
                                bSchemaOk = false;
                                break;
                            }
                            bSeenReturn = true;
                            ReturnOffset = Param.Offset;
                            continue;
                        }
                        if (Param.Name != "WorldContextObject" ||
                            Param.ElementSize != sizeof(void*) || bSeenWorld)
                        {
                            bSchemaOk = false;
                            break;
                        }
                        bSeenWorld = true;
                        WorldOffset = Param.Offset;
                    }
                    if (bSchemaOk && bSeenWorld && bSeenReturn)
                    {
                        std::vector<uint8> Buffer(Params.Size, 0);
                        void* WorldContext = World;
                        std::memcpy(Buffer.data() + WorldOffset, &WorldContext, sizeof(void*));
                        if (InvokeBotSpawnGuarded(Library, Function, Buffer.data()))
                        {
                            void* Result = nullptr;
                            std::memcpy(&Result, Buffer.data() + ReturnOffset, sizeof(void*));
                            if (UObject* Found = Accept(reinterpret_cast<UObject*>(Result),
                                    "blueprint_library"))
                                return Found;
                        }
                    }
                }
            }
        }

        // Path 3 (28.30 dump): AFortAthenaAIBotController::CachedAIServicePlayerBots (0x890)
        // on an existing bot controller.
        if (GBotSdkLayoutState.bControllerOk && GBotSdkLayoutState.bServiceOk && GameMode &&
            GameMode->HasAliveBots())
        {
            for (auto Actor : GameMode->AliveBots)
            {
                if (!IsSaneObject(reinterpret_cast<UObject*>(Actor)) ||
                    !Actor->IsA(AFortAthenaAIBotController::StaticClass()))
                    continue;
                auto Controller = reinterpret_cast<AFortAthenaAIBotController*>(Actor);
                if (!Controller->HasCachedAIServicePlayerBots())
                    continue;
                if (UObject* Found = Accept(Controller->CachedAIServicePlayerBots,
                        "cached_bot_controller"))
                    return Found;
            }
        }

        BotReportSetService("service=nicht gefunden");
        return nullptr;
    }

    AFortAthenaAIBotController* FindNativeBotController(AFortGameMode* GameMode,
        AFortPlayerStateAthena* State)
    {
        if (!IsSaneObject(reinterpret_cast<UObject*>(State)))
            return nullptr;
        if (State->HasOwner() && IsSaneObject(reinterpret_cast<UObject*>(State->Owner)) &&
            State->Owner->IsA(AFortAthenaAIBotController::StaticClass()))
            return reinterpret_cast<AFortAthenaAIBotController*>(State->Owner);
        if (GameMode && GameMode->HasAliveBots())
        {
            for (auto Actor : GameMode->AliveBots)
            {
                if (!IsSaneObject(reinterpret_cast<UObject*>(Actor)) ||
                    !Actor->IsA(AFortAthenaAIBotController::StaticClass()))
                    continue;
                auto Controller = reinterpret_cast<AFortAthenaAIBotController*>(Actor);
                if (Controller->HasPlayerState() &&
                    reinterpret_cast<AActor*>(State) == Controller->PlayerState)
                    return Controller;
            }
        }
        return nullptr;
    }

    void ApplyBotIdentityUnsafe(AFortGameStateAthena* GameState, AFortGameMode* GameMode,
        AFortPlayerControllerAthena* HostController, FNativeBotsRuntimeState& State)
    {
        if (!IsSaneObject(reinterpret_cast<UObject*>(GameState)) || !GameState->HasPlayerArray())
            return;

        if (!State.bIdentityBaselineDone)
        {
            State.bIdentityBaselineDone = true;
            const int32 Count = GameState->PlayerArray.Num();
            if (Count > 0 && Count <= 4096)
            {
                for (int32 Index = 0; Index < Count; ++Index)
                {
                    auto Existing = GameState->PlayerArray[Index];
                    if (IsSaneObject(reinterpret_cast<UObject*>(Existing)) &&
                        Existing->HasbIsABot() && Existing->bIsABot)
                        State.KnownBotStates.insert(Existing);
                }
            }
            return;
        }

        AFortPlayerStateAthena* HostState = nullptr;
        if (HostController && HostController->HasPlayerState() &&
            IsSaneObject(reinterpret_cast<UObject*>(HostController->PlayerState)))
            HostState = HostController->PlayerState;

        std::vector<AFortPlayerStateAthena*> NewBots;
        const int32 Count = GameState->PlayerArray.Num();
        if (Count <= 0 || Count > 4096)
            return;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            auto PlayerState = GameState->PlayerArray[Index];
            if (!IsSaneObject(reinterpret_cast<UObject*>(PlayerState)) ||
                !PlayerState->HasbIsABot() || !PlayerState->bIsABot)
                continue;
            if (State.KnownBotStates.insert(PlayerState).second)
                NewBots.push_back(PlayerState);
        }

        for (auto PlayerState : NewBots)
        {
            const bool bPlayerStateLayoutOk = GBotSdkLayoutState.bPlayerStateOk &&
                GBotSdkLayoutState.bControllerOk;
            if (bPlayerStateLayoutOk && PlayerState->HasTeamIndex() &&
                PlayerState->HasSquadId())
            {
                const bool bHostTeamOk = HostState && HostState->HasTeamIndex() &&
                    HostState->HasSquadId();
                const bool bTeamUnset = PlayerState->TeamIndex == 0 || PlayerState->TeamIndex == 255;
                if (bHostTeamOk && bTeamUnset)
                {
                    const uint8 OldTeam = PlayerState->TeamIndex;
                    PlayerState->TeamIndex = HostState->TeamIndex;
                    PlayerState->SquadId = HostState->SquadId;
                    if (auto Function = PlayerState->GetFunction("OnRep_TeamIndex"))
                        PlayerState->Call<void>(Function, OldTeam);
                    if (auto Function = PlayerState->GetFunction("OnRep_SquadId"))
                        PlayerState->Call<void>(Function);
                    PlayerState->ForceNetUpdate();
                    WriteNativeBotsEventLog(
                        "[Bots] identity team=set team=%u squad=%u",
                        static_cast<unsigned>(PlayerState->TeamIndex),
                        static_cast<unsigned>(PlayerState->SquadId));
                    char IdentityLine[128]{};
                    std::snprintf(IdentityLine, sizeof(IdentityLine),
                        "team=set team=%u squad=%u",
                        static_cast<unsigned>(PlayerState->TeamIndex),
                        static_cast<unsigned>(PlayerState->SquadId));
                    BotReportAddIdentity(IdentityLine);
                }
                else if (!bHostTeamOk && bTeamUnset && !State.bIdentityGapLogged)
                {
                    State.bIdentityGapLogged = true;
                    WriteNativeBotsEventLog(
                        "[Bots] identity team=gap reason=host_team_missing");
                    BotReportAddIdentity("team=gap reason=host_team_missing");
                }
            }
            else if (!bPlayerStateLayoutOk && !State.bIdentityGapLogged)
            {
                State.bIdentityGapLogged = true;
                WriteNativeBotsEventLog("[Bots] identity team=gap reason=layout_mismatch");
                BotReportAddIdentity("team=gap reason=layout_mismatch");
            }

            const int BotNumber = ++State.NameCounter;
            std::string Name;
            if (FConfiguration::UseCustomBotNames.load(std::memory_order_acquire) &&
                !FConfiguration::BotName.empty())
            {
                Name = FConfiguration::BotName;
                while (!Name.empty() && Name.back() == ' ')
                    Name.pop_back();
                Name += " #" + std::to_string(BotNumber);
            }
            else
            {
                Name = "Bot " + std::to_string(BotNumber);
            }
            if (Name.size() > 48)
                Name.resize(48);

            auto Property = PlayerState->GetProperty("PlayerNamePrivate",
                GUESS_PROP_FLAGS(FString));
            bool bNameSet = false;
            if (Property && SDK::MemReadable(Property, 0x40))
            {
                const uint32 PropertySize = GetFromOffset<uint32>(Property, Offsets::ElementSize);
                const uint32 PropertyOffset = SDK::ReadPropertyOffset(
                    GetFromOffset<uint32>(Property, Offsets::Offset_Internal));
                const int32 ClassSize = PlayerState->Class
                    ? PlayerState->Class->GetPropertiesSize() : 0;
                if (PropertySize == sizeof(FString) && PropertyOffset != UINT32_MAX &&
                    PropertyOffset < 0x10000 &&
                    (ClassSize <= 0 || PropertyOffset + sizeof(FString) <=
                        static_cast<uint32>(ClassSize)) &&
                    SDK::MemReadable(reinterpret_cast<uint8*>(PlayerState) + PropertyOffset,
                        sizeof(FString)))
                {
                    std::wstring WideName(Name.begin(), Name.end());
                    FString NewName(WideName.c_str());
                    auto Target = reinterpret_cast<FString*>(
                        reinterpret_cast<uint8*>(PlayerState) + PropertyOffset);
                    *Target = NewName;
                    if (auto Function = PlayerState->GetFunction("OnRep_PlayerName"))
                        PlayerState->ProcessEvent(Function, nullptr);
                    PlayerState->ForceNetUpdate();
                    bNameSet = true;
                }
            }
            if (bNameSet)
            {
                WriteNativeBotsEventLog("[Bots] identity name=set");
                BotReportAddIdentity("name=set name=" + Name);
            }
            else
            {
                WriteNativeBotsEventLog(
                    "[Bots] identity name=gap reason=player_name_property_missing");
                BotReportAddIdentity("name=gap reason=player_name_property_missing");
            }
        }
    }

    void ApplyBotIdentityGuarded(AFortGameStateAthena* GameState, AFortGameMode* GameMode,
        AFortPlayerControllerAthena* HostController, FNativeBotsRuntimeState& State) noexcept
    {
        __try
        {
            ApplyBotIdentityUnsafe(GameState, GameMode, HostController, State);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            if (!State.bIdentityGapLogged)
            {
                State.bIdentityGapLogged = true;
                WriteNativeBotsEventLog("[Bots] identity gap=failed reason=exception");
                BotReportAddIdentity("gap=failed reason=exception");
            }
        }
    }

    void LogNativeBotPathResult(const char* Path, const char* Signature,
        const char* BufferStatus, bool bOk, const std::string& Reason)
    {
        char Line[512]{};
        std::snprintf(Line, sizeof(Line),
            "[Bots] path=%s sig=%s buffer=%s result=%s reason=%s",
            Path ? Path : "unknown", Signature ? Signature : "none",
            BufferStatus ? BufferStatus : "not_checked", bOk ? "ok" : "failed",
            Reason.empty() ? "unknown" : Reason.c_str());
        WriteNativeBotsEventLog("%s", Line);
        BotReportAddPath(Line);
    }

    bool IsLayoutHintReason(const std::string& Reason)
    {
        return Reason == "layout_mismatch" ||
            Reason == "component_list_missing" ||
            Reason == "spawnailist_class_missing" ||
            Reason == "spawnailist_data_class_missing" ||
            Reason == "spawnailist_cdo_missing" ||
            Reason == "spawnailist_layout_mismatch" ||
            Reason == "spawnailist_create_missing" ||
            Reason == "spawnailist_type_mismatch";
    }

    bool RunSpawnAttempt(UWorld* World, AFortGameMode* GameMode,
        AFortGameStateAthena* GameState, UObject* BotManager,
        AFortPlayerControllerAthena* HostController, FNativeBotsRuntimeState& State,
        bool* OutLayoutHintOnly = nullptr)
    {
        if (OutLayoutHintOnly)
            *OutLayoutHintOnly = true;
        AActor* HostPawn = nullptr;
        if (HostController)
        {
            if (HostController->HasMyFortPawn() &&
                IsSaneObject(reinterpret_cast<UObject*>(HostController->MyFortPawn)))
                HostPawn = reinterpret_cast<AActor*>(HostController->MyFortPawn);
            else if (HostController->HasPawn() &&
                IsSaneObject(reinterpret_cast<UObject*>(HostController->Pawn)))
                HostPawn = reinterpret_cast<AActor*>(HostController->Pawn);
        }

        FVector BaseLocation{};
        FRotator BaseRotation{};
        if (HostPawn)
        {
            BaseLocation = HostPawn->K2_GetActorLocation();
            BaseRotation = HostPawn->K2_GetActorRotation();
        }
        const int SpawnIndex = State.Spawned + State.Failed;
        const double AngleDegrees = static_cast<double>((SpawnIndex % 24) * 15);
        const double AngleRadians = AngleDegrees * 3.14159265358979323846 / 180.0;
        const double Radius = 260.0 + static_cast<double>((SpawnIndex / 24) % 8) * 120.0;
        FVector SpawnLocation(BaseLocation.X + std::cos(AngleRadians) * Radius,
            BaseLocation.Y + std::sin(AngleRadians) * Radius, BaseLocation.Z);
        FRotator SpawnRotation(0.0, AngleDegrees, 0.0);

        FBotSpawnInvocationContext Context{};
        Context.World = World;
        Context.GameMode = reinterpret_cast<UObject*>(GameMode);
        Context.GameState = reinterpret_cast<UObject*>(GameState);
        Context.BotManager = BotManager;
        Context.HostController = reinterpret_cast<AActor*>(HostController);
        Context.HostPawn = HostPawn;
        Context.ActorClass = GameMode && GameMode->HasDefaultPawnClass()
            ? GameMode->DefaultPawnClass : nullptr;
        Context.SpawnLocation = SpawnLocation;
        Context.SpawnRotation = SpawnRotation;
        Context.BotCustomizationData = GetBotCustomizationData(State);

        // 1) UAthenaAIServicePlayerBots::SpawnAI (28.30 dump)
        {
            bool bOk = false;
            bool bBufferOk = false;
            bool bBufferAttempted = false;
            std::string Reason;
            if (!kBotSdkDirectSpawnEnabled)
                Reason = "direct_spawn_disabled";
            else if (!GBotSdkLayoutState.bServiceOk || !GBotSdkLayoutState.bSystemOk ||
                !GBotSdkLayoutState.bWorldAISystemOk)
                Reason = "layout_mismatch";
            else
            {
                std::string ServiceSource;
                UObject* Service = FindAIServicePlayerBots(World, GameMode, HostController,
                    State, ServiceSource);
                if (!IsSaneObject(Service))
                {
                    Reason = "service_not_found";
                    if (!State.bServiceUnavailableLogged)
                    {
                        State.bServiceUnavailableLogged = true;
                        WriteNativeBotsEventLog(
                            "[Bots] spawnai unavailable reason=service_not_found");
                    }
                }
                else
                {
                    auto PlayerBotsService =
                        reinterpret_cast<UAthenaAIServicePlayerBots*>(Service);
                    UFunction* Function = PlayerBotsService->GetFunction("SpawnAI");
                    if (!IsSaneObject(reinterpret_cast<UObject*>(Function)))
                        Reason = "spawnai_function_missing";
                    else
                    {
                        Context.ComponentList = GetSpawnAiComponentList(State, World);
                        if (!Context.ComponentList &&
                            PlayerBotsService->HasDefaultAISpawnerDataComponentList())
                        {
                            UObject* DefaultList =
                                PlayerBotsService->DefaultAISpawnerDataComponentList;
                            const UClass* ListClass = SDK::FindClass(
                                "FortAthenaAISpawnerDataComponentList");
                            if (IsSaneObject(DefaultList) && ListClass && DefaultList->Class &&
                                DefaultList->Class->IsA(ListClass))
                                Context.ComponentList = DefaultList;
                        }
                        if (!Context.ComponentList)
                        {
                            Reason = State.SpawnAiListReason.empty()
                                ? "component_list_missing" : State.SpawnAiListReason;
                        }
                        else
                        {
                            bBufferAttempted = true;
                            bOk = InvokeSpawnFunction(Service, Function, Context, "spawnai",
                                GameState, Reason, &bBufferOk);
                        }
                    }
                }
            }
            if (bBufferAttempted && !bBufferOk && Reason == "layout_mismatch")
                WriteNativeBotsEventLog("[Bots] path=spawnai failed reason=layout_mismatch");
            const char* BufferStatus = !bBufferAttempted ? "not_checked" :
                (bBufferOk ? "ok" : "failed");
            LogNativeBotPathResult("spawnai",
                "SpawnAI(FVector&,FRotator&,List*)->APawn*", BufferStatus, bOk, Reason);
            if (bOk)
                ++State.SpawnAiOk;
            else
                ++State.SpawnAiFail;
            if (bOk)
                return true;
            if (OutLayoutHintOnly && !IsLayoutHintReason(Reason))
                *OutLayoutHintOnly = false;
        }

        // 2) UAthenaAISpawner::RequestSpawn (28.30 dump)
        {
            bool bOk = false;
            bool bBufferOk = false;
            bool bBufferAttempted = false;
            std::string Reason;
            if (!GBotSdkLayoutState.bSystemOk || !GBotSdkLayoutState.bSpawnerOk ||
                !GBotSdkLayoutState.bWorldAISystemOk)
                Reason = "layout_mismatch";
            else
            {
                UAthenaAISystem* AISystem = GetWorldAthenaAISystem(World);
                if (!IsSaneObject(reinterpret_cast<UObject*>(AISystem)))
                    Reason = "ai_system_missing";
                else
                {
                    UAthenaAISpawner* Spawner = AISystem->HasAISpawner()
                        ? AISystem->AISpawner : nullptr;
                    if (!IsSaneObject(reinterpret_cast<UObject*>(Spawner)))
                        Reason = "ai_spawner_missing";
                    else
                    {
                        UFunction* Function = Spawner->GetFunction("RequestSpawn");
                        if (!IsSaneObject(reinterpret_cast<UObject*>(Function)))
                            Reason = "requestspawn_function_missing";
                        else
                        {
                            Context.Spawner = Spawner;
                            Context.ComponentList = GetAISpawnerComponentList(State, World);
                            bBufferAttempted = true;
                            bOk = InvokeSpawnFunction(Spawner, Function, Context, "spawner",
                                GameState, Reason, &bBufferOk);
                        }
                    }
                }
            }
            const char* BufferStatus = !bBufferAttempted ? "not_checked" :
                (bBufferOk ? "ok" : "failed");
            LogNativeBotPathResult("spawner",
                "RequestSpawn(List*,FTransform&,bool)->int32", BufferStatus, bOk, Reason);
            if (bOk)
                ++State.SpawnerOk;
            else
                ++State.SpawnerFail;
            if (bOk)
                return true;
            if (OutLayoutHintOnly && !IsLayoutHintReason(Reason))
                *OutLayoutHintOnly = false;
        }

        // 3) Reflection candidate
        {
            bool bOk = false;
            bool bBufferOk = false;
            bool bBufferAttempted = false;
            std::string Reason;
            if (!State.bDiscoveryDone)
            {
                State.bDiscoveryDone = true;
                State.SpawnCandidate.Reset();
                if (!RunBotSdkDiscovery(World, GameMode, GameState, BotManager, State))
                {
                    State.SpawnCandidate.Reset();
                    Reason = "discovery_failed";
                }
            }
            if (Reason.empty())
            {
                FBotSdkSpawnCandidate Candidate = State.SpawnCandidate;
                if (!Candidate.IsValid() || !IsSaneObject(Candidate.Object) ||
                    !IsSaneObject(reinterpret_cast<UObject*>(Candidate.Function)))
                    Reason = "no_matching_function";
                else
                {
                    Context.Spawner = nullptr;
                    bBufferAttempted = true;
                    bOk = InvokeSpawnFunction(Candidate.Object, Candidate.Function, Context,
                        "reflection", GameState, Reason, &bBufferOk);
                }
            }
            const char* BufferStatus = !bBufferAttempted ? "not_checked" :
                (bBufferOk ? "ok" : "failed");
            LogNativeBotPathResult("reflection", "reflection", BufferStatus, bOk, Reason);
            if (bOk)
                ++State.ReflectionOk;
            else
                ++State.ReflectionFail;
            if (bOk)
                return true;
            if (OutLayoutHintOnly && !IsLayoutHintReason(Reason))
                *OutLayoutHintOnly = false;
        }
        return false;
    }

    void DestroyNativeActorOnce(AActor* Actor, std::unordered_set<AActor*>& Destroyed)
    {
        if (!Actor || !Destroyed.insert(Actor).second)
            return;
        if (!IsSaneObject(reinterpret_cast<UObject*>(Actor)))
            return;
        __try
        {
            Actor->K2_DestroyActor();
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    int ClearNativeBotsUnsafe()
    {
        UWorld* World = UWorld::GetWorld();
        AFortGameMode* GameMode = World && World->AuthorityGameMode
            ? reinterpret_cast<AFortGameMode*>(World->AuthorityGameMode) : nullptr;
        AFortGameStateAthena* GameState = World
            ? reinterpret_cast<AFortGameStateAthena*>(World->GameState) : nullptr;
        if (GameMode && GameMode->HasGameState() && GameMode->GameState)
            GameState = GameMode->GameState;
        if (!World || !GameMode || !GameState)
            return 0;

        int Removed = 0;
        std::unordered_set<AActor*> DestroyedActors;
        std::unordered_set<AActor*> HandledControllers;
        std::unordered_set<AFortPlayerStateAthena*> CountedStates;
        std::unordered_set<AActor*> PawnActors;

        auto RemoveControllerFromArrays = [&](AActor* Controller, AFortPlayerStateAthena* State)
        {
            if (GameMode->HasAliveBots())
            {
                for (int32 Index = GameMode->AliveBots.Num() - 1; Index >= 0; --Index)
                {
                    if (GameMode->AliveBots[Index] == Controller)
                        GameMode->AliveBots.Remove(Index);
                }
            }
            if (GameMode->HasAlivePlayers())
            {
                for (int32 Index = GameMode->AlivePlayers.Num() - 1; Index >= 0; --Index)
                {
                    if (GameMode->AlivePlayers[Index] == Controller)
                        GameMode->AlivePlayers.Remove(Index);
                }
            }
            if (State && GameState->HasPlayerArray())
            {
                for (int32 Index = GameState->PlayerArray.Num() - 1; Index >= 0; --Index)
                {
                    if (GameState->PlayerArray[Index] == State)
                        GameState->PlayerArray.Remove(Index);
                }
            }
        };

        auto DestroyNativeBot = [&](AFortPlayerStateAthena* State, AActor* Controller)
        {
            if (Controller)
                HandledControllers.insert(Controller);
            if (State && CountedStates.insert(State).second)
                ++Removed;
            else if (!State && Controller && DestroyedActors.insert(Controller).second)
                ++Removed;

            if (Controller && IsSaneObject(reinterpret_cast<UObject*>(Controller)) &&
                Controller->IsA(AFortAthenaAIBotController::StaticClass()))
            {
                auto BotController = reinterpret_cast<AFortAthenaAIBotController*>(Controller);
                if (BotController->HasPlayerBotPawn() && BotController->PlayerBotPawn)
                {
                    auto Pawn = BotController->PlayerBotPawn;
                    if (PawnActors.insert(Pawn).second)
                        DestroyNativeActorOnce(Pawn, DestroyedActors);
                }
                if (BotController->HasPawn() && BotController->Pawn)
                {
                    auto Pawn = BotController->Pawn;
                    if (PawnActors.insert(Pawn).second)
                        DestroyNativeActorOnce(Pawn, DestroyedActors);
                }
                if (BotController->HasPlayerState() && BotController->PlayerState)
                {
                    auto ControllerState = reinterpret_cast<AFortPlayerStateAthena*>(
                        BotController->PlayerState);
                    if (IsSaneObject(reinterpret_cast<UObject*>(ControllerState)))
                    {
                        if (!State)
                            State = ControllerState;
                        if (CountedStates.insert(State).second)
                            ++Removed;
                        DestroyNativeActorOnce(reinterpret_cast<AActor*>(State), DestroyedActors);
                    }
                }
            }

            if (State)
                DestroyNativeActorOnce(reinterpret_cast<AActor*>(State), DestroyedActors);
            if (Controller)
                DestroyNativeActorOnce(Controller, DestroyedActors);
            RemoveControllerFromArrays(Controller, State);
        };

        if (GameState->HasPlayerArray())
        {
            for (int32 Index = GameState->PlayerArray.Num() - 1; Index >= 0; --Index)
            {
                auto State = GameState->PlayerArray[Index];
                if (!IsSaneObject(reinterpret_cast<UObject*>(State)) || !State->HasbIsABot() ||
                    !State->bIsABot)
                    continue;
                AActor* Owner = State->HasOwner() ? State->Owner : nullptr;
                if (Owner && IsSaneObject(reinterpret_cast<UObject*>(Owner)) &&
                    Owner->IsA(AFortPlayerControllerAthena::StaticClass()))
                    continue; // synthetic GUI bot is owned by BotTest cleanup
                GameState->PlayerArray.Remove(Index);
                auto Controller = FindNativeBotController(GameMode, State);
                DestroyNativeBot(State, reinterpret_cast<AActor*>(Controller));
            }
        }

        if (GameMode->HasAliveBots())
        {
            for (int32 Index = GameMode->AliveBots.Num() - 1; Index >= 0; --Index)
            {
                auto Actor = GameMode->AliveBots[Index];
                if (!IsSaneObject(reinterpret_cast<UObject*>(Actor)) ||
                    !Actor->IsA(AFortAthenaAIBotController::StaticClass()))
                    continue;
                if (HandledControllers.contains(Actor))
                {
                    GameMode->AliveBots.Remove(Index);
                    continue;
                }
                GameMode->AliveBots.Remove(Index);
                auto BotController = reinterpret_cast<AFortAthenaAIBotController*>(Actor);
                AFortPlayerStateAthena* State = nullptr;
                if (BotController->HasPlayerState() &&
                    IsSaneObject(reinterpret_cast<UObject*>(BotController->PlayerState)) &&
                    BotController->PlayerState->IsA(AFortPlayerStateAthena::StaticClass()))
                    State = reinterpret_cast<AFortPlayerStateAthena*>(BotController->PlayerState);
                if (State && GameState->HasPlayerArray())
                {
                    for (int32 PlayerIndex = GameState->PlayerArray.Num() - 1;
                        PlayerIndex >= 0; --PlayerIndex)
                    {
                        if (GameState->PlayerArray[PlayerIndex] == State)
                            GameState->PlayerArray.Remove(PlayerIndex);
                    }
                }
                DestroyNativeBot(State, Actor);
            }
        }

        UObject* BotManager = GameMode->HasServerBotManager() ? GameMode->ServerBotManager : nullptr;
        if (IsSaneObject(BotManager) && BotManager->IsA(
                UFortServerBotManagerAthena::StaticClass()))
        {
            auto Manager = reinterpret_cast<UFortServerBotManagerAthena*>(BotManager);
            if (Manager->HasPlayerBots())
                Manager->GetPlayerBots().Clear();
            if (Manager->HasNoneAthenaParticipantBots())
                Manager->GetNoneAthenaParticipantBots().Clear();
            if (Manager->HasNonAthenaParticipantBots())
                Manager->GetNonAthenaParticipantBots().Clear();
        }

        ResetNativeBotsMatchState();
        NativeBots::GAlive.store(0, std::memory_order_release);
        NativeBots::GRequested.store(0, std::memory_order_release);
        NativeBots::GSpawned.store(0, std::memory_order_release);
        NativeBots::GFailed.store(0, std::memory_order_release);
        NativeBots::GStreak.store(0, std::memory_order_release);
        return Removed;
    }

    void NativeBotsTickUnsafe()
    {
        if (!FConfiguration::bPlayerBots.load(std::memory_order_acquire))
        {
            NativeBots::GStatus.store(static_cast<int>(NativeBots::EStatus::Disabled),
                std::memory_order_release);
            NativeBots::GAlive.store(0, std::memory_order_release);
            NativeBots::GRequested.store(0, std::memory_order_release);
            NativeBots::GSpawned.store(0, std::memory_order_release);
            NativeBots::GFailed.store(0, std::memory_order_release);
            NativeBots::GStreak.store(0, std::memory_order_release);
            ResetNativeBotsMatchState();
            return;
        }

        RunBotSdkLayoutCheck();

        UWorld* World = UWorld::GetWorld();
        AFortGameMode* GameMode = World && World->AuthorityGameMode
            ? reinterpret_cast<AFortGameMode*>(World->AuthorityGameMode) : nullptr;
        AFortGameStateAthena* GameState = World
            ? reinterpret_cast<AFortGameStateAthena*>(World->GameState) : nullptr;
        if (GameMode && GameMode->HasGameState() && GameMode->GameState)
            GameState = GameMode->GameState;

        if (World != GNativeBotsState.World)
        {
            GNativeBotsState.World = World;
            GNativeBotsState.GameState = nullptr;
            ResetNativeBotsMatchState();
            BotReportResetForMatch();
        }

        int Requested = FConfiguration::BotCount.load(std::memory_order_acquire);
        if (Requested < 0)
            Requested = 0;
        if (Requested > 100)
            Requested = 100;

        if (!World || !GameMode || !GameState)
        {
            NativeBots::GStatus.store(static_cast<int>(NativeBots::EStatus::Unavailable),
                std::memory_order_release);
            NativeBots::GAlive.store(0, std::memory_order_release);
            NativeBots::GRequested.store(Requested, std::memory_order_release);
            NativeBots::GSpawned.store(GNativeBotsState.Spawned, std::memory_order_release);
            NativeBots::GFailed.store(GNativeBotsState.Failed, std::memory_order_release);
            NativeBots::GStreak.store(GNativeBotsState.Streak, std::memory_order_release);
            BotReportSetUnavailable("world_state_missing");
            return;
        }

        if (reinterpret_cast<UObject*>(GameState) != GNativeBotsState.GameState)
        {
            GNativeBotsState.GameState = reinterpret_cast<UObject*>(GameState);
            ResetNativeBotsMatchState();
            BotReportResetForMatch();
        }

        BotReportEnsure(World, GameMode, GameState);

        UObject* BotManager = GameMode->HasServerBotManager()
            ? GameMode->ServerBotManager : nullptr;
        auto HostController = FindHostController(World, GameMode);
        const ULONGLONG Now = GetTickCount64();

        ApplyBotIdentityGuarded(GameState, GameMode, HostController, GNativeBotsState);

        int Alive = CountNativeAliveBots(GameMode, GameState);
        bool bJustFailed = false;
        if (!GNativeBotsState.bFailedTerminal && Requested > 0 &&
            GNativeBotsState.Spawned < Requested && Alive < Requested &&
            (GNativeBotsState.NextAttemptMs == 0 || Now >= GNativeBotsState.NextAttemptMs))
        {
            bool bLayoutHintOnly = false;
            const bool bSpawned = RunSpawnAttempt(World, GameMode, GameState, BotManager,
                HostController, GNativeBotsState, &bLayoutHintOnly);
            GNativeBotsState.NextAttemptMs = Now + 1000;
            if (bSpawned)
            {
                ++GNativeBotsState.Spawned;
                GNativeBotsState.Streak = 0;
                ApplyBotIdentityGuarded(GameState, GameMode, HostController, GNativeBotsState);
            }
            else
            {
                ++GNativeBotsState.Failed;
                if (bLayoutHintOnly)
                {
                    // R15: layout hints are not spawn failures and do not count
                    // toward the 5-failure terminal stop.
                    WriteNativeBotsEventLog(
                        "[Bots] spawn hint=layout_mismatch streak_unchanged=%d failed=%d",
                        GNativeBotsState.Streak, GNativeBotsState.Failed);
                }
                else
                {
                    ++GNativeBotsState.Streak;
                    if (GNativeBotsState.Streak >= 5)
                    {
                        GNativeBotsState.bFailedTerminal = true;
                        bJustFailed = true;
                        WriteNativeBotsEventLog(
                            "[Bots] status=failed reason=streak_limit failed=%d",
                            GNativeBotsState.Failed);
                    }
                }
            }
            Alive = CountNativeAliveBots(GameMode, GameState);
        }

        NativeBots::EStatus Status = NativeBots::EStatus::Active;
        if (GNativeBotsState.bFailedTerminal)
            Status = NativeBots::EStatus::Failed;
        NativeBots::GStatus.store(static_cast<int>(Status), std::memory_order_release);
        NativeBots::GAlive.store(Alive, std::memory_order_release);
        NativeBots::GRequested.store(Requested, std::memory_order_release);
        NativeBots::GSpawned.store(GNativeBotsState.Spawned, std::memory_order_release);
        NativeBots::GFailed.store(GNativeBotsState.Failed, std::memory_order_release);
        NativeBots::GStreak.store(GNativeBotsState.Streak, std::memory_order_release);

        const bool bEmitTick = GNativeBotsState.LastTickLogMs == 0 ||
            Now >= GNativeBotsState.LastTickLogMs + 1000;
        if (bEmitTick)
        {
            WriteNativeBotsEventLog(
                "[Bots] tick alive=%d requested=%d spawned=%d failed=%d streak=%d",
                Alive, Requested, GNativeBotsState.Spawned, GNativeBotsState.Failed,
                GNativeBotsState.Streak);
            GNativeBotsState.LastTickLogMs = Now;
        }

        const char* ReportStatus = "active";
        if (GNativeBotsState.bFailedTerminal)
            ReportStatus = "failed reason=streak_limit";
        else if (Status == NativeBots::EStatus::Unavailable)
            ReportStatus = "unavailable";
        else if (Status == NativeBots::EStatus::Disabled)
            ReportStatus = "disabled";
        char PathCounters[256]{};
        std::snprintf(PathCounters, sizeof(PathCounters),
            "spawnai ok=%d fail=%d spawner ok=%d fail=%d reflection ok=%d fail=%d",
            GNativeBotsState.SpawnAiOk, GNativeBotsState.SpawnAiFail,
            GNativeBotsState.SpawnerOk, GNativeBotsState.SpawnerFail,
            GNativeBotsState.ReflectionOk, GNativeBotsState.ReflectionFail);
        BotReportSetPathCounters(PathCounters);
        BotReportUpdateCounters(Alive, Requested, GNativeBotsState.Spawned,
            GNativeBotsState.Failed, GNativeBotsState.Streak, ReportStatus,
            bEmitTick || bJustFailed);
        BotReportObserveMatchEnd(GameMode, GameState);
    }

    void NativeBotsHandleException()
    {
        NativeBots::GStatus.store(static_cast<int>(NativeBots::EStatus::Unavailable),
            std::memory_order_release);
        NativeBots::GAlive.store(0, std::memory_order_release);
        NativeBots::GRequested.store(0, std::memory_order_release);
        NativeBots::GSpawned.store(0, std::memory_order_release);
        NativeBots::GFailed.store(0, std::memory_order_release);
        NativeBots::GStreak.store(0, std::memory_order_release);

        static ULONGLONG LastExceptionLogMs = 0;
        const ULONGLONG Now = GetTickCount64();
        if (FConfiguration::bPlayerBots.load(std::memory_order_acquire) &&
            (LastExceptionLogMs == 0 || Now >= LastExceptionLogMs + 10000))
        {
            LastExceptionLogMs = Now;
            WriteNativeBotsEventLog("[Bots] native unavailable reason=exception");
        }
        BotReportSetUnavailable("exception");
    }
}

int NativeBots::ClearNativeBotsOnGameThread() noexcept
{
    __try
    {
        return ClearNativeBotsUnsafe();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

void NativeBots::GameThreadTick() noexcept
{
    __try
    {
        NativeBotsTickUnsafe();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        NativeBotsHandleException();
    }
}
// R17: Bosses via Velora R6 spawner-data classes and the belegten SpawnAI path.
// Die fuenf Spawner-Data-Pfade und die Map-Koordinaten kommen woertlich aus
// Velora R6 (FortAthenaLivingWorldManager.cpp). Magnesium laedt die Klasse per
// StaticLoadObject, baut die Component-List mit CreateComponentListFromClass
// (R14-Helfer) und spawnt ueber UAthenaAIServicePlayerBots::SpawnAI.
// TrySpawnEvent wird nicht erzwungen. Nach dem Spawn wird der Actor in der Welt
// gesucht: [Bosses] verify name=... found=1|0. Ohne Fund kein Erfolg.
namespace
{
    struct FBossDefinition
    {
        const wchar_t* Name;
        const wchar_t* Poi;
        const wchar_t* ClassPath;
        const wchar_t* PawnToken;
        double MapU;
        double MapV;
    };

    const FBossDefinition& GetBossDefinition(int Index)
    {
        static const FBossDefinition Definitions[] =
        {
            { L"Oscar", L"Lavish_Lair", L"/PaprikaBosses/SpawnerData/BengalBasher/BP_AIBSD_PaprikaBoss_BengalBasher.BP_AIBSD_PaprikaBoss_BengalBasher_C", L"PaprikaBoss_BengalBasher", 0.475, 0.285 },
            { L"Nisha", L"Fencing_Fields", L"/PaprikaBosses/SpawnerData/CeremonialGuard/BP_AIBSD_PaprikaBoss_CeremonialGuard.BP_AIBSD_PaprikaBoss_CeremonialGuard_C", L"PaprikaBoss_CeremonialGuard", 0.456, 0.682 },
            { L"Montague", L"Grand_Glacier", L"/PaprikaBosses/SpawnerData/DiamondHeart/BP_AIBSD_PaprikaBoss_DiamondHeart.BP_AIBSD_PaprikaBoss_DiamondHeart_C", L"PaprikaBoss_DiamondHeart", 0.850, 0.470 },
            { L"Valeria", L"Reckless_Railways", L"/PaprikaBosses/SpawnerData/MadameMoth/BP_AIBSD_PaprikaBoss_MadameMoth.BP_AIBSD_PaprikaBoss_MadameMoth_C", L"PaprikaBoss_MadameMoth", 0.685, 0.458 },
            { L"Peter Griffin", L"Snooty_Steppes", L"/PaprikaBosses/SpawnerData/ZebraScramble/BP_AIBSD_PaprikaBoss_ZebraScramble.BP_AIBSD_PaprikaBoss_ZebraScramble_C", L"PaprikaBoss_ZebraScramble", 0.200, 0.778 },
        };
        if (Index < 0 || Index >= 5)
            Index = 0;
        return Definitions[Index];
    }

    std::string BossAscii(const wchar_t* Text)
    {
        std::string Out;
        if (!Text)
            return "unknown";
        while (*Text && Out.size() < 170)
        {
            const unsigned int Character = static_cast<unsigned int>(*Text++);
            Out.push_back(Character >= 0x20 && Character <= 0x7e
                ? static_cast<char>(Character) : '?');
        }
        if (Out.empty())
            return "unknown";
        return BotReportSanitize(Out, 170);
    }

    void WriteBossLog(const char* Format, ...)
    {
        if (!FConfiguration::bSpawnBosses.load(std::memory_order_acquire))
            return;
        char Line[900]{};
        va_list Args;
        va_start(Args, Format);
        vsnprintf_s(Line, sizeof(Line), _TRUNCATE, Format, Args);
        va_end(Args);
        if (!Line[0])
            return;
        SDK::DbgLog("%s\n", Line);
        DiagLog::WriteLine("%s", Line);
    }

    void WriteBossVerboseLog(const char* Format, ...)
    {
        if (!FConfiguration::bSpawnBosses.load(std::memory_order_acquire) ||
            !FConfiguration::bVerboseDiag.load(std::memory_order_acquire))
            return;
        char Line[900]{};
        va_list Args;
        va_start(Args, Format);
        vsnprintf_s(Line, sizeof(Line), _TRUNCATE, Format, Args);
        va_end(Args);
        if (!Line[0])
            return;
        SDK::DbgLog("%s\n", Line);
        DiagLog::WriteLine("%s", Line);
    }

    void LivingWorldAddLine(const std::string& Line)
    {
        GBotReportState.LivingWorldLines.push_back(BotReportSanitize(Line, 185));
    }

    struct FBossPendingVerify
    {
        std::string BossName;
        std::string PawnToken;
        FVector Location{};
        ULONGLONG VerifyAtMs = 0;
        UObject* ReturnedObject = nullptr;
    };

    struct FBossRuntimeState
    {
        UWorld* World = nullptr;
        UObject* GameState = nullptr;
        bool bDiscoveryDone = false;
        bool bUnavailable = false;
        bool bTerminal = false;
        bool bDone = false;
        bool bStateLogged = false;
        std::string UnavailableReason;
        std::string LastFailureReason;
        unsigned int AttemptedMask = 0;
        UClass* SpawnerClasses[5] = {};
        std::vector<FBossPendingVerify> PendingVerify;
        int Requested = 0;
        int NextIndex = 0;
        int Spawned = 0;
        int Failed = 0;
        int Streak = 0;
        ULONGLONG NextAttemptMs = 0;
    };

    FBossRuntimeState GBossState;
    FNativeBotsRuntimeState GBossBotsState;

    void ResetBossRuntimeState()
    {
        GBossState.World = nullptr;
        GBossState.GameState = nullptr;
        GBossState.bDiscoveryDone = false;
        GBossState.bUnavailable = false;
        GBossState.bTerminal = false;
        GBossState.bDone = false;
        GBossState.bStateLogged = false;
        GBossState.UnavailableReason.clear();
        GBossState.LastFailureReason.clear();
        GBossState.AttemptedMask = 0;
        for (int Index = 0; Index < 5; ++Index)
            GBossState.SpawnerClasses[Index] = nullptr;
        GBossState.PendingVerify.clear();
        GBossState.Requested = 0;
        GBossState.NextIndex = 0;
        GBossState.Spawned = 0;
        GBossState.Failed = 0;
        GBossState.Streak = 0;
        GBossState.NextAttemptMs = 0;
        GBossBotsState.AIService = nullptr;
        GBossBotsState.AIServiceSource.clear();
        GBossBotsState.bServiceLogged = false;
        Bosses::GRequested.store(0, std::memory_order_release);
        Bosses::GSpawned.store(0, std::memory_order_release);
        Bosses::GFailed.store(0, std::memory_order_release);
        Bosses::GStreak.store(0, std::memory_order_release);
        Bosses::GStatusReason.store(static_cast<int>(Bosses::EReason::None),
            std::memory_order_release);
    }

    void StoreBossCounters()
    {
        Bosses::GRequested.store(GBossState.Requested, std::memory_order_release);
        Bosses::GSpawned.store(GBossState.Spawned, std::memory_order_release);
        Bosses::GFailed.store(GBossState.Failed, std::memory_order_release);
        Bosses::GStreak.store(GBossState.Streak, std::memory_order_release);
    }

    void SetBossReportStatus(const char* StatusText, bool bFlush)
    {
        if (!GBotReportState.bActive)
            return;
        char Status[256]{};
        std::snprintf(Status, sizeof(Status),
            "status=%s requested=%d spawned=%d failed=%d streak=%d",
            StatusText ? StatusText : "unknown", GBossState.Requested,
            GBossState.Spawned, GBossState.Failed, GBossState.Streak);
        GBotReportState.LivingWorldStatusLine = BotReportSanitize(Status, 185);
        if (bFlush)
            BotReportFlush();
    }

    void PublishBossStatus(Bosses::EStatus Status, bool bFlush)
    {
        StoreBossCounters();
        Bosses::GStatus.store(static_cast<int>(Status), std::memory_order_release);
        if (GBotReportState.bActive)
            SetBossReportStatus(Bosses::GetStatusText(static_cast<int>(Status)), bFlush);
    }

    int BossReasonCode(const char* Reason)
    {
        const std::string Text = Reason ? Reason : "";
        if (Text == "no_boss_event")
            return static_cast<int>(Bosses::EReason::NoBossEvent);
        if (Text == "livingworld_class_missing")
            return static_cast<int>(Bosses::EReason::LivingWorldClassMissing);
        if (Text == "livingworld_manager_missing")
            return static_cast<int>(Bosses::EReason::LivingWorldManagerMissing);
        if (Text == "livingworld_layout_mismatch")
            return static_cast<int>(Bosses::EReason::LivingWorldLayoutMismatch);
        if (Text == "boss_class_missing")
            return static_cast<int>(Bosses::EReason::BossClassMissing);
        if (Text == "boss_class_invalid")
            return static_cast<int>(Bosses::EReason::BossClassInvalid);
        if (Text == "component_list_failed")
            return static_cast<int>(Bosses::EReason::ComponentListFailed);
        if (Text == "spawn_failed" || Text == "returned_null" ||
            Text == "exception" || Text == "invalid_function")
            return Text == "exception"
                ? static_cast<int>(Bosses::EReason::Exception)
                : static_cast<int>(Bosses::EReason::SpawnFailed);
        if (Text == "verify_failed")
            return static_cast<int>(Bosses::EReason::VerifyFailed);
        if (Text == "ai_service_missing" || Text == "spawnai_function_missing")
            return static_cast<int>(Bosses::EReason::ServiceMissing);
        if (Text == "layout_mismatch")
            return static_cast<int>(Bosses::EReason::LayoutMismatch);
        if (Text == "no_ground_hit")
            return static_cast<int>(Bosses::EReason::NoGroundHit);
        if (Text == "streak_limit")
            return static_cast<int>(Bosses::EReason::StreakLimit);
        if (Text == "exception")
            return static_cast<int>(Bosses::EReason::Exception);
        return static_cast<int>(Bosses::EReason::Unknown);
    }

    void MarkBossUnavailable(const char* Reason)
    {
        GBossState.bUnavailable = true;
        GBossState.UnavailableReason = Reason ? Reason : "unknown";
        StoreBossCounters();
        Bosses::GStatusReason.store(BossReasonCode(GBossState.UnavailableReason.c_str()),
            std::memory_order_release);
        Bosses::GStatus.store(static_cast<int>(Bosses::EStatus::Unavailable),
            std::memory_order_release);
        if (!GBossState.bStateLogged)
        {
            GBossState.bStateLogged = true;
            WriteBossLog("[Bosses] unavailable reason=%s spawned=%d failed=%d",
                GBossState.UnavailableReason.c_str(), GBossState.Spawned, GBossState.Failed);
            if (GBossState.UnavailableReason == "no_boss_event")
                WriteBossLog("[Bosses] event result=failed reason=no_boss_event");
        }
        SetBossReportStatus(("unavailable reason=" + GBossState.UnavailableReason).c_str(), true);
    }

    bool BossIsLayoutHint(const std::string& Reason)
    {
        return Reason == "layout_mismatch";
    }

    UObject* GetBossDefaultObjectGuarded(const UClass* Class) noexcept
    {
        __try
        {
            if (!Class || !SDK::MemReadable(Class, sizeof(UClass)))
                return nullptr;
            UClass* MutableClass = const_cast<UClass*>(Class);
            return MutableClass->GetDefaultObj();
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return nullptr;
        }
    }

    struct FBossTraceHitResult
    {
        uint8 OpaqueStorage[0x120]{};
    };

    struct FBossTraceColor
    {
        float R = 0.f;
        float G = 0.f;
        float B = 0.f;
        float A = 0.f;
    };

    bool BossTraceUnsafe(UObject* WorldContext, const FVector& Start, const FVector& End,
        FVector& OutImpactPoint)
    {
        auto KismetSystemLibrary = UKismetSystemLibrary::GetDefaultObj();
        if (!KismetSystemLibrary)
            return false;
        auto LineTraceSingle = KismetSystemLibrary->GetFunction("LineTraceSingle");
        if (!LineTraceSingle)
            LineTraceSingle = KismetSystemLibrary->GetFunction("LineTraceSingle_NEW");
        if (!LineTraceSingle)
            return false;

        TArray<AActor*> ActorsToIgnore{};
        FBossTraceHitResult Hit{};
        const bool bHit = KismetSystemLibrary->Call<bool>(
            LineTraceSingle, WorldContext, Start, End, static_cast<uint8>(0), false,
            ActorsToIgnore, static_cast<uint8>(0), &Hit, true, FBossTraceColor{},
            FBossTraceColor{}, 0.f);
        ActorsToIgnore.Free();
        if (!bHit)
            return false;

        static int32 ImpactPointOffset = -2;
        if (ImpactPointOffset == -2)
        {
            auto HitResultStruct = FindStruct("HitResult");
            ImpactPointOffset = HitResultStruct ? static_cast<int32>(
                HitResultStruct->GetOffset("ImpactPoint")) : -1;
        }
        if (ImpactPointOffset < 0 || ImpactPointOffset + FVector::Size() >
                static_cast<int32>(sizeof(Hit.OpaqueStorage)))
            return false;

        auto& ImpactPoint = *(FVector*)(Hit.OpaqueStorage + ImpactPointOffset);
        if (!std::isfinite(static_cast<double>(ImpactPoint.X)) ||
            !std::isfinite(static_cast<double>(ImpactPoint.Y)) ||
            !std::isfinite(static_cast<double>(ImpactPoint.Z)))
            return false;
        OutImpactPoint = ImpactPoint;
        return true;
    }

    bool BossTraceGuarded(UObject* WorldContext, const FVector& Start, const FVector& End,
        FVector& OutImpactPoint) noexcept
    {
        __try
        {
            return BossTraceUnsafe(WorldContext, Start, End, OutImpactPoint);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool ResolveBossSpawnLocation(UWorld* World, const FBossDefinition& Definition,
        FVector& OutLocation)
    {
        const double CenterX = 8500.0;
        const double CenterY = 508.0;
        const double AxisLength = 149963.0;
        const double Su = Definition.MapU * 2.0 - 1.0;
        const double Sv = Definition.MapV * 2.0 - 1.0;
        const double MapX = CenterX - AxisLength * Sv;
        const double MapY = CenterY + AxisLength * Su;
        OutLocation = FVector(MapX, MapY, 0.0);
        FVector ImpactPoint{};
        if (!BossTraceGuarded(reinterpret_cast<UObject*>(World),
                FVector(MapX, MapY, 30000.0), FVector(MapX, MapY, -25000.0), ImpactPoint))
            return false;
        OutLocation = FVector(MapX, MapY, ImpactPoint.Z + 50.0);
        return true;
    }

    bool BossClassIsChildOfUnsafe(const UClass* Class, const UClass* Base,
        bool& bOutValid) noexcept
    {
        bOutValid = false;
        if (!Class || !Base || !SDK::MemReadable(Class, sizeof(UClass)) ||
            !SDK::MemReadable(Base, sizeof(UClass)))
            return false;
        bOutValid = true;
        const UStruct* Current = Class;
        for (int Depth = 0; Depth < 64 && Current; ++Depth)
        {
            if (!SDK::MemReadable(Current, sizeof(UStruct)))
            {
                bOutValid = false;
                return false;
            }
            if (Current == Base)
                return true;
            Current = Current->GetSuper();
        }
        return false;
    }

    UClass* LoadBossClassUnsafe(const wchar_t* Path, std::string& OutReason)
    {
        OutReason.clear();
        {
            if (!Path || !*Path)
            {
                OutReason = "boss_class_missing";
                return nullptr;
            }
            const UClass* ClassOfClass = UClass::StaticClass();
            if (!ClassOfClass || !SDK::Offsets::StaticLoadObject)
            {
                OutReason = "boss_class_missing";
                return nullptr;
            }
            const UObject* Loaded = SDK::StaticLoadObject(Path, ClassOfClass);
            if (!Loaded || !IsSaneObject(const_cast<UObject*>(Loaded)))
            {
                OutReason = "boss_class_missing";
                return nullptr;
            }
            if (!Loaded->IsA(ClassOfClass))
            {
                OutReason = "boss_class_invalid";
                return nullptr;
            }
            UClass* LoadedClass = const_cast<UClass*>(reinterpret_cast<const UClass*>(Loaded));
            const UClass* SpawnerBase = SDK::FindClass("FortAthenaAISpawnerData");
            if (!SpawnerBase || !SDK::MemReadable(SpawnerBase, sizeof(UClass)))
            {
                OutReason = "boss_class_invalid";
                return nullptr;
            }
            bool bHierarchyValid = false;
            const bool bChild = BossClassIsChildOfUnsafe(LoadedClass, SpawnerBase,
                bHierarchyValid);
            if (!bHierarchyValid || !bChild)
            {
                OutReason = "boss_class_invalid";
                return nullptr;
            }
            return LoadedClass;
        }
    }

    UClass* LoadBossClassGuarded(const wchar_t* Path, std::string& OutReason) noexcept
    {
        OutReason.clear();
        __try
        {
            return LoadBossClassUnsafe(Path, OutReason);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            OutReason = "exception";
            return nullptr;
        }
    }

    UObject* CreateBossComponentListUnsafe(UClass* BossClass, UObject* OuterObject,
        std::string& OutReason)
    {
        OutReason.clear();
        {
            if (!BossClass || !IsSaneObject(OuterObject))
            {
                OutReason = "component_list_failed";
                return nullptr;
            }
            const UClass* ListClass = SDK::FindClass("FortAthenaAISpawnerDataComponentList");
            if (!ListClass || !SDK::MemReadable(ListClass, sizeof(UClass)))
            {
                OutReason = "component_list_failed";
                return nullptr;
            }
            UObject* BossDefault = GetBossDefaultObjectGuarded(BossClass);
            if (!IsSaneObject(BossDefault))
            {
                OutReason = "component_list_failed";
                return nullptr;
            }
            bool bFromClass = true;
            UFunction* Function = BossDefault->GetFunction("CreateComponentListFromClass");
            if (!IsSaneObject(reinterpret_cast<UObject*>(Function)))
            {
                Function = BossDefault->GetFunction("CreateComponentList");
                bFromClass = false;
            }
            if (!IsSaneObject(reinterpret_cast<UObject*>(Function)))
            {
                OutReason = "component_list_failed";
                return nullptr;
            }
            std::vector<uint8> Buffer;
            FBotSpawnReturnParam ReturnParam;
            std::string Reason;
            const bool bBuilt = bFromClass
                ? BuildCreateFromClassParams(Function, BossClass, OuterObject, Buffer,
                    ReturnParam, Reason)
                : BuildCreateListParams(Function, OuterObject, Buffer, ReturnParam, Reason);
            if (!bBuilt)
            {
                OutReason = "layout_mismatch";
                return nullptr;
            }
            if (!InvokeBotSpawnGuarded(BossDefault, Function,
                    Buffer.empty() ? nullptr : Buffer.data()))
            {
                OutReason = "exception";
                return nullptr;
            }
            void* Result = nullptr;
            if (!ReadPointerReturn(ReturnParam, Buffer, Result) || !Result)
            {
                OutReason = "component_list_failed";
                return nullptr;
            }
            UObject* ComponentList = reinterpret_cast<UObject*>(Result);
            if (!IsSaneObject(ComponentList) || !ComponentList->Class ||
                !ComponentList->Class->IsA(ListClass))
            {
                OutReason = "component_list_failed";
                return nullptr;
            }
            WriteBossVerboseLog("[Bosses] component_list result=ok fn=%s class=%s",
                bFromClass ? "CreateComponentListFromClass" : "CreateComponentList",
                SafeSdkName(BossClass->Name).c_str());
            return ComponentList;
        }
    }

    UObject* CreateBossComponentListGuarded(UClass* BossClass, UObject* OuterObject,
        std::string& OutReason) noexcept
    {
        OutReason.clear();
        __try
        {
            return CreateBossComponentListUnsafe(BossClass, OuterObject, OutReason);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            OutReason = "exception";
            return nullptr;
        }
    }

    void RunBossDiscovery(UWorld* World, AFortGameStateAthena* GameState,
        AFortGameMode* GameMode)
    {
        GBossState.bDiscoveryDone = true;
        BotReportEnsure(World, GameMode, GameState);

        for (int Index = 0; Index < 5; ++Index)
        {
            const FBossDefinition& Definition = GetBossDefinition(Index);
            const std::string BossName = BossAscii(Definition.Name);
            const std::string Poi = BossAscii(Definition.Poi);
            const std::string Path = BossAscii(Definition.ClassPath);
            LivingWorldAddLine("boss=" + BossName + " poi=" + Poi +
                " pos=" + std::to_string(Definition.MapU) + "," +
                std::to_string(Definition.MapV) + " path=" + Path);
            WriteBossVerboseLog("[Bosses] definition boss=%s poi=%s path=%s token=%s",
                BossName.c_str(), Poi.c_str(), Path.c_str(),
                BossAscii(Definition.PawnToken).c_str());
        }
        LivingWorldAddLine("spawn=StaticLoadObject CreateComponentListFromClass SpawnAI");
        WriteBossVerboseLog("[Bosses] discovery source=velora_r6 spawner_data=5");
        if (!GBossState.bUnavailable && !GBossState.bDone)
            PublishBossStatus(Bosses::EStatus::Spawning, false);
    }

    void HandleBossFailure(int Index, const std::string& Reason, bool bLogSpawn)
    {
        const FBossDefinition& Definition = GetBossDefinition(Index);
        const std::string BossName = BossAscii(Definition.Name);
        const std::string Poi = BossAscii(Definition.Poi);
        const std::string Path = BossAscii(Definition.ClassPath);
        const std::string SafeReason = Reason.empty() ? "spawn_failed" : Reason;

        GBossState.Failed++;
        GBossState.LastFailureReason = SafeReason;
        if (!BossIsLayoutHint(SafeReason))
            GBossState.Streak++;
        StoreBossCounters();

        if (bLogSpawn)
        {
            WriteBossLog("[Bosses] spawn result=failed reason=%s boss=%s poi=%s path=%s",
                SafeReason.c_str(), BossName.c_str(), Poi.c_str(), Path.c_str());
        }
        LivingWorldAddLine("spawn boss=" + BossName + " result=failed reason=" + SafeReason);

        if (GBossState.Streak >= 5)
        {
            WriteBossLog("[Bosses] stop reason=streak_limit failed=%d", GBossState.Failed);
            MarkBossUnavailable("streak_limit");
            return;
        }
        if (GBotReportState.bActive)
            SetBossReportStatus("spawning", false);
    }

    void AttemptBossSpawn(UWorld* World, AFortGameMode* GameMode,
        AFortGameStateAthena* GameState, int Index, ULONGLONG Now)
    {
        const FBossDefinition& Definition = GetBossDefinition(Index);
        const std::string BossName = BossAscii(Definition.Name);
        const std::string Poi = BossAscii(Definition.Poi);
        const std::string Path = BossAscii(Definition.ClassPath);
        const std::string Token = BossAscii(Definition.PawnToken);

        FVector Location{};
        if (!ResolveBossSpawnLocation(World, Definition, Location))
        {
            HandleBossFailure(Index, "no_ground_hit", true);
            return;
        }

        std::string Reason;
        UClass* BossClass = LoadBossClassGuarded(Definition.ClassPath, Reason);
        if (!BossClass)
        {
            WriteBossVerboseLog("[Bosses] class failed boss=%s reason=%s path=%s",
                BossName.c_str(), Reason.c_str(), Path.c_str());
            HandleBossFailure(Index, Reason, true);
            return;
        }
        GBossState.SpawnerClasses[Index] = BossClass;
        WriteBossVerboseLog("[Bosses] class ok boss=%s class=%s path=%s",
            BossName.c_str(), SafeSdkName(BossClass->Name).c_str(), Path.c_str());

        UObject* ComponentList = CreateBossComponentListGuarded(BossClass,
            reinterpret_cast<UObject*>(GameState), Reason);
        if (!ComponentList)
        {
            HandleBossFailure(Index, Reason, true);
            return;
        }

        AFortPlayerControllerAthena* HostController = FindHostController(World, GameMode);
        AActor* HostPawn = nullptr;
        if (HostController)
        {
            if (HostController->HasMyFortPawn() &&
                IsSaneObject(reinterpret_cast<UObject*>(HostController->MyFortPawn)))
                HostPawn = reinterpret_cast<AActor*>(HostController->MyFortPawn);
            else if (HostController->HasPawn() &&
                IsSaneObject(reinterpret_cast<UObject*>(HostController->Pawn)))
                HostPawn = reinterpret_cast<AActor*>(HostController->Pawn);
        }
        std::string ServiceHow;
        UObject* Service = FindAIServicePlayerBots(World, GameMode, HostController,
            GBossBotsState, ServiceHow);
        if (!IsSaneObject(Service))
        {
            HandleBossFailure(Index, "ai_service_missing", true);
            return;
        }
        UFunction* SpawnAiFn = Service->GetFunction("SpawnAI");
        if (!IsSaneObject(reinterpret_cast<UObject*>(SpawnAiFn)))
        {
            HandleBossFailure(Index, "spawnai_function_missing", true);
            return;
        }

        FBotSpawnInvocationContext Context{};
        Context.World = World;
        Context.GameMode = reinterpret_cast<UObject*>(GameMode);
        Context.GameState = reinterpret_cast<UObject*>(GameState);
        Context.HostController = reinterpret_cast<AActor*>(HostController);
        Context.HostPawn = HostPawn;
        Context.ComponentList = ComponentList;
        Context.SpawnLocation = Location;
        Context.SpawnRotation = FRotator(0.0, static_cast<double>(Index * 45), 0.0);

        bool bBufferOk = false;
        void* ReturnedObject = nullptr;
        const bool bOk = InvokeSpawnFunction(Service, SpawnAiFn, Context, "spawnai",
            GameState, Reason, &bBufferOk, &ReturnedObject);
        if (!bOk)
        {
            HandleBossFailure(Index, Reason.empty() ? "spawn_failed" : Reason, true);
            return;
        }

        WriteBossLog("[Bosses] spawn result=ok boss=%s poi=%s loc=%.0f %.0f %.0f class=%s via=spawnai service=%s returned=%d",
            BossName.c_str(), Poi.c_str(), Location.X, Location.Y, Location.Z,
            SafeSdkName(BossClass->Name).c_str(), ServiceHow.c_str(),
            ReturnedObject ? 1 : 0);
        LivingWorldAddLine("spawn boss=" + BossName + " result=ok via=spawnai class=" +
            SafeSdkName(BossClass->Name));

        FBossPendingVerify Pending;
        Pending.BossName = BossName;
        Pending.PawnToken = Token;
        Pending.Location = Location;
        Pending.VerifyAtMs = Now + 1000;
        Pending.ReturnedObject = reinterpret_cast<UObject*>(ReturnedObject);
        GBossState.PendingVerify.push_back(Pending);
        PublishBossStatus(Bosses::EStatus::Spawning, false);
    }

    void VerifyPendingBosses(UWorld* World, ULONGLONG Now)
    {
        if (GBossState.PendingVerify.empty())
            return;

        struct FVerifyEntry
        {
            FBossPendingVerify Pending;
            int BossIndex = 0;
        };
        std::vector<FVerifyEntry> Due;
        for (size_t Index = 0; Index < GBossState.PendingVerify.size();)
        {
            if (Now >= GBossState.PendingVerify[Index].VerifyAtMs)
            {
                FVerifyEntry Entry;
                Entry.Pending = GBossState.PendingVerify[Index];
                Entry.BossIndex = -1;
                for (int DefIndex = 0; DefIndex < 5; ++DefIndex)
                {
                    if (Entry.Pending.BossName == BossAscii(GetBossDefinition(DefIndex).Name))
                    {
                        Entry.BossIndex = DefIndex;
                        break;
                    }
                }
                Due.push_back(Entry);
                GBossState.PendingVerify.erase(GBossState.PendingVerify.begin() +
                    static_cast<std::ptrdiff_t>(Index));
            }
            else
            {
                ++Index;
            }
        }
        if (Due.empty())
            return;

        TArray<AActor*> Pawns = UGameplayStatics::GetAllActorsOfClass(World, AActor::StaticClass());
        for (const FVerifyEntry& Entry : Due)
        {
            bool bFound = false;
            std::string FoundClass = "none";
            for (int32 PawnIndex = 0; PawnIndex < Pawns.Num(); ++PawnIndex)
            {
                AActor* Actor = Pawns[PawnIndex];
                if (!Actor || !IsSaneObject(reinterpret_cast<UObject*>(Actor)) ||
                    !Actor->Class)
                    continue;
                const std::string ClassName = SafeSdkName(Actor->Class->Name);
                if (ClassName.find(Entry.Pending.PawnToken) == std::string::npos)
                    continue;
                const FVector ActorLocation = Actor->K2_GetActorLocation();
                const double DeltaX = static_cast<double>(ActorLocation.X) -
                    static_cast<double>(Entry.Pending.Location.X);
                const double DeltaY = static_cast<double>(ActorLocation.Y) -
                    static_cast<double>(Entry.Pending.Location.Y);
                const double DeltaZ = static_cast<double>(ActorLocation.Z) -
                    static_cast<double>(Entry.Pending.Location.Z);
                if (DeltaX * DeltaX + DeltaY * DeltaY + DeltaZ * DeltaZ > 1500.0 * 1500.0)
                    continue;
                bFound = true;
                FoundClass = ClassName;
                break;
            }

            if (bFound)
            {
                GBossState.Spawned++;
                GBossState.Streak = 0;
                StoreBossCounters();
                WriteBossLog("[Bosses] verify name=%s found=1 class=%s",
                    Entry.Pending.BossName.c_str(), FoundClass.c_str());
                LivingWorldAddLine("verify name=" + Entry.Pending.BossName +
                    " found=1 class=" + FoundClass);
                if (GBotReportState.bActive)
                    SetBossReportStatus("spawning", false);
            }
            else
            {
                WriteBossLog("[Bosses] verify name=%s found=0 token=%s",
                    Entry.Pending.BossName.c_str(), Entry.Pending.PawnToken.c_str());
                LivingWorldAddLine("verify name=" + Entry.Pending.BossName + " found=0");
                if (Entry.BossIndex >= 0)
                    HandleBossFailure(Entry.BossIndex, "verify_failed", false);
                else
                {
                    GBossState.Failed++;
                    GBossState.LastFailureReason = "verify_failed";
                    GBossState.Streak++;
                    StoreBossCounters();
                    if (GBossState.Streak >= 5)
                        MarkBossUnavailable("streak_limit");
                }
            }
        }
    }

    void BossTickUnsafe()
    {
        if (!FConfiguration::bSpawnBosses.load(std::memory_order_acquire))
        {
            if (Bosses::GStatus.load(std::memory_order_acquire) !=
                static_cast<int>(Bosses::EStatus::Disabled))
            {
                ResetBossRuntimeState();
                Bosses::GStatus.store(static_cast<int>(Bosses::EStatus::Disabled),
                    std::memory_order_release);
                if (GBotReportState.bActive)
                    SetBossReportStatus("disabled", true);
            }
            return;
        }

        UWorld* World = UWorld::GetWorld();
        AFortGameMode* GameMode = World && World->AuthorityGameMode
            ? reinterpret_cast<AFortGameMode*>(World->AuthorityGameMode) : nullptr;
        AFortGameStateAthena* GameState = World
            ? reinterpret_cast<AFortGameStateAthena*>(World->GameState) : nullptr;
        if (GameMode && GameMode->HasGameState())
            GameState = GameMode->GameState;

        int Requested = FConfiguration::BossCount.load(std::memory_order_acquire);
        Requested = (std::max)(0, (std::min)(5, Requested));
        Bosses::GRequested.store(Requested, std::memory_order_release);

        if (!World || !GameMode || !GameState || Requested <= 0)
        {
            if (Bosses::GStatus.load(std::memory_order_acquire) !=
                static_cast<int>(Bosses::EStatus::Disabled))
            {
                ResetBossRuntimeState();
                Bosses::GStatus.store(static_cast<int>(Bosses::EStatus::Disabled),
                    std::memory_order_release);
                if (GBotReportState.bActive)
                    SetBossReportStatus("disabled", true);
            }
            return;
        }

        if (World != GBossState.World ||
            reinterpret_cast<UObject*>(GameState) != GBossState.GameState)
        {
            ResetBossRuntimeState();
            GBossState.World = World;
            GBossState.GameState = reinterpret_cast<UObject*>(GameState);
            GBossState.Requested = Requested;
            Bosses::GRequested.store(Requested, std::memory_order_release);
        }
        if (GBossState.Requested != Requested)
        {
            GBossState.Requested = Requested;
            Bosses::GRequested.store(Requested, std::memory_order_release);
        }

        if (!GameMode->HasbWorldIsReady() || !GameMode->bWorldIsReady)
            return;
        if (GameMode->HasMatchState() &&
            BotReportFName(GameMode->MatchState) == "WaitingToStart")
            return;

        RunBotSdkLayoutCheck();
        if (!GBossState.bDiscoveryDone)
            RunBossDiscovery(World, GameState, GameMode);
        if (GBossState.bUnavailable)
            return;

        const ULONGLONG Now = GetTickCount64();

        // Verify first so a found actor is counted before the final state.
        VerifyPendingBosses(World, Now);
        if (GBossState.bUnavailable)
            return;

        bool bAllAttempted = true;
        int NextAttempt = -1;
        for (int Index = 0; Index < GBossState.Requested; ++Index)
        {
            if ((GBossState.AttemptedMask & (1u << Index)) == 0)
            {
                bAllAttempted = false;
                if (NextAttempt < 0)
                    NextAttempt = Index;
            }
        }

        if (!bAllAttempted && NextAttempt >= 0 && Now >= GBossState.NextAttemptMs)
        {
            GBossState.AttemptedMask |= (1u << NextAttempt);
            GBossState.NextAttemptMs = Now + 1000;
            GBossState.NextIndex = NextAttempt + 1;
            AttemptBossSpawn(World, GameMode, GameState, NextAttempt, Now);
            if (GBossState.bUnavailable)
                return;
            bAllAttempted = true;
            for (int Index = 0; Index < GBossState.Requested; ++Index)
            {
                if ((GBossState.AttemptedMask & (1u << Index)) == 0)
                {
                    bAllAttempted = false;
                    break;
                }
            }
        }

        if (bAllAttempted && GBossState.PendingVerify.empty() && !GBossState.bUnavailable)
        {
            if (GBossState.Spawned > 0)
            {
                if (!GBossState.bDone)
                {
                    GBossState.bDone = true;
                    WriteBossLog("[Bosses] done spawned=%d requested=%d failed=%d",
                        GBossState.Spawned, GBossState.Requested, GBossState.Failed);
                    LivingWorldAddLine("done spawned=" + std::to_string(GBossState.Spawned) +
                        " requested=" + std::to_string(GBossState.Requested));
                }
                PublishBossStatus(Bosses::EStatus::Ok, true);
            }
            else
            {
                const std::string Reason = GBossState.LastFailureReason.empty()
                    ? std::string("spawn_failed") : GBossState.LastFailureReason;
                MarkBossUnavailable(Reason.c_str());
            }
            return;
        }

        if (!GBossState.bDone)
        {
            const int Status = Bosses::GStatus.load(std::memory_order_acquire);
            if (Status == static_cast<int>(Bosses::EStatus::Disabled) ||
                Status == static_cast<int>(Bosses::EStatus::Active) ||
                Status == static_cast<int>(Bosses::EStatus::Ok))
                PublishBossStatus(Bosses::EStatus::Spawning, false);
            else
                StoreBossCounters();
        }
    }

    void BossHandleException()
    {
        ResetBossRuntimeState();
        Bosses::GStatus.store(static_cast<int>(Bosses::EStatus::Unavailable),
            std::memory_order_release);
        Bosses::GStatusReason.store(static_cast<int>(Bosses::EReason::Exception),
            std::memory_order_release);
        static ULONGLONG LastExceptionLogMs = 0;
        const ULONGLONG Now = GetTickCount64();
        if (LastExceptionLogMs == 0 || Now >= LastExceptionLogMs + 10000)
        {
            LastExceptionLogMs = Now;
            WriteBossLog("[Bosses] unavailable reason=exception");
        }
        SetBossReportStatus("unavailable reason=exception", true);
    }
}

void Bosses::GameThreadTick() noexcept
{
    __try
    {
        BossTickUnsafe();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        BossHandleException();
    }
}
