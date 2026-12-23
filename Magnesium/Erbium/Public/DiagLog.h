#pragma once

#include "Configuration.h"
#include "../../../SDK/Engine.h"
#include "../../FortniteGame/Public/FortGameMode.h"
#include "../../FortniteGame/Public/FortGameStateAthena.h"
#include "../../FortniteGame/Public/FortPlayerControllerAthena.h"
#include "../../FortniteGame/Public/FortPlayerStateAthena.h"
#include "../../FortniteGame/Public/FortPlaylistAthena.h"
#include <Windows.h>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <mutex>
#include <string>

// Diagnostic file log next to Magnesium.dll.
// Only the verbose diagnostics below write to it, and only when bVerboseDiag is on.
namespace DiagLog
{
    inline constexpr unsigned long long MaxLogBytes = 20ull * 1024ull * 1024ull;

    inline std::atomic<unsigned long long> GSpawnedBots{ 0 };
    inline std::atomic<unsigned long long> GFailedBots{ 0 };
    inline std::atomic<long long> GNextDiagTick{ 0 };

    inline void NoteBotSpawned()
    {
        GSpawnedBots.fetch_add(1, std::memory_order_relaxed);
    }

    inline void NoteBotSpawnFailed()
    {
        GFailedBots.fetch_add(1, std::memory_order_relaxed);
    }

    inline std::wstring ModuleDirectory()
    {
        HMODULE Module = nullptr;
        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                    GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(reinterpret_cast<uintptr_t>(&ModuleDirectory)),
                &Module) ||
            !Module)
        {
            return L"";
        }

        wchar_t Buffer[MAX_PATH]{};
        const DWORD Length = GetModuleFileNameW(Module, Buffer, MAX_PATH);
        if (Length == 0 || Length >= MAX_PATH)
            return L"";

        std::wstring Path(Buffer, Length);
        const auto Separator = Path.find_last_of(L"\\/");
        if (Separator == std::wstring::npos)
            return L"";
        return Path.substr(0, Separator);
    }

    inline std::wstring LogWidePath()
    {
        static const std::wstring Directory = ModuleDirectory();
        if (Directory.empty())
            return L"Magnesium.log";
        return Directory + L"\\Magnesium.log";
    }

    inline void RotateIfNeeded(const std::wstring& Path)
    {
        std::error_code Error;
        const auto Size = std::filesystem::file_size(Path, Error);
        if (Error || Size < MaxLogBytes)
            return;

        const auto Separator = Path.find_last_of(L"\\/");
        const std::wstring Directory = Separator == std::wstring::npos
                ? std::wstring() : Path.substr(0, Separator + 1);
        const std::wstring FileName = Separator == std::wstring::npos
                ? Path : Path.substr(Separator + 1);
        const std::wstring BaseName = FileName.size() > 4
                ? FileName.substr(0, FileName.size() - 4) : FileName;

        SYSTEMTIME Time{};
        GetLocalTime(&Time);
        wchar_t Suffix[96]{};
        swprintf_s(Suffix, L"-backup-%04u.%02u.%02u-%02u.%02u.%02u",
            Time.wYear, Time.wMonth, Time.wDay,
            Time.wHour, Time.wMinute, Time.wSecond);

        std::wstring Backup = Directory + BaseName + Suffix + L".log";
        for (int Index = 1; GetFileAttributesW(Backup.c_str()) != INVALID_FILE_ATTRIBUTES &&
                Index < 100; ++Index)
        {
            Backup = Directory + BaseName + Suffix + L"-" + std::to_wstring(Index) + L".log";
        }

        MoveFileExW(Path.c_str(), Backup.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    inline void WriteLine(const char* Format, ...)
    {
        static std::mutex Mutex;
        std::lock_guard<std::mutex> Lock(Mutex);

        const std::wstring Path = LogWidePath();
        RotateIfNeeded(Path);

        char Message[1024]{};
        va_list Args;
        va_start(Args, Format);
        vsnprintf_s(Message, sizeof(Message), _TRUNCATE, Format, Args);
        va_end(Args);

        FILE* File = nullptr;
        if (_wfopen_s(&File, Path.c_str(), L"ab") != 0 || !File)
            return;

        SYSTEMTIME Time{};
        GetLocalTime(&Time);
        fprintf(File, "[%04u-%02u-%02u %02u:%02u:%02u] %s\n",
            Time.wYear, Time.wMonth, Time.wDay,
            Time.wHour, Time.wMinute, Time.wSecond, Message);
        fflush(File);
        fclose(File);
    }

    inline int ResolveMaxPlayers(AFortGameMode* GameMode, AFortGameStateAthena* GameState)
    {
        if (GameMode && GameMode->HasGameSession() && GameMode->GameSession &&
            GameMode->GameSession->HasMaxPlayers())
        {
            const int Max = GameMode->GameSession->MaxPlayers;
            if (Max > 0 && Max <= 255)
                return Max;
        }

        if (GameState)
        {
            const auto Playlist = AFortGameMode::GetActivePlaylist(GameState);
            if (Playlist && Playlist->HasMaxPlayers() && Playlist->MaxPlayers > 0 &&
                Playlist->MaxPlayers <= 255)
            {
                return Playlist->MaxPlayers;
            }
        }

        return 0;
    }

    inline void TickGameThread()
    {
        if (!FConfiguration::bVerboseDiag.load(std::memory_order_acquire))
        {
            GNextDiagTick.store(0, std::memory_order_relaxed);
            return;
        }

        const auto Now = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        long long Next = GNextDiagTick.load(std::memory_order_relaxed);
        if (Next == 0)
        {
            GNextDiagTick.store(Now + 10000, std::memory_order_relaxed);
            return;
        }
        if (Now < Next)
            return;
        if (!GNextDiagTick.compare_exchange_strong(Next, Now + 10000,
                std::memory_order_relaxed))
        {
            return;
        }

        UWorld* World = UWorld::GetWorld();
        if (!World)
            return;

        AFortGameMode* GameMode = World->AuthorityGameMode
                ? (AFortGameMode*)World->AuthorityGameMode : nullptr;
        AFortGameStateAthena* GameState = (AFortGameStateAthena*)World->GameState;
        if (GameMode && GameMode->GameState)
            GameState = GameMode->GameState;

        int Players = 0;
        if (GameState)
        {
            for (AFortPlayerStateAthena* PlayerState : GameState->PlayerArray)
            {
                if (PlayerState && !PlayerState->bIsABot)
                    ++Players;
            }
        }

        int AliveBots = 0;
        if (GameMode)
        {
            for (AActor* Actor : GameMode->AlivePlayers)
            {
                auto* Controller = (AFortPlayerControllerAthena*)Actor;
                if (!Controller || !Controller->PlayerState)
                    continue;
                auto* PlayerState = Controller->PlayerState->Cast<AFortPlayerStateAthena>();
                if (PlayerState && PlayerState->bIsABot)
                    ++AliveBots;
            }
        }

        const int MaxPlayers = ResolveMaxPlayers(GameMode, GameState);
        const unsigned long long Spawned = GSpawnedBots.load(std::memory_order_relaxed);
        const unsigned long long Failed = GFailedBots.load(std::memory_order_relaxed);

        WriteLine("[Diag][PlayerCount] players=%d bots=%d max=%d",
            Players, AliveBots, MaxPlayers);
        WriteLine("[Diag][Bots] alive=%d spawned=%llu failed=%llu",
            AliveBots, Spawned, Failed);

        std::string Level = "unknown";
        const auto WorldName = World->Name.ToString();
        if (WorldName.c_str() && WorldName.c_str()[0])
            Level = WorldName.c_str();
        for (char& Character : Level)
        {
            if (Character == ' ' || Character == '\t')
                Character = '_';
        }

        int ActorCount = 0;
        TArray<AActor*> Actors = UGameplayStatics::GetAllActorsOfClass(
            World, AActor::StaticClass());
        ActorCount = Actors.Num();
        const int Phase = GameState ? static_cast<int>(GameState->GamePhase) : -1;

        WriteLine("[Diag][World] level=%s phase=%d actors=%d",
            Level.c_str(), Phase, ActorCount);
    }
}
