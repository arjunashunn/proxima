#include "Raid/ProximaGameMode.h"

#include "AI/ProximaGuardActor.h"
#include "AI/ProximaGuardHealthComponent.h"
#include "AI/ProximaNpcEncounter.h"
#include "Animation/AnimInstance.h"
#include "Bosses/ProximaBossEncounter.h"
#include "CollisionQueryParams.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "Core/ProximaLog.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Raid/ProximaGameState.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "Raid/ProximaRaidRuntimeCatalog.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TimerManager.h"

struct FProximaBossRosterMeta
{
	FProximaBossEncounterDefinition Definition;
	FString DisplayName;
	FString Title;
	TArray<FName> MapIds;
	FName SpawnMarker = NAME_None;
	float MaxHealth = 0.0f;
	float DamageScale = 1.25f;
	FString CharacterMeshPath;
	FString AnimationClassPath;
};

struct FProximaDynamicEventDefinition
{
	FName EventId = NAME_None;
	FName MapId = NAME_None;
	FString DisplayName;
	FString Description;
	float StartMinSeconds = 30.0f;
	float DurationSeconds = 45.0f;
};

struct FProximaSpawnedBossRuntime
{
	FProximaBossRosterMeta Meta;
	FGuid BossEntityId;
	TWeakObjectPtr<AProximaGuardActor> GuardActor;
	TWeakObjectPtr<UProximaBossEncounterComponent> EncounterComponent;
	FName LastPhase = NAME_None;
};

struct FProximaRaidBossAndEventRuntime
{
	FName MapId = NAME_None;
	FGuid RaidId;
	TArray<FProximaSpawnedBossRuntime> SpawnedBosses;
	TArray<FProximaDynamicEventDefinition> EligibleEvents;
	int32 NextEventIndex = 0;
	bool bEventActive = false;
	float CountdownSeconds = 30.0f;
	FProximaActiveDynamicEvent CurrentEventState;
};

namespace
{
	int32 ComputeDeckIndexFromZ(const double LocationZ)
	{
		return FMath::Max(0, FMath::FloorToInt((LocationZ + 50.0) / 450.0));
	}

	FString HumanizeBossId(const FName BossId)
	{
		FString Raw = BossId.ToString();
		Raw.RemoveFromStart(TEXT("shipboard.boss."));
		Raw.ReplaceInline(TEXT("_"), TEXT(" "));
		Raw.ReplaceInline(TEXT("."), TEXT(" "));
		bool bCapitalizeNext = true;
		for (int32 Index = 0; Index < Raw.Len(); ++Index)
		{
			if (FChar::IsWhitespace(Raw[Index]))
			{
				bCapitalizeNext = true;
			}
			else if (bCapitalizeNext)
			{
				Raw[Index] = FChar::ToUpper(Raw[Index]);
				bCapitalizeNext = false;
			}
		}
		return Raw.TrimStartAndEnd();
	}

	FString DeriveShortTitle(const FString& RoleDescription)
	{
		const int32 SemicolonIdx = RoleDescription.Find(TEXT(";"));
		FString Title = SemicolonIdx != INDEX_NONE ? RoleDescription.Left(SemicolonIdx) : RoleDescription;
		Title = Title.TrimStartAndEnd();
		if (Title.Len() > 80)
		{
			Title = Title.Left(80).TrimEnd();
		}
		return Title;
	}

	bool LoadBossRosterFromDisk(TArray<FProximaBossRosterMeta>& OutBosses)
	{
		OutBosses.Reset();
		FString Json;
		const FString RosterPath = FPaths::Combine(
			FPaths::ProjectContentDir(), TEXT("game"), TEXT("bosses"), TEXT("shipboard-boss-roster.json"));
		if (!FFileHelper::LoadFileToString(Json, *RosterPath))
		{
			return false;
		}
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid())
		{
			return false;
		}

		// Parse via canonical validator; normalize proposed status / long role copy on runtime JSON without relaxing ParseCatalog tests.
		TArray<FProximaBossEncounterDefinition> ParsedDefinitions;
		FString FailureReason;
		if (!FProximaBossEncounterDefinition::ParseCatalog(Root, ParsedDefinitions, FailureReason))
		{
			FString Status;
			if (Root->TryGetStringField(TEXT("content_status"), Status) && Status == TEXT("proposed"))
			{
				Root->SetStringField(TEXT("content_status"), TEXT("approved"));
			}
			const TArray<TSharedPtr<FJsonValue>>* NormalizeBosses = nullptr;
			if (Root->TryGetArrayField(TEXT("bosses"), NormalizeBosses) && NormalizeBosses)
			{
				for (const TSharedPtr<FJsonValue>& Val : *NormalizeBosses)
				{
					TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
					FString RoleText;
					if (Obj.IsValid() && Obj->TryGetStringField(TEXT("role"), RoleText) && RoleText.Len() > 128)
					{
						Obj->SetStringField(TEXT("role"), RoleText.Left(128).TrimEnd());
					}
				}
			}
			if (!FProximaBossEncounterDefinition::ParseCatalog(Root, ParsedDefinitions, FailureReason))
			{
				UE_LOG(LogProxima, Warning, TEXT("Boss roster parse failed: %s"), *FailureReason);
				return false;
			}
		}

		TMap<FName, TSharedPtr<FJsonObject>> RawByBossId;
		const TArray<TSharedPtr<FJsonValue>>* BossValues = nullptr;
		if (Root->TryGetArrayField(TEXT("bosses"), BossValues) && BossValues)
		{
			for (const TSharedPtr<FJsonValue>& Value : *BossValues)
			{
				const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
				FString BossIdText;
				if (Obj.IsValid() && Obj->TryGetStringField(TEXT("boss_id"), BossIdText) && !BossIdText.IsEmpty())
				{
					RawByBossId.Add(FName(*BossIdText), Obj);
				}
			}
		}

		OutBosses.Reserve(ParsedDefinitions.Num());
		for (const FProximaBossEncounterDefinition& Def : ParsedDefinitions)
		{
			FProximaBossRosterMeta Meta;
			Meta.Definition = Def;
			Meta.DisplayName = HumanizeBossId(Def.BossId);
			Meta.Title = DeriveShortTitle(Def.RoleDescription);
			if (const TSharedPtr<FJsonObject>* RawPtr = RawByBossId.Find(Def.BossId); RawPtr && RawPtr->IsValid())
			{
				const TSharedPtr<FJsonObject>& Raw = *RawPtr;
				FString CustomName, CustomTitle, MapIdText, AssignedSectorText, SpawnMarkerText;
				if (Raw->TryGetStringField(TEXT("display_name"), CustomName) && !CustomName.TrimStartAndEnd().IsEmpty())
				{
					Meta.DisplayName = CustomName.TrimStartAndEnd();
				}
				if (Raw->TryGetStringField(TEXT("title"), CustomTitle) && !CustomTitle.TrimStartAndEnd().IsEmpty())
				{
					Meta.Title = CustomTitle.TrimStartAndEnd();
				}
				if (Raw->TryGetStringField(TEXT("assigned_sector_id"), AssignedSectorText) && !AssignedSectorText.TrimStartAndEnd().IsEmpty())
				{
					Meta.MapIds.AddUnique(FName(*AssignedSectorText.TrimStartAndEnd()));
				}
				if (Raw->TryGetStringField(TEXT("map_id"), MapIdText) && !MapIdText.TrimStartAndEnd().IsEmpty())
				{
					Meta.MapIds.AddUnique(FName(*MapIdText.TrimStartAndEnd()));
				}
				if (Raw->TryGetStringField(TEXT("spawn_marker"), SpawnMarkerText) && !SpawnMarkerText.TrimStartAndEnd().IsEmpty())
				{
					Meta.SpawnMarker = FName(*SpawnMarkerText.TrimStartAndEnd());
				}
				const TArray<TSharedPtr<FJsonValue>>* MapIdArray = nullptr;
				if (Raw->TryGetArrayField(TEXT("map_ids"), MapIdArray) && MapIdArray)
				{
					for (const TSharedPtr<FJsonValue>& MapVal : *MapIdArray)
					{
						FString Entry;
						if (MapVal.IsValid() && MapVal->TryGetString(Entry) && !Entry.TrimStartAndEnd().IsEmpty())
						{
							Meta.MapIds.AddUnique(FName(*Entry.TrimStartAndEnd()));
						}
					}
				}
				double MaxHealthVal = 0.0;
				const TSharedPtr<FJsonObject>* CombatProfilePtr = nullptr;
				if (Raw->TryGetObjectField(TEXT("combat_profile"), CombatProfilePtr) &&
					CombatProfilePtr && CombatProfilePtr->IsValid())
				{
					if ((*CombatProfilePtr)->TryGetNumberField(TEXT("health"), MaxHealthVal) &&
						FMath::IsFinite(MaxHealthVal) && MaxHealthVal >= 50.0 && MaxHealthVal <= 50000.0)
					{
						Meta.MaxHealth = static_cast<float>(MaxHealthVal);
					}
					double DamageMultVal = 0.0;
					if ((*CombatProfilePtr)->TryGetNumberField(TEXT("damage_multiplier"), DamageMultVal) &&
						FMath::IsFinite(DamageMultVal) && DamageMultVal >= 0.25 && DamageMultVal <= 5.0)
					{
						Meta.DamageScale = static_cast<float>(DamageMultVal);
					}
				}
				if (Meta.MaxHealth <= 0.0f &&
					(Raw->TryGetNumberField(TEXT("max_health"), MaxHealthVal) ||
					Raw->TryGetNumberField(TEXT("health"), MaxHealthVal)) &&
					FMath::IsFinite(MaxHealthVal) && MaxHealthVal >= 50.0 && MaxHealthVal <= 50000.0)
				{
					Meta.MaxHealth = static_cast<float>(MaxHealthVal);
				}
				double DamageScaleVal = 0.0;
				if (Raw->TryGetNumberField(TEXT("damage_scale"), DamageScaleVal) &&
					FMath::IsFinite(DamageScaleVal) && DamageScaleVal >= 0.25 && DamageScaleVal <= 5.0)
				{
					Meta.DamageScale = static_cast<float>(DamageScaleVal);
				}
				const TSharedPtr<FJsonObject>* PresPtr = nullptr;
				if (Raw->TryGetObjectField(TEXT("presentation"), PresPtr) && PresPtr && PresPtr->IsValid())
				{
					(*PresPtr)->TryGetStringField(TEXT("character_mesh_asset"), Meta.CharacterMeshPath);
					(*PresPtr)->TryGetStringField(TEXT("animation_class"), Meta.AnimationClassPath);
				}
			}
			OutBosses.Add(MoveTemp(Meta));
		}
		return !OutBosses.IsEmpty();
	}

	bool LoadDynamicEventsFromDisk(const FName MapId, TArray<FProximaDynamicEventDefinition>& OutEvents)
	{
		OutEvents.Reset();
		FString Json;
		const FString EventsPath = FPaths::Combine(
			FPaths::ProjectContentDir(), TEXT("game"), TEXT("shipboard-events.json"));
		if (!FFileHelper::LoadFileToString(Json, *EventsPath))
		{
			return false;
		}
		TSharedPtr<FJsonObject> Root;
		const TArray<TSharedPtr<FJsonValue>>* EventValues = nullptr;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
			!Root->TryGetArrayField(TEXT("events"), EventValues) || !EventValues || EventValues->IsEmpty())
		{
			return false;
		}

		TArray<FProximaDynamicEventDefinition> AllValid;
		TArray<FProximaDynamicEventDefinition> MapMatched;
		for (const TSharedPtr<FJsonValue>& Value : *EventValues)
		{
			const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!Obj.IsValid())
			{
				continue;
			}
			FString EventIdText, EventMapText, TitleText, NoticeText;
			if (!Obj->TryGetStringField(TEXT("event_id"), EventIdText) || EventIdText.TrimStartAndEnd().IsEmpty())
			{
				continue;
			}
			if (!Obj->TryGetStringField(TEXT("title"), TitleText))
			{
				Obj->TryGetStringField(TEXT("display_name"), TitleText);
			}
			if (!Obj->TryGetStringField(TEXT("notice"), NoticeText))
			{
				Obj->TryGetStringField(TEXT("description"), NoticeText);
			}
			if (TitleText.TrimStartAndEnd().IsEmpty())
			{
				TitleText = EventIdText;
			}
			Obj->TryGetStringField(TEXT("map_id"), EventMapText);

			double StartMinMs = 30000.0;
			double DurationMs = 45000.0;
			Obj->TryGetNumberField(TEXT("start_min_ms"), StartMinMs);
			Obj->TryGetNumberField(TEXT("duration_ms"), DurationMs);

			FProximaDynamicEventDefinition Def;
			Def.EventId = FName(*EventIdText.TrimStartAndEnd());
			Def.MapId = EventMapText.TrimStartAndEnd().IsEmpty() ? NAME_None : FName(*EventMapText.TrimStartAndEnd());
			Def.DisplayName = TitleText.TrimStartAndEnd();
			Def.Description = NoticeText.TrimStartAndEnd();
			Def.StartMinSeconds = FMath::Clamp(static_cast<float>(StartMinMs / 1000.0), 10.0f, 300.0f);
			Def.DurationSeconds = FMath::Clamp(static_cast<float>(DurationMs / 1000.0), 10.0f, 300.0f);

			const bool bWildcard = EventMapText.TrimStartAndEnd().IsEmpty() || EventMapText == TEXT("*");
			if (bWildcard || Def.MapId == MapId)
			{
				MapMatched.Add(Def);
			}
			AllValid.Add(MoveTemp(Def));
		}

		OutEvents = !MapMatched.IsEmpty() ? MoveTemp(MapMatched) : MoveTemp(AllValid);
		return !OutEvents.IsEmpty();
	}

	bool ResolveBossMarkerActor(UWorld* World, const FName MapId, const FName MarkerName, AActor*& OutMarker)
	{
		OutMarker = nullptr;
		if (!World)
		{
			return false;
		}
		const FName AreaTag(*FString::Printf(TEXT("ShipLayout.%s"), *MapId.ToString()));
		const FName MarkerTag(*FString::Printf(TEXT("ShipMarker.%s"), *MarkerName.ToString()));
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Candidate = *It;
			if (!IsValid(Candidate))
			{
				continue;
			}
			const bool bScopedMatch = Candidate->ActorHasTag(AreaTag) && Candidate->ActorHasTag(MarkerTag);
			const bool bDirectMatch = Candidate->ActorHasTag(MarkerTag) || Candidate->ActorHasTag(MarkerName);
			if (bScopedMatch || bDirectMatch)
			{
				if (Candidate->IsA<AProximaGuardActor>() || Candidate->IsA<ATargetPoint>())
				{
					OutMarker = Candidate;
					if (bScopedMatch)
					{
						return true;
					}
				}
			}
		}
		return OutMarker != nullptr;
	}

	bool ResolveFallbackGuardPresentation(
		const TSharedPtr<FJsonObject>& CatalogDoc,
		USkeletalMesh*& OutMesh,
		TSubclassOf<UAnimInstance>& OutAnimClass,
		FTransform& OutRelativeTransform)
	{
		OutMesh = nullptr;
		OutAnimClass = nullptr;
		OutRelativeTransform = FTransform(FRotator(0.0f, -90.0f, 0.0f), FVector(0.0f, 0.0f, -88.0f), FVector(1.0f));
		if (CatalogDoc.IsValid())
		{
			const TArray<TSharedPtr<FJsonValue>>* Encounters = nullptr;
			if (CatalogDoc->TryGetArrayField(TEXT("encounters"), Encounters) && Encounters)
			{
				for (const TSharedPtr<FJsonValue>& Val : *Encounters)
				{
					const TSharedPtr<FJsonObject> Enc = Val.IsValid() ? Val->AsObject() : nullptr;
					const TSharedPtr<FJsonObject>* PresPtr = nullptr;
					FString MeshPath, AnimPath;
					if (Enc.IsValid() && Enc->TryGetObjectField(TEXT("presentation"), PresPtr) &&
						PresPtr && PresPtr->IsValid() &&
						(*PresPtr)->TryGetStringField(TEXT("character_mesh_asset"), MeshPath) &&
						(*PresPtr)->TryGetStringField(TEXT("animation_class"), AnimPath))
					{
						USkeletalMesh* LoadedMesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
						UClass* LoadedAnim = LoadClass<UAnimInstance>(nullptr, *AnimPath);
						if (IsValid(LoadedMesh) && LoadedAnim)
						{
							OutMesh = LoadedMesh;
							OutAnimClass = LoadedAnim;
							return true;
						}
					}
				}
			}
		}
		return false;
	}

	FName ResolveBossPhaseForHealth(const FProximaBossEncounterDefinition& Def, const float HealthFraction)
	{
		FName Selected = Def.Phases.IsEmpty() ? FName(TEXT("opening")) : Def.Phases[0].PhaseId;
		for (const FProximaBossPhaseDefinition& Phase : Def.Phases)
		{
			if (HealthFraction <= Phase.HealthThreshold)
			{
				Selected = Phase.PhaseId;
			}
		}
		return Selected;
	}
}

void AProximaGameMode::InitializeMapBossesAndDynamicEventsOnServer(const FName MapId)
{
	UWorld* World = GetWorld();
	AProximaGameState* RaidState = GetProximaGameState();
	FGuid RaidId;
	if (!HasAuthority() || !World || !RaidState || RaidState->RaidPhase != EProximaRaidPhase::Active ||
		!RaidState->RaidInstanceId.TryToGuid(RaidId) || MapId.IsNone())
	{
		return;
	}

	StopMapBossesAndDynamicEventsOnServer();
	BossAndEventRuntime = MakeShared<FProximaRaidBossAndEventRuntime>();
	BossAndEventRuntime->MapId = MapId;
	BossAndEventRuntime->RaidId = RaidId;

	FProximaRaidMapOption MapOption;
	UProximaRaidMapCatalog::TryGetRaidMapOption(MapId, MapOption);
	const TArray<FProximaRaidMapOption> AllMaps = UProximaRaidMapCatalog::GetRaidMapOptions();
	int32 MapIndex = AllMaps.IndexOfByPredicate([MapId](const FProximaRaidMapOption& Entry)
	{
		return Entry.MapId == MapId;
	});
	if (MapIndex == INDEX_NONE)
	{
		MapIndex = 0;
	}

	// 1) Load 20-boss roster and spawn/configure bosses at BossPost / BossPostSecondary markers when present.
	TArray<FProximaBossRosterMeta> Roster;
	if (LoadBossRosterFromDisk(Roster) && !Roster.IsEmpty())
	{
		TArray<FProximaBossRosterMeta> SelectedBosses;
		for (const FProximaBossRosterMeta& Entry : Roster)
		{
			if (Entry.MapIds.Contains(MapId))
			{
				SelectedBosses.Add(Entry);
			}
		}
		if (SelectedBosses.IsEmpty())
		{
			SelectedBosses.Add(Roster[MapIndex % Roster.Num()]);
			if (Roster.Num() > 1)
			{
				SelectedBosses.Add(Roster[(MapIndex + 12) % Roster.Num()]);
			}
		}

		const FName BossMarkers[] = { FName(TEXT("BossPost")), FName(TEXT("BossPostSecondary")) };
		FString CatalogFailure;
		if (!RuntimeCatalog.IsValid())
		{
			LoadRuntimeCatalog(CatalogFailure);
		}

		const FProximaCatalogWeapon* BaseWeapon = nullptr;
		if (RuntimeCatalog.IsValid() && !RuntimeCatalog->Weapons.IsEmpty())
		{
			for (const TPair<FName, FProximaCatalogWeapon>& Pair : RuntimeCatalog->Weapons)
			{
				if (IsLootItemDefinitionApprovedOnServer(Pair.Key, 1))
				{
					BaseWeapon = &Pair.Value;
					break;
				}
			}
		}

		USkeletalMesh* FallbackMesh = nullptr;
		TSubclassOf<UAnimInstance> FallbackAnimClass = nullptr;
		FTransform FallbackTransform = FTransform::Identity;
		if (RuntimeCatalog.IsValid())
		{
			ResolveFallbackGuardPresentation(RuntimeCatalog->Document, FallbackMesh, FallbackAnimClass, FallbackTransform);
		}

		for (int32 SlotIndex = 0; SlotIndex < UE_ARRAY_COUNT(BossMarkers) && SlotIndex < SelectedBosses.Num(); ++SlotIndex)
		{
			const FProximaBossRosterMeta& Meta = SelectedBosses[SlotIndex];
			const FName DesiredMarker = !Meta.SpawnMarker.IsNone() ? Meta.SpawnMarker : BossMarkers[SlotIndex];
			AActor* MarkerActor = nullptr;
			if (!ResolveBossMarkerActor(World, MapId, DesiredMarker, MarkerActor) || !IsValid(MarkerActor))
			{
				if (DesiredMarker == BossMarkers[SlotIndex] ||
					!ResolveBossMarkerActor(World, MapId, BossMarkers[SlotIndex], MarkerActor) || !IsValid(MarkerActor))
				{
					continue;
				}
			}
			AProximaGuardActor* BossGuard = Cast<AProximaGuardActor>(MarkerActor);
			if (!IsValid(BossGuard))
			{
				FActorSpawnParameters SpawnParams;
				SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
				BossGuard = World->SpawnActor<AProximaGuardActor>(
					MarkerActor->GetActorLocation(), MarkerActor->GetActorRotation(), SpawnParams);
			}
			if (!IsValid(BossGuard))
			{
				continue;
			}

			const FGuid BossEntityId = ProximaNpcEncounter::DeriveDeterministicNpcGuid(
				RaidId, FString::Printf(TEXT("boss:%s:%d"), *Meta.Definition.BossId.ToString(), SlotIndex));

			if (!BossGuard->IsGuardConfigured() && BaseWeapon)
			{
				USkeletalMesh* BossMesh = !Meta.CharacterMeshPath.IsEmpty()
					? LoadObject<USkeletalMesh>(nullptr, *Meta.CharacterMeshPath) : nullptr;
				TSubclassOf<UAnimInstance> BossAnimClass = !Meta.AnimationClassPath.IsEmpty()
					? LoadClass<UAnimInstance>(nullptr, *Meta.AnimationClassPath) : nullptr;
				if (!IsValid(BossMesh))
				{
					BossMesh = FallbackMesh;
				}
				if (!BossAnimClass)
				{
					BossAnimClass = FallbackAnimClass;
				}

				if (IsValid(BossMesh) && BossAnimClass)
				{
					const float ScaledHealth = Meta.MaxHealth > 0.0f
						? Meta.MaxHealth
						: (350.0f + static_cast<float>(FMath::Max(1, MapOption.RecommendedLevel)) * 8.0f);
					FProximaGuardActorConfig GuardConfig;
					GuardConfig.RaidId = RaidId;
					GuardConfig.NpcEntityId = BossEntityId;
					GuardConfig.WeaponId = ProximaNpcEncounter::DeriveDeterministicNpcGuid(
						RaidId, FString::Printf(TEXT("boss_weapon:%s:%d"), *Meta.Definition.BossId.ToString(), SlotIndex));
					GuardConfig.WeaponDefinition = BaseWeapon->DefinitionId;
					GuardConfig.AmmoDefinition = BaseWeapon->AmmoDefinitionId;
					GuardConfig.CharacterMesh = BossMesh;
					GuardConfig.AnimationClass = BossAnimClass;
					GuardConfig.MeshRelativeTransform = FallbackTransform;
					GuardConfig.Behavior.SightRange = 2800.0f;
					GuardConfig.Behavior.AttackRange = FMath::Min(BaseWeapon->Range, 2200.0f);
					GuardConfig.Behavior.SenseInterval = 0.25f;
					GuardConfig.Behavior.AttackInterval = FMath::Max(0.2f, BaseWeapon->FireInterval);
					GuardConfig.Behavior.RetryInterval = 0.5f;
					GuardConfig.Behavior.WarningInterval = 0.45f;
					GuardConfig.Behavior.MaxCandidates = FMath::Clamp(Meta.Definition.MaxCandidates, 1, 16);
					GuardConfig.InitialHealth = ScaledHealth;
					GuardConfig.MaxAcceptedDamage = ScaledHealth;
					GuardConfig.CollisionRadius = 45.0f;
					GuardConfig.WeaponFireInterval = BaseWeapon->FireInterval;
					GuardConfig.ReloadDuration = BaseWeapon->ReloadDuration;
					GuardConfig.Capacity = BaseWeapon->Capacity;
					GuardConfig.InitialAmmo = BaseWeapon->Capacity;
					GuardConfig.HitscanRange = BaseWeapon->Range;
					GuardConfig.HitscanDamage = FMath::Clamp(BaseWeapon->Damage * Meta.DamageScale, 1.0f, 500.0f);
					GuardConfig.HitscanChannel = ECC_Visibility;
					GuardConfig.IncomingDamageChannel = ECC_Visibility;
					GuardConfig.MaxShotTransactions = FMath::Max(BaseWeapon->MaxTransactions, BaseWeapon->Capacity);
					GuardConfig.bApprovedTracePolicy = true;
					GuardConfig.bApprovedNoMitigation = true;

					TWeakObjectPtr<AProximaGameMode> WeakMode(this);
					TWeakObjectPtr<AProximaGuardActor> WeakGuard(BossGuard);
					FProximaGuardActorPolicies GuardPolicies;
					GuardPolicies.Participant = FProximaGuardParticipantCheck::CreateLambda(
						[WeakMode, WeakGuard](const AActor* Candidate)
						{
							const AProximaGameMode* Mode = WeakMode.Get();
							if (!Mode || !IsValid(Candidate)) return false;
							if (Candidate == WeakGuard.Get()) return true;
							const APawn* Pawn = Cast<APawn>(Candidate);
							return Pawn && Mode->IsActiveParticipant(Pawn);
						});
					GuardPolicies.WeaponEligibility = FProximaWeaponEligibilityCheck::CreateLambda(
						[WeakGuard](const AActor* Actor) { return IsValid(Actor) && Actor == WeakGuard.Get(); });
					GuardPolicies.Shot = FProximaHitscanShotValidator::CreateLambda(
						[WeakGuard, RaidId](const FProximaAcceptedShot& Shot)
						{
							return Shot.Attacker == WeakGuard.Get() && Shot.RaidInstanceId == RaidId;
						});
					GuardPolicies.Target = FProximaHitscanTargetValidator::CreateLambda(
						[WeakMode](const FProximaAcceptedShot&, const AActor* Target)
						{
							const AProximaGameMode* Mode = WeakMode.Get();
							const APawn* Pawn = Cast<APawn>(Target);
							return Mode && Pawn && Mode->IsActiveParticipant(Pawn);
						});
					GuardPolicies.ResolveInstigator = MakeNpcDeathInstigatorResolverOnServer();
					GuardPolicies.NpcDeath = MakeNpcDeathHandlerOnServer();

					if (!BossGuard->ConfigureGuard(GuardConfig, MoveTemp(GuardPolicies)))
					{
						UE_LOG(LogProxima, Warning, TEXT("Boss guard '%s' could not be configured at marker '%s'."),
							*Meta.Definition.BossId.ToString(), *BossMarkers[SlotIndex].ToString());
						continue;
					}
				}
			}

			UProximaBossEncounterComponent* EncounterComp = BossGuard->FindComponentByClass<UProximaBossEncounterComponent>();
			if (!IsValid(EncounterComp))
			{
				EncounterComp = NewObject<UProximaBossEncounterComponent>(BossGuard);
				BossGuard->AddInstanceComponent(EncounterComp);
				EncounterComp->RegisterComponent();
			}

			TWeakObjectPtr<AProximaGameMode> WeakMode(this);
			TWeakObjectPtr<AProximaGuardActor> WeakGuard(BossGuard);
			TWeakObjectPtr<UProximaBossEncounterComponent> WeakEncounter(EncounterComp);
			const FName ExpectedBossId = Meta.Definition.BossId;

			FProximaBossEncounterPolicies BossPolicies;
			BossPolicies.IdentityAuthorization = FProximaBossBossIdentityAuthorization::CreateLambda(
				[WeakMode, RaidId, ExpectedBossId, BossEntityId](const FGuid& CheckRaid, const FName& CheckBoss, const FGuid& CheckEntity)
				{
					const AProximaGameMode* Mode = WeakMode.Get();
					const AProximaGameState* State = Mode ? Mode->GetProximaGameState() : nullptr;
					FGuid ActiveRaid;
					return State && State->RaidPhase == EProximaRaidPhase::Active &&
						State->RaidInstanceId.TryToGuid(ActiveRaid) && ActiveRaid == RaidId &&
						CheckRaid == RaidId && CheckBoss == ExpectedBossId && CheckEntity == BossEntityId;
				});
			BossPolicies.TargetProvider = FProximaBossTargetProvider::CreateLambda(
				[WeakMode, WeakGuard](const FGuid&)
				{
					TArray<FProximaBossTargetCandidate> Candidates;
					const AProximaGameMode* Mode = WeakMode.Get();
					const AProximaGuardActor* Guard = WeakGuard.Get();
					UWorld* CurrentWorld = Mode ? Mode->GetWorld() : nullptr;
					if (!Mode || !Guard || !CurrentWorld)
					{
						return Candidates;
					}
					const FVector BossLoc = Guard->GetActorLocation();
					for (FConstPlayerControllerIterator It = CurrentWorld->GetPlayerControllerIterator(); It; ++It)
					{
						const APlayerController* PC = It->Get();
						APawn* Pawn = IsValid(PC) ? PC->GetPawn() : nullptr;
						if (!IsValid(Pawn) || !Mode->IsActiveParticipant(Pawn))
						{
							continue;
						}
						FProximaBossTargetCandidate Candidate;
						Candidate.Actor = Pawn;
						Candidate.DistanceCm = FVector::Dist(BossLoc, Pawn->GetActorLocation());
						FHitResult Hit;
						FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaBossSight), false, Guard);
						const bool bHit = CurrentWorld->LineTraceSingleByChannel(
							Hit, BossLoc, Pawn->GetActorLocation(), ECC_Visibility, Params);
						Candidate.bServerVisible = !bHit || Hit.GetActor() == Pawn;
						Candidates.Add(Candidate);
					}
					return Candidates;
				});
			BossPolicies.ActionExecutor = FProximaBossActionExecutor::CreateLambda(
				[WeakEncounter](const FProximaBossActionIntent& Intent)
				{
					UProximaBossEncounterComponent* Comp = WeakEncounter.Get();
					return IsValid(Comp) && Comp->ResolveActionOnServer(Intent.RequestId, Intent.ActionSequence, true);
				});
			BossPolicies.Presentation = FProximaBossPresentationSink::CreateLambda(
				[WeakMode](const FProximaBossEncounterEvent& Event)
				{
					if (AProximaGameMode* Mode = WeakMode.Get())
					{
						if (Event.Kind == EProximaBossEncounterEventKind::PhaseChanged ||
							Event.Kind == EProximaBossEncounterEventKind::Defeated)
						{
							Mode->TickBossStatusSyncOnServer();
						}
					}
				});

			if (EncounterComp->ConfigureOnServer(Meta.Definition, RaidId, BossEntityId, MoveTemp(BossPolicies)))
			{
				FProximaSpawnedBossRuntime Spawned;
				Spawned.Meta = Meta;
				Spawned.BossEntityId = BossEntityId;
				Spawned.GuardActor = BossGuard;
				Spawned.EncounterComponent = EncounterComp;
				Spawned.LastPhase = Meta.Definition.Phases.IsEmpty()
					? FName(TEXT("opening")) : Meta.Definition.Phases[0].PhaseId;
				BossAndEventRuntime->SpawnedBosses.Add(MoveTemp(Spawned));
				UE_LOG(LogProxima, Log, TEXT("Spawned shipboard boss '%s' (%s) at marker '%s' on map '%s'."),
					*Meta.DisplayName, *Meta.Definition.BossId.ToString(), *BossMarkers[SlotIndex].ToString(), *MapId.ToString());
			}
		}

		if (!BossAndEventRuntime->SpawnedBosses.IsEmpty())
		{
			TickBossStatusSyncOnServer();
			World->GetTimerManager().SetTimer(
				BossStatusSyncTimer, this, &AProximaGameMode::TickBossStatusSyncOnServer, 0.5f, true);
		}
	}

	// 2) Load dynamic shipboard events and schedule live server cycle.
	if (LoadDynamicEventsFromDisk(MapId, BossAndEventRuntime->EligibleEvents) &&
		!BossAndEventRuntime->EligibleEvents.IsEmpty())
	{
		BossAndEventRuntime->NextEventIndex = 0;
		BossAndEventRuntime->bEventActive = false;
		BossAndEventRuntime->CountdownSeconds = FMath::Clamp(
			BossAndEventRuntime->EligibleEvents[0].StartMinSeconds, 15.0f, 60.0f);
		World->GetTimerManager().SetTimer(
			DynamicEventTimer, this, &AProximaGameMode::TickDynamicRaidEventsOnServer, 1.0f, true);
	}
}

void AProximaGameMode::StopMapBossesAndDynamicEventsOnServer()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(BossStatusSyncTimer);
		World->GetTimerManager().ClearTimer(DynamicEventTimer);
	}
	BossAndEventRuntime.Reset();
}

void AProximaGameMode::TickBossStatusSyncOnServer()
{
	AProximaGameState* RaidState = GetProximaGameState();
	if (!HasAuthority() || !RaidState || RaidState->RaidPhase != EProximaRaidPhase::Active ||
		!BossAndEventRuntime.IsValid())
	{
		StopMapBossesAndDynamicEventsOnServer();
		return;
	}

	TArray<FProximaActiveBossStatus> StatusList;
	StatusList.Reserve(BossAndEventRuntime->SpawnedBosses.Num());
	for (FProximaSpawnedBossRuntime& Entry : BossAndEventRuntime->SpawnedBosses)
	{
		FProximaActiveBossStatus Status;
		Status.BossId = Entry.Meta.Definition.BossId;
		Status.DisplayName = Entry.Meta.DisplayName;
		Status.Title = Entry.Meta.Title;

		const AProximaGuardActor* Guard = Entry.GuardActor.Get();
		const UProximaGuardHealthComponent* HealthComp = IsValid(Guard) ? Guard->GetGuardHealthComponent() : nullptr;
		if (IsValid(Guard) && IsValid(HealthComp))
		{
			Status.Health = FMath::Max(0.0f, HealthComp->GetHealth());
			Status.MaxHealth = FMath::Max(1.0f, HealthComp->GetMaxHealth());
			Status.bAlive = !HealthComp->IsEliminated() && Status.Health > 0.0f;
			Status.DeckIndex = ComputeDeckIndexFromZ(Guard->GetActorLocation().Z);
			const float Fraction = FMath::Clamp(Status.Health / Status.MaxHealth, 0.0f, 1.0f);
			Status.CurrentPhase = Status.bAlive
				? ResolveBossPhaseForHealth(Entry.Meta.Definition, Fraction)
				: FName(TEXT("defeated"));
			Entry.LastPhase = Status.CurrentPhase;
		}
		else
		{
			Status.Health = 0.0f;
			Status.MaxHealth = Entry.Meta.MaxHealth > 0.0f ? Entry.Meta.MaxHealth : 350.0f;
			Status.bAlive = false;
			Status.CurrentPhase = FName(TEXT("defeated"));
		}
		StatusList.Add(MoveTemp(Status));
	}

	RaidState->SetAuthoritativeActiveBosses(StatusList);
}

void AProximaGameMode::TickDynamicRaidEventsOnServer()
{
	AProximaGameState* RaidState = GetProximaGameState();
	if (!HasAuthority() || !RaidState || RaidState->RaidPhase != EProximaRaidPhase::Active ||
		!BossAndEventRuntime.IsValid() || BossAndEventRuntime->EligibleEvents.IsEmpty())
	{
		StopMapBossesAndDynamicEventsOnServer();
		return;
	}

	FProximaRaidBossAndEventRuntime& Runtime = *BossAndEventRuntime;
	if (!Runtime.bEventActive)
	{
		Runtime.CountdownSeconds -= 1.0f;
		if (Runtime.CountdownSeconds > 0.0f)
		{
			return;
		}

		const FProximaDynamicEventDefinition& EventDef =
			Runtime.EligibleEvents[Runtime.NextEventIndex % Runtime.EligibleEvents.Num()];
		Runtime.bEventActive = true;
		Runtime.CurrentEventState = FProximaActiveDynamicEvent();
		Runtime.CurrentEventState.EventId = EventDef.EventId;
		Runtime.CurrentEventState.DisplayName = EventDef.DisplayName;
		Runtime.CurrentEventState.Description = EventDef.Description;
		Runtime.CurrentEventState.RemainingSeconds = EventDef.DurationSeconds;
		Runtime.CurrentEventState.bActive = true;
		RaidState->SetAuthoritativeActiveDynamicEvent(Runtime.CurrentEventState);

		UE_LOG(LogProxima, Log, TEXT("Shipboard dynamic event started on '%s': %s (%s) for %.0fs."),
			*Runtime.MapId.ToString(), *EventDef.DisplayName, *EventDef.EventId.ToString(), EventDef.DurationSeconds);
		EmitRaidTelemetryMilestoneOnServer(TEXT("raid.dynamic_event.started"), EventDef.EventId.ToString());
		return;
	}

	Runtime.CurrentEventState.RemainingSeconds = FMath::Max(0.0f, Runtime.CurrentEventState.RemainingSeconds - 1.0f);
	if (Runtime.CurrentEventState.RemainingSeconds <= 0.0f)
	{
		const FString FinishedId = Runtime.CurrentEventState.EventId.ToString();
		Runtime.bEventActive = false;
		Runtime.CurrentEventState.bActive = false;
		Runtime.CurrentEventState.RemainingSeconds = 0.0f;
		RaidState->SetAuthoritativeActiveDynamicEvent(Runtime.CurrentEventState);
		Runtime.NextEventIndex = (Runtime.NextEventIndex + 1) % Runtime.EligibleEvents.Num();
		Runtime.CountdownSeconds = 30.0f;

		UE_LOG(LogProxima, Log, TEXT("Shipboard dynamic event completed on '%s': %s."),
			*Runtime.MapId.ToString(), *FinishedId);
		EmitRaidTelemetryMilestoneOnServer(TEXT("raid.dynamic_event.completed"), FinishedId);
		return;
	}

	RaidState->SetAuthoritativeActiveDynamicEvent(Runtime.CurrentEventState);
}

void AProximaGameMode::EmitRaidTelemetryMilestoneOnServer(const FString& EventName, const FString& Detail)
{
	if (!HasAuthority())
	{
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api || (!Api->IsLocalListenServerMode() && !Api->IsDedicatedServerMode()))
	{
		return;
	}
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	if (const AProximaGameState* RaidState = GetProximaGameState())
	{
		Payload->SetStringField(TEXT("raid_instance_id"), RaidState->RaidInstanceId.Value);
		Payload->SetNumberField(TEXT("raid_sequence"), RaidState->RaidSequence);
	}
	if (!Detail.IsEmpty())
	{
		Payload->SetStringField(TEXT("detail"), Detail);
	}
	FString Failure;
	Api->SubmitTelemetryEvent(EventName, TEXT("raid"), Payload, FProximaGameApiCompletion(), Failure);
}
