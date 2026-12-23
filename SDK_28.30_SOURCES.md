# Fortnite 28.30 (Chapter 5 Season 1) – Quellen für Bot-/Boss-SDK-Daten

Stand: R17, 2026-12-23. Ziel-Build: `++Fortnite+Release-28.30-CL-31511038`
(Windows, UE 5.5, Release 2024-02-22).

Diese Datei dokumentiert öffentliche Quellen für die in R12–R17 gesuchten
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

### 0b. `UFortAthenaAISpawnerDataComponentList` / `UFortAthenaAISpawnerData` (R14)

Alles aus demselben 28.30-Dump (`FortniteAI_classes.h` bzw. `FortniteGame_classes.h`).

#### `UFortAthenaAISpawnerData` (Basis)

- `FortniteGame_classes.h` Zeile 16923: `UFortAthenaSpawnerDataBase : UObject`,
  Größe `0x48`, geerbt `0x28`, Feld `DescriptorTag` `0x28` (`0x20`).
- `FortniteAI_classes.h` Zeilen 300–346:
  `UFortAthenaAISpawnerData : UFortAthenaSpawnerDataBase`, Größe `0x118`,
  geerbt `0x48`.
- Felder: `ClassComponentList` `0x48` (`TArray<UFortAthenaAISpawnerDataComponent*>`),
  `InventoryComponent` `0x58`, `SpawnParamsComponent` `0x60`,
  `BehaviorComponent` `0x68`, `AffiliationComponent` `0x70`,
  `LODComponent` `0x78`, `DebugComponent` `0x80`, `AnalyticComponent` `0x88`,
  `GameplayComponent` `0x90`, `ConversationComponent` `0x98`,
  `VoiceComponent` `0xa0`, `CosmeticComponent` `0xa8`,
  `ChanceEncounterComponent` `0xb0`, `OptimizationComponent` `0xb8`,
  `GameplayAbilityComponent` `0xc0`, `PerceptionComponent` `0xc8`,
  `SmartObjectComponent` `0xd0`, `GroupComponent` `0xd8`,
  `ScriptComponent` `0xe0`, `TokenComponent` `0xe8`,
  `SpawnIntervalOverride` `0xf0` (`0x28`).
- Belegte Konstruktionsfunktionen:
  - `static UFortAthenaAISpawnerDataComponentList* CreateComponentListFromClass(
    UFortAthenaAISpawnerData* AISpawnerDataClass, UObject* OuterObject)`
    (Zeile 344; Flags `Final|RequiredAPI|Native|Static|Public|BlueprintCallable`;
    RVA `@ game+0x9d281c8`). Beide Parameter sind je `8` Bytes, Rückgabe `8` Bytes.
  - `UFortAthenaAISpawnerDataComponentList* CreateComponentList(UObject* OuterObject)`
    (Zeile 345; Flags `Final|RequiredAPI|Native|Public|BlueprintCallable|BlueprintPure|Const`;
    RVA `@ game+0x9d28138`). Parameter `8` Bytes, Rückgabe `8` Bytes.
- Ableitungen im Dump:
  - `UFortAthenaAIBotSpawnerData : UFortAthenaAISpawnerData`, Größe `0x140`
    (Zeilen 348–364), zusätzlich `SkillSetComponent` `0x118`,
    `ConstructionComponent` `0x120`, `VehicleComponent` `0x128`,
    `CoverComponent` `0x130`, `PerksComponent` `0x138`.
  - `UFortAthenaNPCSpawnerData : UFortAthenaAIBotSpawnerData`, Größe `0x140`
    (Zeilen 365–368), keine eigenen Felder.
  - `UFortAthenaPlayerBotSpawnerData : UFortAthenaAIBotSpawnerData`, Größe `0x140`
    (Zeilen 369–372), keine eigenen Felder. **Bevorzugte Data-Klasse für `SpawnAI`.**

#### `UFortAthenaAISpawnerDataComponentList`

- `FortniteAI_classes.h` Zeilen 4848–4861:
  `UFortAthenaAISpawnerDataComponentList : UObject`, Größe `0x88`, geerbt `0x28`,
  `pad_28[0x60]` – keine reflektierten Felder.
- Funktionen:
  - `OverrideComponentClass(UFortAthenaAISpawnerDataComponent* NewComponentSubClass)`
    → `UFortAthenaAISpawnerDataComponentList*` (Zeile 4853; Parameter `8` Bytes,
    Rückgabe `8` Bytes; RVA `@ game+0x9d28b94`).
  - `OverrideComponent(UFortAthenaAISpawnerDataComponent* NewComponent)`
    → `UFortAthenaAISpawnerDataComponentList*` (Zeile 4854; `8`/`8` Bytes;
    RVA `@ game+0x9d28b04`).
  - `GetSpawnTransform() -> FTransform` (Zeile 4855).
  - `GetOrCreateComponentClassForModification(UObject* ComponentOuter,
    UFortAthenaAISpawnerDataComponent* ClassToClone) -> UFortAthenaAISpawnerDataComponent*`
    (Zeile 4856; `8`/`8`/`8` Bytes).
  - `GetList() -> TArray<UFortAthenaAISpawnerDataComponent*>` (Zeile 4857).
  - `GetDefaultPawn() -> APawn*` (Zeile 4858).
  - `GetComponentClassForModification(UFortAthenaAISpawnerDataComponent* ClassToGet)
    -> UFortAthenaAISpawnerDataComponent*` (Zeile 4859; `8`/`8` Bytes).
- **Kein `AddComponent` an dieser Klasse im Dump.** Die Engine-Funktion
  `Engine.Actor.AddComponent` ist unabhängig und gehört nicht hierzu. R14 nutzt
  daher `CreateComponentListFromClass` und danach `OverrideComponentClass`.

#### Belegte Komponentenklassen für die Teile

- **Skin/Kosmetik**: `UFortAthenaAISpawnerDataComponent_CosmeticLoadout`
  (Zeilen 5645–5657), Größe `0x1f0`, geerbt `0x48`;
  Basis `UFortAthenaAISpawnerDataComponent_AIBotCosmeticBase` (Zeilen 5184–5197,
  Größe `0x48`) mit `CosmeticOverrideList` `0x30`, `RetargetingDefinition` `0x40`,
  `GetLoadout`, `GetAllLoadouts`, `AddCosmeticOverrideItemDef`.
  `CosmeticLoadout` hat `CosmeticLoadout` `0x48` (`0x170`), `WeightedLoadouts`
  `0x1b8`, `CustomCharacterParts` `0x1c8`, `bCanShowDefaultSkin` `0x1d8`,
  `FallbackTag` `0x1dc`, `AnimBPOverride` `0x1e0`, `AnimBPOverridePriority` `0x1e8`.
  Alternativ existiert `UFortAthenaAISpawnerDataComponent_CosmeticLibrary`
  (Zeilen 5630–5643).
- **Team**: `UFortAthenaAISpawnerDataComponent_AIBotAffiliation`
  (Zeilen 4982–5009), Größe `0x2e8`, geerbt `0xe8`. Basis
  `UFortAthenaAISpawnerDataComponent_AffiliationBase` (Zeilen 4877–4905) mit
  `OverrideTeamIndex` `0xe4`, `SetOverrideTeamIndex(int32_t)` (Zeile 4884),
  `GetTeamID(int32_t& OutTeamId)` (Zeile 4898). `AIBotAffiliation` ergänzt
  `GetSquadID(int32_t& OutSquadId)` (Zeile 5008) und `NameSettingsAfterReveal` `0x258`.
- **Name**: `UFortAthenaAISpawnerDataComponent_AIBotGameplay` (Zeilen 5355–5419),
  Größe `0x8e8`, geerbt `0x340`; `NameSettings` `0x340`
  (`UFortBotNameSettings*`), `SkillLevelOverride` `0x580`;
  `SetNameSettings(EBotNamingMode InNamingMode, FString InName,
  bool bInAddPlayerIDSuffix)` (Zeile 5414).
  `UFortBotNameSettings` (Zeilen 391–397), Größe `0x50`: `NamingMode` `0x28`,
  `OverrideName` `0x30`, `bAddPlayerIDSuffix` `0x48`.
- **Loadout/Waffen**: `UFortAthenaAISpawnerDataComponent_InventoryBase`
  (Zeilen 5473–5493), Größe `0xd8`, geerbt `0x30`; `Items` `0x30`
  (`TArray<FItemAndCount>`), `LootInfo` `0xc0`, Flags `0xd0`–`0xd4`;
  `SetInventoryItems` (Zeile 5490), `SetAddStartingItemsToInventory` (5491),
  `GetInventoryItems` (5492), `GetAddStartingItemsToInventory` (5493).
  `UFortAthenaAISpawnerDataComponent_AIBotInventory` (Zeilen 5496–5508), Größe
  `0xf8`: `EditorOnlyItems` `0xe0`, `bGrantPickAxe` `0xf0`,
  `SetGrantPickAxe`/`GetGrantPickAxe`. `UFortAthenaAISpawnerDataComponent_RandomInventory`
  (Zeilen 5707–5712), Größe `0x108`, geerbt `0xf8`, Feld `Loadouts` `0xf8`
  (`TArray<FWeightedAIInventoryLoadout>`). `RandomInventory` erbt `Items` und
  `bGrantPickAxe`; deckt damit Loadout und Waffen in einer Komponente ab.
- **Skill-Level**: `UFortAthenaAISpawnerDataComponent_AIBotSkillset`
  (Zeilen 5543–5574), Größe `0x120`, geerbt `0x30`; `Skill` `0xf0`
  (`FScalableFloat`), `bUseMatchMMRToOverrideSkillLevel` `0xc8`,
  `SkillOverride` `0x118`, `SetSkill(float)` (Zeile 5573).
  `UFortAthenaAISpawnerDataComponent_PlayerBotSkillset` (Zeilen 5576–5580),
  Größe `0x128`, geerbt `0x120`, zusätzlich `WarmUpSkillSet` `0x120`.

#### Nicht im Dump vorhanden

- Kein `AddComponent` an `UFortAthenaAISpawnerDataComponentList` (nur
  `OverrideComponentClass`/`OverrideComponent`/`GetOrCreateComponentClassForModification`).
- Keine eigenen PlayerBot-Komponentenklassen für Skin, Loadout, Waffen oder Name;
  dafür werden die gemeinsamen `AIBot*`-Komponenten genutzt.
- `UFortAthenaPlayerBotSpawnerData` hat keine eigenen Felder; Blueprint-Unterklassen
  sind im nativen Dump nicht enthalten. Keine Klassenpfade erfunden.

#### Umsetzung R14

- Data-Klasse in Reihenfolge: `FortAthenaPlayerBotSpawnerData` →
  `FortAthenaAIBotSpawnerData` → `FortAthenaAISpawnerData` (jeweils CDO).
- `CreateComponentListFromClass` wird zuerst genutzt und streng geprüft:
  Params `AISpawnerDataClass` (`8`), `OuterObject` (`8`), Rückgabe `ReturnValue`
  (`8`). Jede Abweichung führt ohne Aufruf zu
  `[Bots] spawnailist failed fn=CreateComponentListFromClass reason=layout_mismatch`.
- Fallback ist `CreateComponentList(OuterObject)` mit eigenem strengen Buffer.
- Danach `OverrideComponentClass(NewComponentSubClass)` streng geprüft (`8` Bytes,
  Rückgabe `8` Bytes); je Teil `skin_cosmetic`, `team`, `name`, `loadout`,
  `weapons` (über `RandomInventory` geerbt), `skill`.
- Ergebnis steht in `Magnesium_BotSDK.txt` unter `[spawnailist]` mit
  `data_class=`, `create_fn=`, `part=... result=...`, `missing=` und `not_in_dump=`.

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

### 4b. R16: `UFortAthenaLivingWorldManager` – exakte Signaturen und Event-Identität

Alles aus `LagerRuntime_classes.h` / `LagerRuntime_struct.h` / `Engine_struct.h`
im 28.30-Dump (`Fortnite-Release-28.30.zip`, `afa0e8f`).

#### Exakte Signaturen

- `UFortAthenaLivingWorldManager : UGameStateComponent`, Größe `0xcb0`,
  geerbt `0xa0` (`LagerRuntime_classes.h` Zeile 170).
- `static UFortAthenaLivingWorldManager* GetLivingWorldManager(
  UObject* WorldContextObject)` (Zeile 245;
  Flags `Final|RequiredAPI|BlueprintAuthorityOnly|Native|Static|Public|BlueprintCallable|BlueprintPure`;
  RVA `@ game+0xac8f0b8`).
  Parameter `WorldContextObject` = `8` Bytes, Rückgabe `8` Bytes.
- `bool TrySpawnEvent(FDataTableRowHandle EventEntry, FTransform SpawnLocation,
  FDelegate& OnRequestFinished, int32_t& RequestID)` (Zeile 205;
  Flags `Final|BlueprintAuthorityOnly|Native|Public|HasOutParms|HasDefaults|BlueprintCallable`;
  RVA `@ game+0xac93738`).
  - `EventEntry`: `FDataTableRowHandle`, Größe `0x10` (`Engine_struct.h` Zeile 5946:
    `UDataTable* DataTable` `0x00`, `FName RowName` `0x08`, Padding `0x0c`).
  - `SpawnLocation`: `FTransform`, Größe `0x60` (`CoreUObject_struct.h` Zeile 1198).
  - `OnRequestFinished`: `FDelegate&`, Referenz/Out-Parameter; `FDelegate` erscheint
    in `Engine_struct.h` mit Größe `0x0c` (z. B. `FTimelineEventEntry`), als
    Referenz-Parameter im Buffer mit Pointer-/Struct-Größe.
  - `RequestID`: `int32&`, `4` Bytes, Referenz/Out-Parameter.
  - Rückgabe: `bool`, `1` Byte, `ReturnValue`.
  - Alle vier Parameter sind `HasOutParms`; `TrySpawnEvent` wird in R16 nicht
    aufgerufen, weil kein Boss-Event belegt ist. Der Buffer-Check ist streng
    vorbereitet (`ValidateTrySpawnEventLayout`).
- `void OnActorSpawned(AActor* Actor, int32_t RequestID)` (Zeile 222;
  Flags `Final|Native|Private`; RVA `@ game+0xac90284`).
  Parameter `8` + `4` Bytes, keine Rückgabe.
- Weitere belegte Manager-Funktionen:
  `TrySpawnEventWithPreDespawn(...)` (Zeile 204, RVA `game+0xac93b00`),
  `QueryEventBudget(FDataTableRowHandle, AActor*)` (Zeile 211),
  `CancelSpawnRequest(int32_t)` (Zeile 244),
  `RequestEventGeneration()` (Zeile 208).
  Felder: `DefaultLagerConfig` `0xa8`, `LagerConfigOverrides` `0xc8`,
  `LagerEnabled` `0xd8`, `CachedConfig` `0x3c8`,
  `RunningEncounterInstances` `0x3d0`.

#### Wie ein Event identifiziert wird

- Belegt ist die Event-Zeile als `FFortAthenaLivingWorldEvent : FTableRowBase`
  (`LagerRuntime_struct.h` Zeilen 273–314, Größe `0x1b0`). Der Schlüssel ist
  `FDataTableRowHandle` aus `UDataTable*` + `FName RowName`.
- Die Zeile verweist über `TSoftObjectPtr<UFortAthenaLivingWorldEventData>
  EventData` (`0x08`) bzw. `EventDatas` (`0x28`) auf
  `UFortAthenaLivingWorldEventData : UDataAsset` (`LagerRuntime_classes.h`
  Zeilen 151–168, Größe `0x150`).
- `UFortAthenaLivingWorldEventData` enthält `ProviderFiltersTagQuery` `0x68`,
  `PointProviderSelector` `0xc0`, `SpawnerDataSelector` `0xd0`,
  `SpawnActions` `0xe0`, `ActorDescriptions` `0x140` und
  `MinActorCountToSpawn`/`MaxActorCountToSpawn`.
- **Kein Boss-Event belegbar**: Der Dump enthält weder DataTable-Assets noch
  RowNames wie Boss-/Paprika-Zeilen noch einen Boss-Tag. Eine Event-Identität
  ist nur als `FDataTableRowHandle` (DataTable + RowName) möglich; beides ist
  für Bosse im Dump nicht enthalten.

#### Boss-Klassen-Suche im Dump

- `Paprika`, `AIBSD`, `BengalBasher`, `CeremonialGuard`, `DiamondHeart`,
  `MadameMoth`, `ZebraScramble`, `Lavish`, `Fencing`, `Glacier`, `Railways`,
  `Snooty`: **nicht im Dump**.
- `NamedPOI` existiert nur in `JunoGameNative` (`JunoNamedPOIComponent`,
  `FNamedPOISaveData`) und hat keinen Bezug zu Battle-Royal-Bossen.
- Boss-Treffer sind nur PvE/Mash/Creative/UI-Klassen
  (`FortGameModeBoss`, `FortGameStateBoss`, `FortPlayerControllerBoss`,
  `FortAthenaMutator_BossHealthInfo`, `FortAthenaMutator_Mash`,
  `NPCStatusWidget_AIBoss`) – kein Battle-Royal-LivingWorld-Boss.
- **Folge R16**: Keine Blueprint-Pfade, keine Boss-Klasse, kein Boss-Event
  benutzen. `RunBossDiscovery` prüft `FortAthenaLivingWorldManager`,
  `GetLivingWorldManager`, `TrySpawnEvent` (Layout) und `OnActorSpawned` und
  meldet dann `unavailable reason=no_boss_event`; Log
  `[Bosses] event result=failed reason=no_boss_event`. Die Velora-Positionen
  (Lavish Lair, Fencing Fields, Grand Glacier, Reckless Railways,
  Snooty Steppes) und der Karten-Trace bleiben vorbereitet, werden aber ohne
  Boss-Event nicht aufgerufen.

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

### 6. R17: Boss-Pfade und Aufruf aus Velora R6

- **Status 28.30: Laufzeit ungeprüft.** Die Pfade sind nicht aus dem 28.30-Dump,
  sondern wörtlich aus `junjunbby/Velora` (R6-Boss-Code in
  `FortAthenaLivingWorldManager.cpp`) übernommen. Ob die Pakete in 28.30 sauber
  laden, zeigt erst der Spieltest; Magnesium loggt jeden Lade- und Spawnfehler.
- **Pfade (wörtlich aus Velora R6, `GetBossDefinition`)**:
  - Oscar / Lavish_Lair: `/PaprikaBosses/SpawnerData/BengalBasher/BP_AIBSD_PaprikaBoss_BengalBasher.BP_AIBSD_PaprikaBoss_BengalBasher_C`
  - Nisha / Fencing_Fields: `/PaprikaBosses/SpawnerData/CeremonialGuard/BP_AIBSD_PaprikaBoss_CeremonialGuard.BP_AIBSD_PaprikaBoss_CeremonialGuard_C`
  - Montague / Grand_Glacier: `/PaprikaBosses/SpawnerData/DiamondHeart/BP_AIBSD_PaprikaBoss_DiamondHeart.BP_AIBSD_PaprikaBoss_DiamondHeart_C`
  - Valeria / Reckless_Railways: `/PaprikaBosses/SpawnerData/MadameMoth/BP_AIBSD_PaprikaBoss_MadameMoth.BP_AIBSD_PaprikaBoss_MadameMoth_C`
  - Peter Griffin / Snooty_Steppes: `/PaprikaBosses/SpawnerData/ZebraScramble/BP_AIBSD_PaprikaBoss_ZebraScramble.BP_AIBSD_PaprikaBoss_ZebraScramble_C`
- **Aufruf (Velora R6)**:
  - Klasse: `StaticLoadObject(UClass::StaticClass(), nullptr, ClassPath)`.
  - Daraus: `UFortAthenaAISpawnerData::CreateComponentListFromClass(SpawnerDataClass, OuterObject)`.
  - Spawn: `UAthenaAIServicePlayerBots::SpawnAI(FVector&, FRotator&, UFortAthenaAISpawnerDataComponentList*)`.
  - Position: MapU/MapV mit `CenterX=8500`, `CenterY=508`, `AxisLength=149963`,
    Karten-Trace (`LineTraceSingle`, `TraceTypeQuery7`, Z `30000` bis `-25000`,
    `ImpactPoint.Z + 50`).
  - Team: Velora schreibt kein Team selbst; es kommt aus der Component-List der
    jeweiligen Spawner-Data-Klasse (darin enthaltene Affiliation-Komponente).
- **Magnesium R17**: nutzt diese Pfade wörtlich, lädt per `SDK::StaticLoadObject`,
  prüft die Klasse gegen `FortAthenaAISpawnerData`, baut die Component-List mit
  dem R14-Helfer `BuildCreateFromClassParams` (`CreateComponentListFromClass`)
  und spawnt über den R14-`SpawnAI`-Weg. Kein `TrySpawnEvent`.
  Verifikation: Actor-Scan in der Welt, `[Bosses] verify name=... found=1|0`.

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

- **Belegt für 28.30**: `UFortAthenaLivingWorldManager` mit
  `GetLivingWorldManager(UObject*) -> Manager*`,
  `TrySpawnEvent(FDataTableRowHandle, FTransform, FDelegate&, int32_t&) -> bool`
  und `OnActorSpawned(AActor*, int32_t)`, Event-Zeile
  `FFortAthenaLivingWorldEvent` / `UFortAthenaLivingWorldEventData`;
  `UAthenaAIServicePlayerBots::SpawnAI` (3 Parameter, Rückgabe `APawn*`),
  Service-Fundwege über `UFortAISystem::AIServiceManager` (`0x210`) /
  `AIServices` (`0x50`), `AthenaAIBlueprintLibrary::GetAIServicePlayerBots`
  und `CachedAIServicePlayerBots` (`0x890`),
  `UFortAthenaAISpawnerData::CreateComponentListFromClass` und
  `CreateComponentList`,
  `UFortAthenaAISpawnerDataComponentList::OverrideComponentClass`,
  `UFortAthenaPlayerBotSpawnerData` sowie die Komponenten `CosmeticLoadout`,
  `AIBotAffiliation`, `AIBotGameplay`, `RandomInventory`/`AIBotInventory` und
  `PlayerBotSkillset`, `UAthenaAISpawner::RequestSpawn` (3 Parameter),
  `UAthenaAISpawnerDataComponentList` (Größe `0x88`, keine Felder),
  Offsets `TeamIndex 0x10F1`, `SquadId 0x125C`, `PlayerNamePrivate 0x328`,
  `bIsABot 0x29A` sowie weitere Layout-Felder.
- **Nicht belegt**: Boss-Event-RowName/DataTable, Boss-Klassen (Paprika/AIBSD).
- **Weiter offen**: Laufzeitverhalten von `SpawnAI` und der zusammengebauten
  ComponentList im 28.30-Spiel (ob der Dienst existiert, die Overrides greifen
  und ein vollständiger Bot mit Skin, Team, Name, Loadout/Waffen und Skill
  entsteht),
  `UFortServerBotManagerAthena::SpawnBot` (Klasse fehlt im 28.30-Dump),
  `UAthenaAISystem::PlayerBotManager` (im Dump nicht vorhanden) und die
  Boss-Pfade `BP_AIBSD_PaprikaBoss_*_C` (R17 übernimmt sie wörtlich aus Velora
  R6; ob sie in 28.30 laden, ist offen) sowie ein Boss-Event
  (`FDataTableRowHandle`/RowName).
- Für diese offenen Punkte bleibt JunJuns `Magnesium_BotSDK.txt` der belastbare
  Weg; die Laufzeitprüfung validiert weiterhin, statt zu raten.
- Kein Spieltest möglich; Build-Prüfung über den Workflow.
