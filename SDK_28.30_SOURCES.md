# Fortnite 28.30 (Chapter 5 Season 1) – Quellen für Bot-/Boss-SDK-Daten

Stand: R13, 2026-12-23. Ziel-Build: `++Fortnite+Release-28.30-CL-31511038`
(Windows, UE 5.5, Release 2024-02-22).

Diese Datei dokumentiert öffentliche Quellen für die in R12/R13 gesuchten
Signaturen und Offsets. Vertrauensgrad:

- **belegt**: Quelle nennt den Build 28.30 / CL 31511038 und enthält die Angabe direkt.
- **wahrscheinlich**: Quelle passt zeitlich oder inhaltlich, nennt aber 28.30 nicht.
- **unbestätigt**: nur Vermutung, andere Version oder keine Quelle gefunden.

## Primärquelle (belegt)

- **Fundstelle**: GitHub `LuluProGameHacker1337/Fortnite-SDK`,
  Datei `Fortnite-Release-28.30.zip`, Commit
  `afa0e8f94633284e1f4a3f2a4be52d3880d6a413` (2024-02-25), Blob-SHA
  `bbec42e67ac8a094541bc53b5b846cd1ffd86b29`.
  https://github.com/LuluProGameHacker1337/Fortnite-SDK
- **Inhalt**: Dumper-7-SDK-Dump (Header in `dump/`, Dateizeitstempel
  2024-02-22 07:46, passend zum 28.30-Release). Enthält Klassen mit
  Feld-Offsets, Funktionssignaturen und Funktions-RVAs.
- **Build-Bestätigung**: Build-Archive führen `28.30-CL-31511038` als
  Chapter-5-Season-1-Release vom 2024-02-22 (z. B. FortForge, Aorux01/all-fortnite-builds).

### 0. `UAthenaAIServicePlayerBots::SpawnAI` (R13, erster Spawn-Pfad)

- **Status 28.30: belegt.**
- `FortniteAI_classes.h`, Zeile 6063–6217:
  `struct UAthenaAIServicePlayerBots : UAthenaAIService`, Größe `0x12f0`,
  geerbt `0x78`.
- Exakte Signatur (Zeile 6205):
  `APawn* SpawnAI(FVector& InSpawnLocation, FRotator& InSpawnRotation,
  UFortAthenaAISpawnerDataComponentList* AISpawnerComponentList)`
  Flags: `Final|RequiredAPI|Native|Public|HasOutParms|HasDefaults|BlueprintCallable`,
  RVA `@ game+0x9da1c68`.
- **Parameter in Reihenfolge und Größe**:
  1. `InSpawnLocation` – `FVector&` – `0x18` Bytes (`HasOutParms`)
  2. `InSpawnRotation` – `FRotator&` – `0x18` Bytes (`HasOutParms`)
  3. `AISpawnerComponentList` – `UFortAthenaAISpawnerDataComponentList*` – `8` Bytes
  - Rückgabe: `APawn*` – `8` Bytes.
- **Service-Objekt**: `UAthenaAIServicePlayerBots`.
  Belegte Fundwege aus demselben Dump:
  1. `UWorld::AISystem` (`0x160`) → `UFortAISystem::AIServiceManager` (`0x210`,
     `FortniteAI_classes.h` Zeile 990) → `UAthenaAIServiceManager::AIServices`
     (`TArray<UAthenaAIService*>`, `0x50`, Zeilen 6282–6285) → Eintrag mit
     Klasse `UAthenaAIServicePlayerBots`.
  2. Statische Funktion `UAthenaAIBlueprintLibrary::GetAIServicePlayerBots(
     UObject* WorldContextObject) -> UAthenaAIServicePlayerBots*`
     (`FortniteAI_classes.h` Zeile 3275).
  3. `AFortAthenaAIBotController::CachedAIServicePlayerBots` (`0x890`,
     `FortniteAI_classes.h` Zeile 1815) an einem vorhandenen Bot-Controller.
- **Umsetzung R13**: `SpawnAI` ist Pfad 1. Der Parameter-Buffer prüft exakt die
  drei Namen und Größen sowie die Rückgabe (8 Bytes). Jede Abweichung führt
  ohne Aufruf zu `[Bots] path=spawnai failed reason=layout_mismatch`; die
  Report-Zeile enthält zusätzlich `sig=`, `buffer=` und `result=`. Ist der
  Dienst über keinen der Wege
  erreichbar, wird `[Bots] spawnai unavailable reason=service_not_found`
  geloggt. Der Pfad `UFortServerBotManagerAthena::SpawnBot` entfällt als
  Wrapper-Pfad; `RequestSpawn` bleibt Pfad 2, Reflection Pfad 3.

### 1. `UFortServerBotManagerAthena::SpawnBot`

- **Status 28.30: unbestätigt.**
- Die Klasse `UFortServerBotManagerAthena` kommt im 28.30-Dump **nicht vor**;
  auch keine Funktion `SpawnBot` in `FortniteGame_classes.h` oder
  `FortniteAI_classes.h`. `FortCheatManager::SpawnBot(FString BotArchetype)`
  ist nur ein Cheat-Befehl, nicht der Bot-Manager.
- Im 28.30-Dump enthalten ist stattdessen `UAthenaAIServicePlayerBots`
  (`FortniteAI_classes.h`, Größe `0x12f0`) mit `PlayerBots` (`0xcf8`),
  `NonAthenaParticipantBots` (`0xd08`), `DefaultAISpawnerDataComponentList`
  (`0x110`) und der Funktion
  `APawn* SpawnAI(FVector& InSpawnLocation, FRotator& InSpawnRotation,
  UFortAthenaAISpawnerDataComponentList* AISpawnerComponentList)`
  (Zeile 6205). Das ist ein belegter 28.30-Einstiegspunkt, wurde in R12 aber
  nicht als neues Spawn-Verhalten verdrahtet.
- **Nicht 28.30-belegt**: Die 4-Parameter-Form
  `AFortPlayerPawnAthena* SpawnBot(UFortServerBotManagerAthena*, FVector,
  FRotator, UFortAthenaAIBotCustomizationData*)` stammt aus einer
  10.40-Rekonstruktion (`PongooDev/Spectra-10.40/10.40/ServerBotManager.h`).
  Sie ist nur **wahrscheinlich** für ältere Builds, nicht für 28.30.
- **Folge**: Der bisherige generische Laufzeit-Parameter-Buffer für `SpawnBot`
  bleibt unverändert; die Layout-Regeln für `UFortServerBotManagerAthena`
  bleiben bei `ExpectedOffset = 0` (Laufzeitprüfung).

### 2. `UAthenaAISpawner::RequestSpawn`

- **Status 28.30: belegt.**
- `FortniteAI_classes.h`, Zeile 6318 ff.:
  `class UAthenaAISpawner : UAISubsystem`, Größe `0x108`.
- Signatur (Zeile 6324):
  `int32_t RequestSpawn(UFortAthenaAISpawnerDataComponentList* AISpawnerComponentList,
  FTransform& SpawnTransform, bool bUrgentRequest)`
  Flags: `Final|RequiredAPI|Native|Public|HasOutParms|HasDefaults|BlueprintCallable`.
- **Parameter**: `AISpawnerComponentList` (Pointer, 8 Bytes),
  `SpawnTransform` (`FTransform`, 0x60 Bytes), `bUrgentRequest` (`bool`, 1 Byte);
  Rückgabe `int32`.
- **Kein** Parameter `ForcedRequestID` in 28.30. Die 4-Parameter-Form aus dem
  undatierten Paste `https://api.pastes.dev/5439Psuc8b` ist damit für 28.30
  widerlegt (Quelle **unbestätigt**).
- **Umsetzung**: Der Parameter-Buffer prüft für `RequestSpawn` jetzt exakt
  diese Namen und Größen und lehnt jedes andere Layout mit
  `requestspawn_unexpected_param:*` / `requestspawn_bad_param:*` ab.

### 3. `UAthenaAISpawnerDataComponentList`

- **Status 28.30: belegt.**
- `FortniteAI_classes.h`, Zeilen 4848–4861:
  `struct UFortAthenaAISpawnerDataComponentList : UObject`, Größe `0x88`,
  geerbt `0x28`, dazwischen `pad_28[0x60]` – **keine reflektierten Felder**.
- Funktionen u. a. `OverrideComponentClass`, `OverrideComponent`,
  `GetSpawnTransform`, `GetOrCreateComponentClassForModification`, `GetList`,
  `GetDefaultPawn`, `GetComponentClassForModification`.
- Erzeugung in 28.30 über `UFortAthenaAISpawnerData::CreateComponentListFromClass(
  UFortAthenaAISpawnerData* AISpawnerDataClass, UObject* OuterObject)`
  (`FortniteAI_classes.h`, Zeile 344) bzw. `CreateComponentList(UObject* OuterObject)`
  (Zeile 345).
- **Folge**: Die Liste ist ein opakes UObject; der bisherige Wrapper-Pfad über
  `CreateComponentListFromClass` bleibt passend.

### 4. `UFortAthenaLivingWorldManager`

- **Status 28.30: belegt.**
- `LagerRuntime_classes.h`, Zeilen 171–245:
  `struct UFortAthenaLivingWorldManager : UGameStateComponent`, Größe `0xcb0`,
  geerbt `0xa0`.
- Ausgewählte Felder: `DefaultLagerConfig` `0xa8`, `LagerConfigOverrides` `0xc8`,
  `LagerEnabled` `0xd8`, `CachedWorld` `0x3c0`, `CachedConfig` `0x3c8`,
  `RunningEncounterInstances` `0x3d0`, `PlayerTracker` `0x5a0`,
  `Preloader` `0x660`, `EQSHelper` `0xc40`.
- Funktionen in der Nähe von `OnActorSpawned`:
  - `void OnActorSpawned(AActor* Actor, int32_t RequestID)` (Zeile 222, privat)
  - `void OnSpawnedActorDestroy(AActor* DestroyedActor)` (Zeile 215, privat)
  - `static UFortAthenaLivingWorldManager* GetLivingWorldManager(UObject* WorldContextObject)`
    (Zeile 245)
  - `bool TrySpawnEvent(FDataTableRowHandle EventEntry, FTransform SpawnLocation,
    FDelegate& OnRequestFinished, int32_t& RequestID)` (Zeile 207)
  - `bool TrySpawnEventWithPreDespawn(...)` (Zeile 206)
  - `UFortAthenaLivingWorldEncounterInstance* StartEncounter(...)` (Zeile 205)
- **Abweichung**: Der undatierte Paste `5439Psuc8b` nennt Größe `0xAF0` und
  `OnActorSpawned` mit `Parms: 0xC`; für 28.30 gilt `0xcb0`. Paste bleibt
  **unbestätigt**.

### 5. Offsets in `AFortPlayerStateAthena`

- **Status 28.30: belegt** (Dump `FortniteGame_classes.h` / `Engine_classes.h`).
- `AFortPlayerStateAthena` (`FortniteGame_classes.h`, Zeile 24798):
  - `TeamIndex`: `0x10f1`, Größe `0x1`
  - `SquadId`: `0x125c`, Größe `0x1`
- Geerbt von `APlayerState` (`Engine_classes.h`, Zeilen 16149/16164):
  - `PlayerNamePrivate`: `0x328`, `FString`, Größe `0x10`
  - `bIsABot`: `0x29a`, Bitfeld/Byte, Größe `0x1`
- Weitere in R12 übernommene 28.30-Offsets der Layout-Prüfung:
  - `UWorld::AISystem` `0x160`
  - `UFortAISystem::AISpawner` `0x208`
  - `UAthenaAISystem::PerceptionManager` `0x218`,
    `AIPopulationTracker` `0x228`
  - `AFortAthenaAIBotController::OnTeamSetDelegate` `0x408`,
    `bIsAnAthenaGameParticipant` `0x591`,
    `PlayerBotPawn` `0x888`, `CachedAIServicePlayerBots` `0x890`,
    geerbt `PlayerState` `0x298`, `Pawn` `0x2d0`
- **Nicht im 28.30-Dump**: `UAthenaAISystem::PlayerBotManager`,
  `AFortAthenaAIBotController::CachedBotManager` und alle Felder von
  `UFortServerBotManagerAthena`. Diese Regeln bleiben bei `0` (Laufzeitprüfung).
- **R13-Korrektur**: `UAthenaAISystem::PlayerBotManager` ist im 28.30-Dump
  nicht vorhanden und daher jetzt optional. Der 28.30-Dump führt stattdessen
  `UFortAISystem::AIServiceManager` (`0x210`); die Regeln für
  `AIServiceManager` (`0x210`), `UAthenaAIServiceManager::AIServices` (`0x50`)
  und `UAthenaAIServicePlayerBots` (`DefaultAISpawnerDataComponentList`
  `0x110`, `PlayerBots` `0xcf8`, `NonAthenaParticipantBots` `0xd08`) sind in
  die Layout-Prüfung aufgenommen.

### 6. Boss-Klassenpfade `BP_AIBSD_PaprikaBoss_*_C`

- **Status 28.30: unbestätigt.**
- Der 28.30-SDK-Dump enthält nur native Klassen; Blueprint-Klassen wie
  `BP_AIBSD_PaprikaBoss_*_C` sind nicht enthalten. Eine öffentliche 28.30-Quelle
  mit diesen Pfaden wurde nicht gefunden.
- Die Pfade bleiben Laufzeit-Discovery; keine erwarteten Werte/Class-Paths
  wurden fest verdrahtet.

## Weitere geprüfte Quellen

| Quelle | Fundstelle | Stand | Vertrauensgrad |
| --- | --- | --- | --- |
| LuluProGameHacker1337/Fortnite-SDK | https://github.com/LuluProGameHacker1337/Fortnite-SDK (Commit `afa0e8f`, `Fortnite-Release-28.30.zip`) | Dump 2024-02-22, Commit 2024-02-25 | belegt für 28.30 |
| OverhaxTeam latest-fortnite-offsets | https://raw.githubusercontent.com/OverhaxTeam/latest-fortnite-offsets/main/Offsets.txt | letzter Commit 2024-02-13; Build nicht genannt | wahrscheinlich (28.20-Fenster); Werte für `TeamIndex`/`SquadId`/`PlayerNamePrivate` stimmen mit 28.30-Dump überein, daher nicht als eigener Beleg nötig |
| Undatierter Paste | https://api.pastes.dev/5439Psuc8b | kein Build/Datum | unbestätigt; `RequestSpawn` mit `ForcedRequestID` und LW-Manager `0xAF0` für 28.30 widerlegt |
| Spectra-10.40 ServerBotManager | https://raw.githubusercontent.com/PongooDev/Spectra-10.40/main/10.40/ServerBotManager.h | 10.40 | unbestätigt für 28.30; nur ältere Rekonstruktion |
| Fortnite-Mapping-Storage | https://github.com/NotJeppy/Fortnite-Mapping-Storage, `++Fortnite+Release-28.30-CL-31511038-Windows_zs.usmap` | 28.30-Mapping | belegt als Namens-/Typ-Mapping; enthält keine Feld-Offsets/Funktionsparameter |
| Build-Archive | https://fortforge.co.uk/builds/48d3ac1b-baae-49f0-9353-1264114de009, https://github.com/Aorux01/all-fortnite-builds | 28.30 | belegt für Build-ID/Releasedatum |

## Fazit

- **Belegt für 28.30**: `UAthenaAIServicePlayerBots::SpawnAI` (3 Parameter,
  Rückgabe `APawn*`), Service-Fundwege über `UFortAISystem::AIServiceManager`
  (`0x210`) / `AIServices` (`0x50`), `AthenaAIBlueprintLibrary::GetAIServicePlayerBots`
  und `CachedAIServicePlayerBots` (`0x890`), `UAthenaAISpawner::RequestSpawn`
  (3 Parameter),
  `UAthenaAISpawnerDataComponentList` (Größe `0x88`, keine Felder),
  `UFortAthenaLivingWorldManager` (Größe `0xcb0`, `OnActorSpawned`, Spawn-API),
  Offsets `TeamIndex 0x10F1`, `SquadId 0x125C`, `PlayerNamePrivate 0x328`,
  `bIsABot 0x29A` sowie weitere Layout-Felder.
- **Weiter offen**: Laufzeitverhalten von `SpawnAI` im 28.30-Spiel (ob der
  Dienst im Match tatsächlich existiert und der Aufruf einen Bot erzeugt),
  `UFortServerBotManagerAthena::SpawnBot` (Klasse fehlt im 28.30-Dump),
  `UAthenaAISystem::PlayerBotManager` (im Dump nicht vorhanden) und die
  Boss-Pfade `BP_AIBSD_PaprikaBoss_*_C`.
- Für diese offenen Punkte bleibt JunJuns `Magnesium_BotSDK.txt` der belastbare
  Weg; die Laufzeitprüfung validiert weiterhin, statt zu raten.
- Kein Spieltest möglich; Build-Prüfung über den Workflow.
