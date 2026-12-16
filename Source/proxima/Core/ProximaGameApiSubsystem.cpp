#include "Core/ProximaGameApiSubsystem.h"

#include "Core/ProximaLog.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace
{
	FString EnvironmentValue(const TCHAR* Name)
	{
		return FPlatformMisc::GetEnvironmentVariable(Name).TrimStartAndEnd();
	}

	TSharedPtr<FJsonObject> MakeObject()
	{
		return MakeShared<FJsonObject>();
	}

	void SetError(FProximaGameApiResponse& Response, const FName Code, const FString& Message,
		const bool bRetryable, const int32 HttpStatus = 0)
	{
		Response.bSucceeded = false;
		Response.ErrorCode = Code;
		Response.ErrorMessage = Message;
		Response.bRetryable = bRetryable;
		Response.HttpStatus = HttpStatus;
	}

	bool GetStringField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& OutValue)
	{
		return Object.IsValid() && Object->TryGetStringField(Key, OutValue) && !OutValue.IsEmpty();
	}

	TSharedPtr<FJsonObject> SerializeNpcEquipmentItem(const FProximaInventoryItem& Item)
	{
		TSharedPtr<FJsonObject> Value = MakeObject();
		Value->SetNumberField(TEXT("schemaVersion"), 1);
		Value->SetStringField(TEXT("instanceId"), Item.InstanceId.ToString(EGuidFormats::DigitsLower));
		Value->SetStringField(TEXT("definitionId"), Item.DefinitionId.ToString());
		Value->SetNumberField(TEXT("quantity"), Item.Quantity);
		TSharedPtr<FJsonObject> Provenance = MakeObject();
		Provenance->SetStringField(TEXT("raidInstanceId"), Item.RaidInstanceId.ToString(EGuidFormats::DigitsLower));
		Provenance->SetStringField(TEXT("source"), Item.ProvenanceSource.ToString());
		TArray<TSharedPtr<FJsonValue>> History;
		for (const FGuid& OperationId : Item.TransferHistory)
		{
			History.Add(MakeShared<FJsonValueString>(OperationId.ToString(EGuidFormats::DigitsLower)));
		}
		Provenance->SetArrayField(TEXT("transferHistory"), History);
		Value->SetObjectField(TEXT("provenance"), Provenance);
		return Value;
	}

	bool MatchesNpcEquipmentItem(const TSharedPtr<FJsonObject>& Value, const FProximaInventoryItem& Item)
	{
		FString InstanceId;
		FString DefinitionId;
		FString RaidInstanceId;
		FString Source;
		double SchemaVersion = 0.0;
		double Quantity = 0.0;
		const TSharedPtr<FJsonObject>* Provenance = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* History = nullptr;
		if (!Value.IsValid() || Value->Values.Num() != 5 ||
			!Value->HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
			!Value->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion) || SchemaVersion != 1.0 ||
			!Value->TryGetStringField(TEXT("instanceId"), InstanceId) ||
			InstanceId != Item.InstanceId.ToString(EGuidFormats::DigitsLower) ||
			!Value->TryGetStringField(TEXT("definitionId"), DefinitionId) ||
			DefinitionId != Item.DefinitionId.ToString() ||
			!Value->HasTypedField<EJson::Number>(TEXT("quantity")) ||
			!Value->TryGetNumberField(TEXT("quantity"), Quantity) || Quantity != Item.Quantity ||
			!Value->TryGetObjectField(TEXT("provenance"), Provenance) ||
			!Provenance || !Provenance->IsValid() || (*Provenance)->Values.Num() != 3 ||
			!(*Provenance)->TryGetStringField(TEXT("raidInstanceId"), RaidInstanceId) ||
			RaidInstanceId != Item.RaidInstanceId.ToString(EGuidFormats::DigitsLower) ||
			!(*Provenance)->TryGetStringField(TEXT("source"), Source) || Source != Item.ProvenanceSource.ToString() ||
			!(*Provenance)->TryGetArrayField(TEXT("transferHistory"), History) || !History ||
			History->Num() != Item.TransferHistory.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < History->Num(); ++Index)
		{
			FString OperationId;
			if (!(*History)[Index].IsValid() || !(*History)[Index]->TryGetString(OperationId) ||
				OperationId != Item.TransferHistory[Index].ToString(EGuidFormats::DigitsLower))
			{
				return false;
			}
		}
		return true;
	}
}

bool UProximaGameApiSubsystem::IsLocalListenServerMode() const
{
	return EnvironmentValue(TEXT("PROXIMA_SERVICE_MODE")) == TEXT("local-listen-server");
}

bool UProximaGameApiSubsystem::IsDedicatedServerMode() const
{
	return EnvironmentValue(TEXT("PROXIMA_SERVICE_MODE")) == TEXT("dedicated-server");
}

void UProximaGameApiSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (GEngine)
	{
		TravelFailureHandle = GEngine->OnTravelFailure().AddUObject(
			this, &UProximaGameApiSubsystem::HandleTravelFailure);
	}
	SystemErrorHandle = FCoreDelegates::OnHandleSystemError.AddUObject(
		this, &UProximaGameApiSubsystem::HandleSystemError);
	if (!LoadMissionAcceptIdempotencyKeys())
	{
		UE_LOG(LogProxima, Error, TEXT("Persistent mission-acceptance idempotency store could not be loaded."));
	}
	RaidLossRetryTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateWeakLambda(this, [this](float)
		{
			ReplayPendingRaidLosses();
			return true;
		}), 5.0f);
}

void UProximaGameApiSubsystem::Deinitialize()
{
	if (RaidLossRetryTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(RaidLossRetryTicker);
		RaidLossRetryTicker.Reset();
	}
	if (SystemErrorHandle.IsValid())
	{
		FCoreDelegates::OnHandleSystemError.Remove(SystemErrorHandle);
		SystemErrorHandle.Reset();
	}
	if (GEngine && TravelFailureHandle.IsValid())
	{
		GEngine->OnTravelFailure().Remove(TravelFailureHandle);
		TravelFailureHandle.Reset();
	}
	Super::Deinitialize();
}

void UProximaGameApiSubsystem::HandleTravelFailure(
	UWorld* FailedWorld,
	const ETravelFailure::Type FailureType,
	const FString& Error)
{
	if (!IsLocalRaidTravelContext() || !IsValid(FailedWorld) ||
		FailedWorld->GetGameInstance() != GetGameInstance())
	{
		return;
	}

	UE_LOG(LogProxima, Error,
		TEXT("Local raid travel failure reported (%d): %s; preserving admission identity until recovery."),
		static_cast<int32>(FailureType),
		Error.IsEmpty() ? TEXT("no engine error detail") : *Error.Left(160));
}

void UProximaGameApiSubsystem::SetLocalRaidTravelContext(const FName MapId)
{
	LocalRaidAdmissionIdempotencyKey = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	LocalRaidTravelMapId = MapId;
}

void UProximaGameApiSubsystem::ClearLocalRaidTravelContext()
{
	LocalRaidTravelMapId = NAME_None;
	LocalRaidAdmissionIdempotencyKey.Reset();
}

bool UProximaGameApiSubsystem::IsLocalRaidTravelContext(const FName ExpectedMapId) const
{
	return !LocalRaidTravelMapId.IsNone() &&
		(ExpectedMapId.IsNone() || LocalRaidTravelMapId == ExpectedMapId);
}

bool UProximaGameApiSubsystem::GetLocalRaidAdmissionIdempotencyKey(
	const FName MapId,
	FString& OutIdempotencyKey) const
{
	OutIdempotencyKey.Reset();
	if (!IsLocalRaidTravelContext(MapId) || LocalRaidAdmissionIdempotencyKey.IsEmpty())
	{
		return false;
	}
	OutIdempotencyKey = LocalRaidAdmissionIdempotencyKey;
	return true;
}

bool UProximaGameApiSubsystem::GetOrCreateMissionAcceptIdempotencyKey(
	const FString& AccountId,
	const FString& MissionId,
	FString& OutIdempotencyKey,
	FString& OutFailureReason)
{
	OutIdempotencyKey.Reset();
	OutFailureReason.Reset();
	if (!bMissionAcceptanceJournalHealthy)
	{
		OutFailureReason = TEXT("Persistent mission-acceptance journal is unreadable; refusing to generate a replacement key.");
		return false;
	}
	if (!IsValidServiceId(AccountId) || !IsValidServiceId(MissionId))
	{
		OutFailureReason = TEXT("Authenticated account ID or mission ID is invalid.");
		return false;
	}
	TMap<FString, FString>& AccountKeys = MissionAcceptIdempotencyKeysByAccount.FindOrAdd(AccountId);
	if (const FString* Existing = AccountKeys.Find(MissionId))
	{
		OutIdempotencyKey = *Existing;
		return true;
	}

	const FString NewKey = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	AccountKeys.Add(MissionId, NewKey);
	if (!PersistMissionAcceptIdempotencyKeys())
	{
		AccountKeys.Remove(MissionId);
		if (AccountKeys.IsEmpty())
		{
			MissionAcceptIdempotencyKeysByAccount.Remove(AccountId);
		}
		OutFailureReason = TEXT("Mission acceptance key could not be persisted; request was not started.");
		return false;
	}
	OutIdempotencyKey = NewKey;
	return true;
}

bool UProximaGameApiSubsystem::ClearMissionAcceptIdempotencyKey(
	const FString& AccountId,
	const FString& MissionId,
	const FString& IdempotencyKey)
{
	if (!bMissionAcceptanceJournalHealthy || !IsValidServiceId(AccountId) ||
		!IsValidServiceId(MissionId) || !IsValidServiceId(IdempotencyKey))
	{
		return false;
	}
	TMap<FString, FString>* AccountKeys = MissionAcceptIdempotencyKeysByAccount.Find(AccountId);
	const FString* Existing = AccountKeys ? AccountKeys->Find(MissionId) : nullptr;
	if (!Existing || *Existing != IdempotencyKey)
	{
		return false;
	}

	const FString PreviousKey = *Existing;
	AccountKeys->Remove(MissionId);
	const bool bRemovedAccount = AccountKeys->IsEmpty();
	if (bRemovedAccount)
	{
		MissionAcceptIdempotencyKeysByAccount.Remove(AccountId);
	}
	if (!PersistMissionAcceptIdempotencyKeys())
	{
		if (bRemovedAccount)
		{
			TMap<FString, FString> RestoredKeys;
			RestoredKeys.Add(MissionId, PreviousKey);
			MissionAcceptIdempotencyKeysByAccount.Add(AccountId, MoveTemp(RestoredKeys));
		}
		else
		{
			AccountKeys->Add(MissionId, PreviousKey);
		}
		return false;
	}
	return true;
}

bool UProximaGameApiSubsystem::GetProfileLoadout(
	FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return QueueRequest(TEXT("GET"), TEXT("/v1/profile/loadout"), nullptr,
		ECredentialScope::Player, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetGameplayCatalog(
	FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return QueueRequest(TEXT("GET"), TEXT("/v1/catalog/gameplay"), nullptr,
		ECredentialScope::Player, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetRaidMapChoices(
	FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return QueueRequest(TEXT("GET"), TEXT("/v1/catalog/raids"), nullptr,
		ECredentialScope::Player, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::SaveProfileLoadout(
	const FString& ExpectedAccountId,
	const int64 ExpectedRevision,
	const FString& ExpectedCatalogVersion,
	const TArray<FProximaGameApiLoadoutSlot>& Slots,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (ExpectedRevision < 0 || ExpectedRevision > 9007199254740991LL || Slots.Num() > 128 ||
		!IsValidServiceId(ExpectedAccountId) || !IsValidServiceId(ExpectedCatalogVersion))
	{
		OutFailureReason = TEXT("Loadout revision, account identity, or slot count is invalid.");
		return false;
	}

	TSharedPtr<FJsonObject> Body = MakeObject();
	Body->SetNumberField(TEXT("expected_revision"), static_cast<double>(ExpectedRevision));
	Body->SetStringField(TEXT("expected_account_id"), ExpectedAccountId);
	Body->SetStringField(TEXT("expected_catalog_version"), ExpectedCatalogVersion);
	TArray<TSharedPtr<FJsonValue>> SlotValues;
	TSet<FName> SlotIds;
	TSet<FGuid> ItemIds;
	for (const FProximaGameApiLoadoutSlot& Slot : Slots)
	{
		if (Slot.SlotId.IsNone() || !Slot.InstanceId.IsValid() ||
			SlotIds.Contains(Slot.SlotId) || ItemIds.Contains(Slot.InstanceId))
		{
			OutFailureReason = TEXT("Loadout contains an invalid or duplicate slot/item binding.");
			return false;
		}
		SlotIds.Add(Slot.SlotId);
		ItemIds.Add(Slot.InstanceId);

		TSharedPtr<FJsonObject> SlotObject = MakeObject();
		SlotObject->SetStringField(TEXT("slot_id"), Slot.SlotId.ToString());
		SlotObject->SetStringField(TEXT("instance_id"), Slot.InstanceId.ToString(EGuidFormats::DigitsLower));
		SlotValues.Add(MakeShared<FJsonValueObject>(SlotObject));
	}
	Body->SetArrayField(TEXT("slots"), SlotValues);

	FProximaGameApiCompletion ValidatedCompletion = FProximaGameApiCompletion::CreateLambda(
		[Completion = MoveTemp(Completion), ExpectedAccountId](const FProximaGameApiResponse& Response)
		{
			FProximaGameApiResponse Validated = Response;
			if (Validated.bSucceeded)
			{
				bool bOk = false;
				FString AccountId;
				if (!Validated.Body.IsValid() ||
					!Validated.Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
					!GetStringField(Validated.Body, TEXT("account_id"), AccountId) ||
					AccountId != ExpectedAccountId)
				{
					SetError(Validated, FName(TEXT("ACCOUNT_IDENTITY_MISMATCH")),
						TEXT("Loadout save response did not match the authenticated account."), false,
						Response.HttpStatus);
				}
			}
			if (Completion.IsBound())
			{
				Completion.Execute(Validated);
			}
		});

	return QueueRequest(TEXT("PUT"), TEXT("/v1/profile/loadout"), Body,
		ECredentialScope::Player, MoveTemp(ValidatedCompletion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetMissionProviderViews(
	FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return QueueRequest(TEXT("GET"), TEXT("/v1/missions/provider-views"), nullptr,
		ECredentialScope::Player, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetProfileSecurityIncidents(
	FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return QueueRequest(TEXT("GET"), TEXT("/v1/profile/security-incidents"), nullptr,
		ECredentialScope::Player, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::TryDecodeSecurityProbation(
	const TSharedPtr<FJsonObject>& Body,
	FProximaSecurityProbationState& OutState)
{
	OutState = FProximaSecurityProbationState();
	if (!Body.IsValid())
	{
		return false;
	}

	const TSharedPtr<FJsonObject>* ProbationObject = nullptr;
	if (!Body->TryGetObjectField(TEXT("security_probation"), ProbationObject) || !ProbationObject || !ProbationObject->IsValid())
	{
		if (!Body->TryGetObjectField(TEXT("probation"), ProbationObject) || !ProbationObject || !ProbationObject->IsValid())
		{
			return false;
		}
	}

	const TSharedPtr<FJsonObject>& Probation = *ProbationObject;
	bool bActive = false;
	if (Probation->TryGetBoolField(TEXT("active"), bActive))
	{
		OutState.bActive = bActive;
	}
	if (Probation->TryGetStringField(TEXT("status"), OutState.Status))
	{
		if (!Probation->HasTypedField<EJson::Boolean>(TEXT("active")))
		{
			OutState.bActive = OutState.Status.Equals(TEXT("ACTIVE"), ESearchCase::IgnoreCase);
		}
	}
	Probation->TryGetStringField(TEXT("consequence_id"), OutState.ConsequenceId);
	Probation->TryGetStringField(TEXT("effect"), OutState.Effect);
	if (!Probation->TryGetStringField(TEXT("recovery_requirement"), OutState.RecoveryRequirement))
	{
		Probation->TryGetStringField(TEXT("recovery_condition"), OutState.RecoveryRequirement);
	}
	return true;
}

bool UProximaGameApiSubsystem::TryDecodeMissionAvailability(
	const TSharedPtr<FJsonObject>& MissionObject,
	FProximaMissionAvailability& OutAvailability)
{
	OutAvailability = FProximaMissionAvailability();
	if (!MissionObject.IsValid() || !MissionObject->TryGetStringField(TEXT("mission_id"), OutAvailability.MissionId) ||
		OutAvailability.MissionId.IsEmpty())
	{
		return false;
	}
	bool bAvailable = true;
	if (MissionObject->TryGetBoolField(TEXT("available"), bAvailable))
	{
		OutAvailability.bAvailable = bAvailable;
	}
	MissionObject->TryGetStringField(TEXT("unavailable_reason"), OutAvailability.UnavailableReason);
	return true;
}

bool UProximaGameApiSubsystem::AcceptMission(
	const FString& MissionId,
	const FString& ExpectedAccountId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (!IsValidServiceId(MissionId) || !IsValidServiceId(ExpectedAccountId) ||
		!IsValidServiceId(IdempotencyKey))
	{
		OutFailureReason = TEXT("Mission ID, expected account ID, or idempotency key is invalid.");
		return false;
	}

	TSharedPtr<FJsonObject> Body = MakeObject();
	Body->SetNumberField(TEXT("schema_version"), 1);
	Body->SetStringField(TEXT("idempotency_key"), IdempotencyKey);
	Body->SetStringField(TEXT("expected_account_id"), ExpectedAccountId);
	FProximaGameApiCompletion ValidatedCompletion = FProximaGameApiCompletion::CreateLambda(
		[Completion = MoveTemp(Completion), ExpectedAccountId, MissionId](const FProximaGameApiResponse& Response)
		{
			FProximaGameApiResponse Validated = Response;
			if (Validated.bSucceeded)
			{
				bool bOk = false;
				FString AccountId;
				FString AcceptedMissionId;
				if (!Validated.Body.IsValid() ||
					!Validated.Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
					!GetStringField(Validated.Body, TEXT("account_id"), AccountId) ||
					AccountId != ExpectedAccountId ||
					!GetStringField(Validated.Body, TEXT("mission_id"), AcceptedMissionId) ||
					AcceptedMissionId != MissionId)
				{
					SetError(Validated, FName(TEXT("ACCOUNT_OR_MISSION_MISMATCH")),
						TEXT("Mission acceptance response did not match the authenticated account and request."), false,
						Response.HttpStatus);
				}
			}
			if (Completion.IsBound())
			{
				Completion.Execute(Validated);
			}
		});
	return QueueRequest(
		TEXT("POST"),
		FString::Printf(TEXT("/v1/missions/%s/accept"), *MissionId),
		Body,
		ECredentialScope::Player,
		MoveTemp(ValidatedCompletion),
		OutFailureReason);
}

bool UProximaGameApiSubsystem::RequestRaidAdmission(
	const FString& RaidId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason,
	TFunction<bool()> IsStillWanted)
{
	OutFailureReason.Reset();
	if (!IsValidServiceId(RaidId) || !IsValidServiceId(IdempotencyKey) ||
		!IsLocalListenServerMode() || LocalRaidAdmissionIdempotencyKey != IdempotencyKey ||
		LocalRaidTravelMapId.IsNone())
	{
		OutFailureReason = TEXT("Raid admission requires the current local startup idempotency key and travel context.");
		return false;
	}
	if (IsStillWanted && !IsStillWanted())
	{
		OutFailureReason = TEXT("Raid startup no longer wants this admission request.");
		return false;
	}

	TSharedPtr<FJsonObject> Body = MakeObject();
	Body->SetNumberField(TEXT("schema_version"), 1);
	Body->SetStringField(TEXT("idempotency_key"), IdempotencyKey);
	TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	return QueueRequest(TEXT("GET"), FString::Printf(TEXT("/v1/raids/%s/admission"), *RaidId),
		nullptr, ECredentialScope::Server, FProximaGameApiCompletion::CreateLambda(
			[WeakThis, RaidId, IdempotencyKey, Body, Completion,
				IsStillWanted = MoveTemp(IsStillWanted)](const FProximaGameApiResponse& Existing)
			{
				UProximaGameApiSubsystem* Api = WeakThis.Get();
				if (!Api) return;
				const TFunction<bool()> IsAdmissionStillWanted = [WeakThis, IdempotencyKey, IsStillWanted]()
				{
					const UProximaGameApiSubsystem* CurrentApi = WeakThis.Get();
					return CurrentApi &&
						CurrentApi->LocalRaidAdmissionIdempotencyKey == IdempotencyKey &&
						!CurrentApi->LocalRaidTravelMapId.IsNone() &&
						(!IsStillWanted || IsStillWanted());
				};
				const bool bStillCurrent = IsAdmissionStillWanted();
				if (!bStillCurrent)
				{
					FProximaGameApiResponse Cancelled;
					Cancelled.ErrorCode = FName(TEXT("ADMISSION_REQUEST_CANCELLED"));
					Cancelled.ErrorMessage = TEXT("Startup ended before the admission lookup completed; no admission POST was sent.");
					Completion.ExecuteIfBound(Cancelled);
					return;
				}
				if (Existing.bSucceeded)
				{
					FProximaGameApiResponse Resumed = Existing;
					Resumed.bResumedAdmission = true;
					Completion.ExecuteIfBound(Resumed);
					return;
				}
				if (Existing.HttpStatus != 404 || Existing.ErrorCode != FName(TEXT("ADMISSION_NOT_FOUND")))
				{
					Completion.ExecuteIfBound(Existing);
					return;
				}
				// Recheck immediately before the side-effecting POST; the lookup can outlive startup.
				ContinueAdmissionAfterLookup(IsAdmissionStillWanted, [Api, RaidId, Body, Completion]()
				{
					FString Failure;
					if (!Api->QueueRequest(TEXT("POST"), FString::Printf(TEXT("/v1/raids/%s/admission"), *RaidId),
						Body, ECredentialScope::Server, Completion, Failure))
					{
						FProximaGameApiResponse Rejected;
						Rejected.ErrorCode = FName(TEXT("ADMISSION_REQUEST_UNAVAILABLE"));
						Rejected.ErrorMessage = Failure;
						Rejected.bRetryable = true;
						Completion.ExecuteIfBound(Rejected);
					}
				}, Completion);
			}), OutFailureReason);
}

void UProximaGameApiSubsystem::ContinueAdmissionAfterLookup(
	const TFunction<bool()>& IsStillWanted,
	TFunction<void()> QueuePost,
	FProximaGameApiCompletion Completion)
{
	if (!IsStillWanted || !IsStillWanted())
	{
		FProximaGameApiResponse Cancelled;
		Cancelled.ErrorCode = FName(TEXT("ADMISSION_REQUEST_CANCELLED"));
		Cancelled.ErrorMessage = TEXT("Startup ended before admission creation; no admission POST was sent.");
		Completion.ExecuteIfBound(Cancelled);
		return;
	}

	if (QueuePost)
	{
		QueuePost();
	}
}

bool UProximaGameApiSubsystem::RequestNpcDeath(
	const FString& RaidId,
	const FProximaNpcDeathEvent& Event,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (!IsValidServiceId(RaidId) || !Event.IsValid() ||
		!Event.WeaponInstanceId.IsValid() || Event.WeaponDefinitionId.IsNone() ||
		Event.FinalDamageSource.IsNone())
	{
		OutFailureReason = TEXT("NPC death event or trusted combat identity is invalid.");
		return false;
	}

	TSharedPtr<FJsonObject> Victim = MakeObject();
	Victim->SetStringField(TEXT("entity_id"), Event.VictimEntityId.ToString(EGuidFormats::DigitsLower));
	Victim->SetStringField(TEXT("role"), Event.VictimRole == EProximaNpcRole::Combatant
		? TEXT("Combatant") : TEXT("Civilian"));

	TSharedPtr<FJsonObject> Weapon = MakeObject();
	Weapon->SetStringField(TEXT("instance_id"), Event.WeaponInstanceId.ToString(EGuidFormats::DigitsLower));
	Weapon->SetStringField(TEXT("definition_id"), Event.WeaponDefinitionId.ToString());

	TSharedPtr<FJsonObject> Body = MakeObject();
	Body->SetNumberField(TEXT("schema_version"), 1);
	Body->SetStringField(TEXT("event_id"), Event.EventId.ToString(EGuidFormats::DigitsLower));
	Body->SetStringField(TEXT("raid_instance_id"), Event.RaidInstanceId.ToString(EGuidFormats::DigitsLower));
	Body->SetObjectField(TEXT("victim"), Victim);
	if (Event.InstigatorPlayerId.IsValid())
	{
		Body->SetStringField(TEXT("instigator_player_id"), Event.InstigatorPlayerId.Value);
	}
	else
	{
		Body->SetField(TEXT("instigator_player_id"), MakeShared<FJsonValueNull>());
	}
	Body->SetObjectField(TEXT("weapon"), Weapon);
	Body->SetNumberField(TEXT("damage"), Event.Damage);
	Body->SetStringField(TEXT("final_damage_source"), Event.FinalDamageSource.ToString());
	TArray<TSharedPtr<FJsonValue>> EquipmentItems;
	for (const FProximaInventoryItem& Item : Event.EquipmentItems)
	{
		TSharedPtr<FJsonObject> EquipmentItem = MakeObject();
		EquipmentItem->SetNumberField(TEXT("schemaVersion"), 1);
		EquipmentItem->SetStringField(TEXT("instanceId"), Item.InstanceId.ToString(EGuidFormats::DigitsLower));
		EquipmentItem->SetStringField(TEXT("definitionId"), Item.DefinitionId.ToString());
		EquipmentItem->SetNumberField(TEXT("quantity"), Item.Quantity);
		TSharedPtr<FJsonObject> Provenance = MakeObject();
		Provenance->SetStringField(TEXT("raidInstanceId"), Item.RaidInstanceId.ToString(EGuidFormats::DigitsLower));
		Provenance->SetStringField(TEXT("source"), Item.ProvenanceSource.ToString());
		TArray<TSharedPtr<FJsonValue>> History;
		for (const FGuid& OperationId : Item.TransferHistory)
		{
			History.Add(MakeShared<FJsonValueString>(OperationId.ToString(EGuidFormats::DigitsLower)));
		}
		Provenance->SetArrayField(TEXT("transferHistory"), History);
		EquipmentItem->SetObjectField(TEXT("provenance"), Provenance);
		EquipmentItems.Add(MakeShared<FJsonValueObject>(EquipmentItem));
	}
	Body->SetArrayField(TEXT("equipment_items"), EquipmentItems);
	if (!Completion.IsBound() || !PrepareNpcDeathOutbox(RaidId, Body, OutFailureReason))
	{
		return false;
	}
	return RetryNpcDeathOutbox(RaidId, Event.RaidInstanceId, Event.EventId,
		MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::OpenWorldLootSource(const FString& RaidId, const FString& LootId,
	const FString& IdempotencyKey, FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	if (!IsValidServiceId(RaidId) || !IsValidServiceId(LootId) || !IsValidServiceId(IdempotencyKey) ||
		!Completion.IsBound())
	{
		OutFailureReason = TEXT("World loot requires a catalog source and stable admission-bound operation key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeObject();
	Body->SetNumberField(TEXT("schema_version"), 1);
	Body->SetStringField(TEXT("idempotency_key"), IdempotencyKey);
	return QueueRequest(TEXT("POST"),
		FString::Printf(TEXT("/v1/raids/%s/loot-sources/%s/open"), *RaidId, *LootId),
		Body, ECredentialScope::Server, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::ClaimLootCustodyItem(
	const FString& RaidId,
	const FString& CustodyId,
	const FProximaParticipantId& ParticipantId,
	const FGuid& OperationId,
	const uint64 ExpectedRevision,
	const FGuid& SourceContainerId,
	const FGuid& DestinationContainerId,
	const FProximaInventoryItem& Item,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (!IsInGameThread() || !GetWorld() || !GetWorld()->GetAuthGameMode() ||
		!IsValidServiceId(RaidId) || !IsValidServiceId(CustodyId) ||
		!IsValidServiceId(ParticipantId.Value) || !OperationId.IsValid() ||
		ExpectedRevision < 1 || ExpectedRevision >= 9007199254740991ULL ||
		!SourceContainerId.IsValid() || !DestinationContainerId.IsValid() ||
		SourceContainerId == DestinationContainerId ||
		!Item.InstanceId.IsValid() || !Item.RaidInstanceId.IsValid() ||
		Item.DefinitionId.IsNone() || Item.Quantity < 1 ||
		(Item.ProvenanceSource.ToString() != TEXT("NpcEquipment") &&
			Item.ProvenanceSource.ToString() != TEXT("WorldLoot")) ||
		Item.TransferHistory.Num() != 1 || Item.TransferHistory[0] != OperationId ||
		!Completion.IsBound())
	{
		OutFailureReason = TEXT("Durable loot claim requires admitted identity, valid custody/revision, containers, and exact operation provenance.");
		return false;
	}

	TSharedPtr<FJsonObject> Body = MakeObject();
	Body->SetNumberField(TEXT("schema_version"), 1);
	Body->SetStringField(TEXT("operation_id"), OperationId.ToString(EGuidFormats::DigitsLower));
	Body->SetStringField(TEXT("participant_id"), ParticipantId.Value);
	Body->SetNumberField(TEXT("expected_revision"), static_cast<double>(ExpectedRevision));
	Body->SetStringField(TEXT("source_container_id"), SourceContainerId.ToString(EGuidFormats::DigitsLower));
	Body->SetStringField(TEXT("destination_container_id"), DestinationContainerId.ToString(EGuidFormats::DigitsLower));
	Body->SetObjectField(TEXT("item"), SerializeNpcEquipmentItem(Item));
	const FString CustodyRoute = Item.ProvenanceSource.ToString() == TEXT("WorldLoot")
		? TEXT("loot-custodies") : TEXT("corpses");
	FString JournalPath;
	if (!PrepareLootClaimJournal(RaidId, CustodyRoute, CustodyId, Body, JournalPath, OutFailureReason)) return false;
	TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	FProximaGameApiCompletion ValidatedCompletion = FProximaGameApiCompletion::CreateLambda(
		[WeakThis, JournalPath, CustodyId, OperationId, ExpectedRevision, SourceContainerId, DestinationContainerId, Item,
			Completion = MoveTemp(Completion)](const FProximaGameApiResponse& Response) mutable
		{
			FProximaGameApiResponse Validated = Response;
			if (Validated.bSucceeded)
			{
				if (!IsCommittedNpcClaimReceipt(Response.Body, CustodyId, OperationId, ExpectedRevision,
					SourceContainerId, DestinationContainerId, Item))
				{
					SetError(Validated, FName(TEXT("CORPSE_CLAIM_RECEIPT_INVALID")),
						TEXT("Loot custody provider returned no matching committed receipt; retry the same operation."), true,
						Response.HttpStatus);
				}
				else if (!WeakThis.IsValid() || !WeakThis->StoreLootClaimReceipt(JournalPath, Response.Body))
				{
					SetError(Validated, FName(TEXT("LOOT_COMMIT_JOURNAL_UNCERTAIN")),
						TEXT("Service committed, but the local receipt could not be persisted. Recover the same operation."), true,
						Response.HttpStatus);
				}
			}
			else if ((Response.HttpStatus == 400 || Response.HttpStatus == 409) && WeakThis.IsValid())
			{
				WeakThis->RecordLootClaimConflict(JournalPath, Response.ErrorCode);
			}
			Completion.ExecuteIfBound(Validated);
		});
	TSharedPtr<FJsonObject> Registration = MakeObject();
	Registration->SetNumberField(TEXT("schema_version"), 1);
	Registration->SetStringField(TEXT("source_kind"), Item.ProvenanceSource.ToString());
	Registration->SetStringField(TEXT("custody_id"), CustodyId);
	Registration->SetObjectField(TEXT("request"), Body);
	return QueueRequest(TEXT("POST"),
		FString::Printf(TEXT("/v1/raids/%s/participants/%s/loot-operations"), *RaidId, *ParticipantId.Value),
		Registration, ECredentialScope::Server,
		FProximaGameApiCompletion::CreateLambda(
			[WeakThis, RaidId, CustodyRoute, CustodyId, ParticipantId, OperationId, Item, Body,
				ValidatedCompletion](const FProximaGameApiResponse& Registered)
			{
				UProximaGameApiSubsystem* Api = WeakThis.Get();
				if (!Api) return;
				FString Failure;
				if (!Registered.bSucceeded || !Api->ImportLootOperationEnvelope(Registered.Body, RaidId,
					Item.RaidInstanceId, ParticipantId, OperationId, Failure))
				{
					FProximaGameApiResponse Uncertain = Registered;
					if (Registered.bSucceeded)
						SetError(Uncertain, FName(TEXT("LOOT_REGISTRATION_INVALID")), Failure, true);
					ValidatedCompletion.ExecuteIfBound(Uncertain);
					return;
				}
				if (!Api->QueueRequest(TEXT("POST"),
					FString::Printf(TEXT("/v1/raids/%s/%s/%s/claims"), *RaidId, *CustodyRoute, *CustodyId),
					Body, ECredentialScope::Server, ValidatedCompletion, Failure))
				{
					FProximaGameApiResponse Uncertain;
					SetError(Uncertain, FName(TEXT("LOOT_CLAIM_UNAVAILABLE")), Failure, true);
					ValidatedCompletion.ExecuteIfBound(Uncertain);
				}
			}), OutFailureReason);
}

bool UProximaGameApiSubsystem::IsCommittedNpcClaimReceipt(
	const TSharedPtr<FJsonObject>& Receipt,
	const FString& CustodyId,
	const FGuid& OperationId,
	const uint64 ExpectedRevision,
	const FGuid& SourceContainerId,
	const FGuid& DestinationContainerId,
	const FProximaInventoryItem& Item)
{
	bool bOk = false;
	bool bReplayed = false;
	FString Status;
	FString ReturnedOperationId;
	FString ReturnedCustodyId;
	FString ReturnedSourceId;
	FString ReturnedDestinationId;
	double Revision = 0.0;
	const TSharedPtr<FJsonObject>* ReturnedItem = nullptr;
	return Receipt.IsValid() && Receipt->Values.Num() == 9 &&
		Receipt->TryGetBoolField(TEXT("ok"), bOk) && bOk &&
		Receipt->TryGetBoolField(TEXT("replayed"), bReplayed) &&
		Receipt->TryGetStringField(TEXT("status"), Status) && Status == TEXT("Committed") &&
		Receipt->TryGetStringField(TEXT("operation_id"), ReturnedOperationId) &&
		ReturnedOperationId == OperationId.ToString(EGuidFormats::DigitsLower) &&
		Receipt->TryGetStringField(TEXT("custody_id"), ReturnedCustodyId) && ReturnedCustodyId == CustodyId &&
		Receipt->TryGetStringField(TEXT("source_container_id"), ReturnedSourceId) &&
		ReturnedSourceId == SourceContainerId.ToString(EGuidFormats::DigitsLower) &&
		Receipt->TryGetStringField(TEXT("destination_container_id"), ReturnedDestinationId) &&
		ReturnedDestinationId == DestinationContainerId.ToString(EGuidFormats::DigitsLower) &&
		Receipt->HasTypedField<EJson::Number>(TEXT("committed_custody_revision")) &&
		Receipt->TryGetNumberField(TEXT("committed_custody_revision"), Revision) &&
		FMath::IsFinite(Revision) && Revision > static_cast<double>(ExpectedRevision) &&
		Revision <= 9007199254740991.0 && FMath::FloorToDouble(Revision) == Revision &&
		Receipt->TryGetObjectField(TEXT("item"), ReturnedItem) && ReturnedItem &&
		MatchesNpcEquipmentItem(*ReturnedItem, Item);
}

bool UProximaGameApiSubsystem::SubmitRaidExtraction(
	const FString& RaidId,
	const FProximaRaidResult& Result,
	const TArray<FProximaInventoryItem>& Items,
	const TMap<FGuid, TSharedPtr<FJsonObject>>& ProvenanceOverrides,
	const TSharedPtr<FJsonObject>& Attestation,
	UProximaInventoryComponent* FencedInventory,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (!IsValidServiceId(RaidId) || !Result.RaidInstanceId.IsValid() ||
		!Result.ParticipantId.IsValid() || Result.Outcome != EProximaRaidOutcome::Extracted ||
		!Result.IdempotencyKey.IsValid() || !IsValidServiceId(Result.LootSnapshotRef) ||
		Result.FinalizedSequence < 0 || Items.Num() > 128)
	{
		OutFailureReason = TEXT("Extraction result or loot snapshot identity is invalid.");
		return false;
	}

	const bool bLocalMode = IsLocalListenServerMode();
	const bool bDedicatedMode = IsDedicatedServerMode();
	if (!bLocalMode || bDedicatedMode || !FencedInventory || !Completion.IsBound())
	{
		OutFailureReason = TEXT("Journaled extraction requires a local authoritative server and a prepared inventory fence.");
		return false;
	}

	TSharedPtr<FJsonObject> ResultObject = MakeObject();
	ResultObject->SetNumberField(TEXT("schemaVersion"), Result.SchemaVersion);
	ResultObject->SetNumberField(TEXT("resultVersion"), Result.ResultVersion);
	ResultObject->SetStringField(TEXT("raidInstanceId"), Result.RaidInstanceId.Value);
	ResultObject->SetStringField(TEXT("participantId"), Result.ParticipantId.Value);
	ResultObject->SetStringField(TEXT("outcome"), TEXT("Extracted"));
	ResultObject->SetStringField(TEXT("reason"), Result.Reason);
	ResultObject->SetStringField(TEXT("lootSnapshotRef"), Result.LootSnapshotRef);
	ResultObject->SetNumberField(TEXT("finalizedSequence"), Result.FinalizedSequence);
	ResultObject->SetStringField(TEXT("idempotencyKey"), Result.IdempotencyKey.Value);

	TSharedPtr<FJsonObject> Snapshot = MakeObject();
	Snapshot->SetNumberField(TEXT("schemaVersion"), 1);
	Snapshot->SetNumberField(TEXT("snapshotVersion"), 1);
	Snapshot->SetStringField(TEXT("reference"), Result.LootSnapshotRef);
	Snapshot->SetStringField(TEXT("raidInstanceId"), Result.RaidInstanceId.Value);
	Snapshot->SetStringField(TEXT("participantId"), Result.ParticipantId.Value);
	Snapshot->SetNumberField(TEXT("finalizedSequence"), Result.FinalizedSequence);

	FGuid RaidInstanceGuid;
	if (!Result.RaidInstanceId.TryToGuid(RaidInstanceGuid))
	{
		OutFailureReason = TEXT("Extraction raid instance ID is not a canonical GUID.");
		return false;
	}

	TArray<TSharedPtr<FJsonValue>> ItemValues;
	TSet<FGuid> SeenItemIds;
	for (const FProximaInventoryItem& Item : Items)
	{
		if (!Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() || Item.Quantity <= 0 ||
			Item.RaidInstanceId != RaidInstanceGuid || SeenItemIds.Contains(Item.InstanceId))
		{
			OutFailureReason = TEXT("Extraction snapshot contains an invalid, duplicate, or foreign-raid item.");
			return false;
		}
		SeenItemIds.Add(Item.InstanceId);

		TSharedPtr<FJsonObject> ItemObject = MakeObject();
		ItemObject->SetNumberField(TEXT("schemaVersion"), 1);
		ItemObject->SetStringField(TEXT("instanceId"), Item.InstanceId.ToString(EGuidFormats::DigitsLower));
		ItemObject->SetStringField(TEXT("definitionId"), Item.DefinitionId.ToString());
		ItemObject->SetNumberField(TEXT("quantity"), Item.Quantity);

		TSharedPtr<FJsonObject> Provenance;
		if (const TSharedPtr<FJsonObject>* ExistingProvenance = ProvenanceOverrides.Find(Item.InstanceId);
			ExistingProvenance && ExistingProvenance->IsValid())
		{
			FString ProvenanceRaidId;
			if (!(*ExistingProvenance)->TryGetStringField(TEXT("raidInstanceId"), ProvenanceRaidId) ||
				!IsValidServiceId(ProvenanceRaidId))
			{
				OutFailureReason = TEXT("Admitted item provenance is invalid.");
				return false;
			}
			Provenance = *ExistingProvenance;
		}
		else
		{
			Provenance = MakeObject();
			Provenance->SetStringField(TEXT("raidInstanceId"), Result.RaidInstanceId.Value);
			Provenance->SetStringField(TEXT("source"), Item.ProvenanceSource.ToString());
			TArray<TSharedPtr<FJsonValue>> TransferHistory;
			for (const FGuid& TransferId : Item.TransferHistory)
			{
				if (!TransferId.IsValid())
				{
					OutFailureReason = TEXT("Extraction snapshot contains invalid transfer provenance.");
					return false;
				}
				TransferHistory.Add(MakeShared<FJsonValueString>(TransferId.ToString(EGuidFormats::DigitsLower)));
			}
			Provenance->SetArrayField(TEXT("transferHistory"), TransferHistory);
		}
		ItemObject->SetObjectField(TEXT("provenance"), Provenance);
		ItemValues.Add(MakeShared<FJsonValueObject>(ItemObject));
	}
	Snapshot->SetArrayField(TEXT("items"), ItemValues);

	TSharedPtr<FJsonObject> Body = MakeObject();
	Body->SetNumberField(TEXT("schema_version"), 1);
	Body->SetObjectField(TEXT("result"), ResultObject);
	Body->SetObjectField(TEXT("snapshot"), Snapshot);
	if (bDedicatedMode)
	{
		Body->SetObjectField(TEXT("attestation"), Attestation);
	}

	FString Serialized;
	FGuid Operation;
	if (!FGuid::ParseExact(Result.IdempotencyKey.Value, EGuidFormats::DigitsLower, Operation) ||
		!Operation.IsValid() || Operation.ToString(EGuidFormats::DigitsLower) != Result.IdempotencyKey.Value ||
		!FJsonSerializer::Serialize(Body.ToSharedRef(), TJsonWriterFactory<>::Create(&Serialized)))
	{
		OutFailureReason = TEXT("Extraction operation identity or serialization is invalid.");
		return false;
	}
	FTCHARToUTF8 Utf8(*Serialized);
	TArray<uint8> Bytes;
	Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	if (!PrepareExtractionJournal(RaidId, Operation, Bytes, OutFailureReason) ||
		!FencedInventory->BindInventoryMutationFenceRequestOnServer(Operation, Bytes) ||
		!FencedInventory->MarkInventoryMutationFenceSubmittedOnServer(Operation))
	{
		if (OutFailureReason.IsEmpty()) OutFailureReason = TEXT("Extraction fence could not bind the persisted request.");
		return false;
	}
	return RetryJournaledExtraction(RaidId, Operation, FencedInventory, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::QueueRequest(
	const FString& Method,
	const FString& Path,
	const TSharedPtr<FJsonObject>& RequestBody,
	const ECredentialScope CredentialScope,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	TArray<uint8> Bytes;
	if (RequestBody.IsValid())
	{
		FString SerializedBody;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&SerializedBody);
		if (!FJsonSerializer::Serialize(RequestBody.ToSharedRef(), Writer))
		{
			OutFailureReason = TEXT("Could not serialize service request.");
			return false;
		}
		FTCHARToUTF8 Utf8(*SerializedBody);
		Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	}
	return QueueBytesRequest(Method, Path, RequestBody.IsValid() ? &Bytes : nullptr,
		CredentialScope, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::QueueBytesRequest(
	const FString& Method,
	const FString& Path,
	const TArray<uint8>* RequestBytes,
	const ECredentialScope CredentialScope,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	OutFailureReason.Reset();
	if (!Completion.IsBound())
	{
		OutFailureReason = TEXT("A completion handler is required.");
		return false;
	}
	if (CredentialScope == ECredentialScope::Server)
	{
		const UWorld* World = GetWorld();
		const FString ConfiguredMode = EnvironmentValue(TEXT("PROXIMA_SERVICE_MODE"));
		const bool bLocalServerWorld = World &&
			(World->GetNetMode() == NM_ListenServer || World->GetNetMode() == NM_Standalone) &&
			!IsRunningDedicatedServer() &&
			FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid"));
		const bool bDedicatedServerWorld = World && World->GetNetMode() == NM_DedicatedServer &&
			IsRunningDedicatedServer();
		if ((ConfiguredMode == TEXT("local-listen-server") && !bLocalServerWorld) ||
			(ConfiguredMode == TEXT("dedicated-server") && !bDedicatedServerWorld))
		{
			OutFailureReason = TEXT("Server service credentials may only be used by the explicitly configured authoritative server process.");
			return false;
		}
	}

	FString BaseUrl;
	FString BearerToken;
	if (!ResolveServiceConfiguration(CredentialScope, BaseUrl, BearerToken, OutFailureReason))
	{
		return false;
	}

	const FString CorrelationId = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(BaseUrl + Path);
	Request->SetVerb(Method);
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *BearerToken));
	Request->SetHeader(TEXT("X-Correlation-Id"), CorrelationId);
	Request->SetTimeout(15.0f);
	if (RequestBytes)
	{
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetContent(*RequestBytes);
	}

	Request->OnProcessRequestComplete().BindLambda(
		[Completion = MoveTemp(Completion), CorrelationId](
			FHttpRequestPtr CompletedRequest, FHttpResponsePtr Response, const bool bConnectedSuccessfully)
		{
			FProximaGameApiResponse Result;
			Result.CorrelationId = CorrelationId;
			if (!bConnectedSuccessfully || !Response.IsValid())
			{
				SetError(Result, FName(TEXT("SERVICE_UNAVAILABLE")),
					TEXT("Could not connect to the configured game service."), true);
			}
			else
			{
				Result.HttpStatus = Response->GetResponseCode();
				Result.CorrelationId = Response->GetHeader(TEXT("X-Correlation-Id")).IsEmpty()
					? CorrelationId : Response->GetHeader(TEXT("X-Correlation-Id"));

				const FString ResponseText = Response->GetContentAsString();
				const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseText);
				if (!FJsonSerializer::Deserialize(Reader, Result.Body) || !Result.Body.IsValid())
				{
					SetError(Result, FName(TEXT("INVALID_SERVICE_RESPONSE")),
						TEXT("Game service returned a non-JSON response."), false, Result.HttpStatus);
				}
				else if (Result.HttpStatus < 200 || Result.HttpStatus >= 300)
				{
					const TSharedPtr<FJsonObject>* ErrorObjectField = nullptr;
					Result.Body->TryGetObjectField(TEXT("error"), ErrorObjectField);
					const TSharedPtr<FJsonObject> ErrorObject = ErrorObjectField ? *ErrorObjectField : nullptr;
					FString Code;
					FString Message;
					bool bRetryable = Result.HttpStatus >= 500;
					if (ErrorObject.IsValid())
					{
						GetStringField(ErrorObject, TEXT("code"), Code);
						GetStringField(ErrorObject, TEXT("message"), Message);
						ErrorObject->TryGetBoolField(TEXT("retryable"), bRetryable);
						GetStringField(ErrorObject, TEXT("correlation_id"), Result.CorrelationId);
					}
					SetError(Result,
						Code.IsEmpty() ? FName(TEXT("SERVICE_REQUEST_REJECTED")) : FName(*Code),
						Message.IsEmpty() ? TEXT("Game service rejected the request.") : Message,
						bRetryable, Result.HttpStatus);
				}
				else
				{
					Result.bSucceeded = true;
				}
			}

			if (Completion.IsBound())
			{
				Completion.Execute(Result);
			}
		});

	if (!Request->ProcessRequest())
	{
		OutFailureReason = TEXT("Game service request could not be queued.");
		return false;
	}
	return true;
}

bool UProximaGameApiSubsystem::ResolveServiceConfiguration(
	const ECredentialScope CredentialScope,
	FString& OutBaseUrl,
	FString& OutBearerToken,
	FString& OutFailureReason) const
{
	OutBaseUrl.Reset();
	OutBearerToken.Reset();
	const FString Mode = EnvironmentValue(TEXT("PROXIMA_SERVICE_MODE"));
	OutBaseUrl = EnvironmentValue(TEXT("PROXIMA_SERVICE_BASE_URL"));

	if (Mode == TEXT("local-listen-server"))
	{
		const FString LoopbackPrefix = TEXT("http://127.0.0.1:");
		const FString PortText = OutBaseUrl.StartsWith(LoopbackPrefix)
			? OutBaseUrl.Mid(LoopbackPrefix.Len()) : FString();
		int32 Port = 0;
		if (PortText.IsEmpty() || PortText.Contains(TEXT("/")) || PortText.Contains(TEXT("@")) ||
			PortText.Contains(TEXT("?")) || PortText.Contains(TEXT("#")) ||
			!LexTryParseString(Port, *PortText) || Port < 1 || Port > 65535)
		{
			OutFailureReason = TEXT("Local service requires an explicit http://127.0.0.1:<port> URL; no network fallback is permitted.");
			return false;
		}
		OutBearerToken = EnvironmentValue(CredentialScope == ECredentialScope::Player
			? TEXT("PROXIMA_LOCAL_PLAYER_TOKEN") : TEXT("PROXIMA_LOCAL_SERVER_TOKEN"));
	}
	else if (Mode == TEXT("dedicated-server"))
	{
		if (!OutBaseUrl.StartsWith(TEXT("https://")) ||
			OutBaseUrl.Contains(TEXT("@")) || OutBaseUrl.Contains(TEXT("?")) || OutBaseUrl.Contains(TEXT("#")))
		{
			OutFailureReason = TEXT("Dedicated service requires an explicit HTTPS base URL; local HTTP is not accepted.");
			return false;
		}
		if (CredentialScope == ECredentialScope::Player)
		{
			OutFailureReason = TEXT("No authenticated player credential provider is configured for this game process.");
			return false;
		}
		OutBearerToken = EnvironmentValue(TEXT("PROXIMA_DEDICATED_SERVER_TOKEN"));
	}
	else
	{
		OutFailureReason = TEXT("PROXIMA_SERVICE_MODE must explicitly select local-listen-server or dedicated-server.");
		return false;
	}

	if (OutBaseUrl.IsEmpty() || OutBearerToken.Len() < 32)
	{
		OutFailureReason = TEXT("Required service URL or mode-scoped credential is unavailable; the operation was not sent.");
		return false;
	}
	while (OutBaseUrl.EndsWith(TEXT("/")))
	{
		OutBaseUrl.LeftChopInline(1, EAllowShrinking::No);
	}
	return true;
}

bool UProximaGameApiSubsystem::IsValidServiceId(const FString& Value)
{
	if (Value.IsEmpty() || Value.Len() > 128)
	{
		return false;
	}
	for (const TCHAR Character : Value)
	{
		if (!FChar::IsAlnum(Character) && Character != TEXT('_') && Character != TEXT('.') &&
			Character != TEXT(':') && Character != TEXT('-'))
		{
			return false;
		}
	}
	return true;
}

FString UProximaGameApiSubsystem::GetLocalStateDirectory() const
{
	FString StateDirectory = EnvironmentValue(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"));
	if (StateDirectory.IsEmpty())
	{
		const FString LocalAppData = EnvironmentValue(TEXT("LOCALAPPDATA"));
		StateDirectory = LocalAppData.IsEmpty()
			? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Proxima"))
			: FPaths::Combine(LocalAppData, TEXT("Proxima"));
	}
	return StateDirectory;
}

bool UProximaGameApiSubsystem::LoadMissionAcceptIdempotencyKeys()
{
	bMissionAcceptanceJournalHealthy = true;
	const FString StatePath = FPaths::Combine(GetLocalStateDirectory(), TEXT("mission-acceptance-keys.json"));
	if (!FPaths::FileExists(StatePath))
	{
		return true;
	}

	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *StatePath))
	{
		bMissionAcceptanceJournalHealthy = false;
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	double SchemaVersion = 0.0;
	const TSharedPtr<FJsonObject>* Accounts = nullptr;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetNumberField(TEXT("schema_version"), SchemaVersion) || SchemaVersion != 1.0 ||
		!Root->TryGetObjectField(TEXT("accounts"), Accounts) || !Accounts || !Accounts->IsValid())
	{
		bMissionAcceptanceJournalHealthy = false;
		return false;
	}

	TMap<FString, TMap<FString, FString>> Loaded;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& AccountEntry : (*Accounts)->Values)
	{
		const TSharedPtr<FJsonObject> AccountOperations =
			AccountEntry.Value.IsValid() ? AccountEntry.Value->AsObject() : nullptr;
		if (!IsValidServiceId(AccountEntry.Key) || !AccountOperations.IsValid())
		{
			bMissionAcceptanceJournalHealthy = false;
			return false;
		}

		TMap<FString, FString> OperationKeys;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& OperationEntry : AccountOperations->Values)
		{
			FString Key;
			if (!IsValidServiceId(OperationEntry.Key) || !OperationEntry.Value.IsValid() ||
				!OperationEntry.Value->TryGetString(Key) || !IsValidServiceId(Key))
			{
				bMissionAcceptanceJournalHealthy = false;
				return false;
			}
			OperationKeys.Add(OperationEntry.Key, Key);
		}
		Loaded.Add(AccountEntry.Key, MoveTemp(OperationKeys));
	}

	MissionAcceptIdempotencyKeysByAccount = MoveTemp(Loaded);
	return true;
}

bool UProximaGameApiSubsystem::PersistMissionAcceptIdempotencyKeys() const
{
	const FString StateDirectory = GetLocalStateDirectory();
	if (!IFileManager::Get().MakeDirectory(*StateDirectory, true))
	{
		return false;
	}

	TSharedPtr<FJsonObject> Root = MakeObject();
	Root->SetNumberField(TEXT("schema_version"), 1);
	TSharedPtr<FJsonObject> Accounts = MakeObject();
	for (const TPair<FString, TMap<FString, FString>>& AccountEntry : MissionAcceptIdempotencyKeysByAccount)
	{
		TSharedPtr<FJsonObject> Operations = MakeObject();
		for (const TPair<FString, FString>& OperationEntry : AccountEntry.Value)
		{
			Operations->SetStringField(OperationEntry.Key, OperationEntry.Value);
		}
		Accounts->SetObjectField(AccountEntry.Key, Operations);
	}
	Root->SetObjectField(TEXT("accounts"), Accounts);

	FString Json;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	if (!FJsonSerializer::Serialize(Root.ToSharedRef(), Writer))
	{
		return false;
	}

	const FString StatePath = FPaths::Combine(StateDirectory, TEXT("mission-acceptance-keys.json"));
	const FString PendingPath = StatePath + TEXT(".pending");
	if (!FFileHelper::SaveStringToFile(Json, *PendingPath))
	{
		return false;
	}
	if (!IFileManager::Get().Move(*StatePath, *PendingPath, true, true))
	{
		IFileManager::Get().Delete(*PendingPath, false, true);
		return false;
	}
	return true;
}
