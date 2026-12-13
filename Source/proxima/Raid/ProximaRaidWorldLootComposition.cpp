#include "Raid/ProximaRaidWorldLootComposition.h"

#include "Core/ProximaGameApiSubsystem.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/SecureHash.h"
#include "Raid/ProximaGameMode.h"

namespace
{
	struct FSourcePlan
	{
		FString LootId;
		TWeakObjectPtr<ATargetPoint> Marker;
		TMap<FString, int32> AuthoredItems;
		FProximaWorldLootCustodySnapshot Snapshot;
	};

	struct FComposition
	{
		TWeakObjectPtr<AProximaGameMode> Mode;
		TWeakObjectPtr<UProximaGameApiSubsystem> Api;
		FName MapId;
		FGuid RaidId;
		FProximaParticipantId ParticipantId;
		FString AdmissionId;
		TArray<FSourcePlan> Sources;
		TSet<FGuid> CustodyIds;
		TSet<FGuid> ContainerIds;
		TSet<FGuid> ItemIds;
		int32 Next = 0;
		FProximaWorldLootCompositionCompletion Completion;
	};

	bool ReadGuid(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FGuid& Out)
	{
		FString Text;
		return Object.IsValid() && Object->TryGetStringField(Field, Text) &&
			FGuid::ParseExact(Text, EGuidFormats::DigitsLower, Out) && Out.IsValid() &&
			Out.ToString(EGuidFormats::DigitsLower) == Text;
	}

	bool ParseSourceSnapshot(const TSharedPtr<FJsonObject>& Body, FComposition& Context, FSourcePlan& Plan)
	{
		bool bOk = false, bReplay = false, bAvailable = false;
		FString LootId, Participant;
		double Revision = 0;
		FGuid RaidId;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Body.IsValid() || Body->Values.Num() != 10 ||
			!Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
			!Body->TryGetBoolField(TEXT("replayed"), bReplay) ||
			!Body->TryGetBoolField(TEXT("claim_available"), bAvailable) ||
			!Body->TryGetStringField(TEXT("loot_id"), LootId) || LootId != Plan.LootId ||
			!Body->TryGetStringField(TEXT("participant_id"), Participant) || Participant != Context.ParticipantId.Value ||
			!ReadGuid(Body, TEXT("raid_instance_id"), RaidId) || RaidId != Context.RaidId ||
			!ReadGuid(Body, TEXT("custody_id"), Plan.Snapshot.LootCustodyId) ||
			!ReadGuid(Body, TEXT("container_id"), Plan.Snapshot.ContainerId) ||
			Context.CustodyIds.Contains(Plan.Snapshot.LootCustodyId) ||
			Context.ContainerIds.Contains(Plan.Snapshot.ContainerId) ||
			!Body->HasTypedField<EJson::Number>(TEXT("snapshot_revision")) ||
			!Body->TryGetNumberField(TEXT("snapshot_revision"), Revision) ||
			!FMath::IsFinite(Revision) || Revision < 1 || Revision > 9007199254740991.0 ||
			FMath::FloorToDouble(Revision) != Revision ||
			!Body->TryGetArrayField(TEXT("items"), Items) || !Items ||
			Items->Num() > Plan.AuthoredItems.Num() || bAvailable != !Items->IsEmpty()) return false;
		Plan.Snapshot.RaidInstanceId = RaidId;
		Plan.Snapshot.SnapshotRevision = static_cast<uint64>(Revision);
		Plan.Snapshot.bClaimAvailable = bAvailable;
		Plan.Snapshot.Items.Reset();
		TSet<FGuid> ItemIds;
		TSet<FName> Definitions;
		for (const TSharedPtr<FJsonValue>& Value : *Items)
		{
			const TSharedPtr<FJsonObject> Item = Value.IsValid() ? Value->AsObject() : nullptr;
			const TSharedPtr<FJsonObject>* Provenance = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* History = nullptr;
			FString Definition, Source;
			double Version = 0, Quantity = 0;
			FGuid Origin;
			FProximaInventoryItem Entry;
			if (!Item.IsValid() || Item->Values.Num() != 5 ||
				!Item->HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
				!Item->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1 ||
				!ReadGuid(Item, TEXT("instanceId"), Entry.InstanceId) || ItemIds.Contains(Entry.InstanceId) ||
				Context.ItemIds.Contains(Entry.InstanceId) ||
				!Item->TryGetStringField(TEXT("definitionId"), Definition) ||
				!Item->HasTypedField<EJson::Number>(TEXT("quantity")) ||
				!Item->TryGetNumberField(TEXT("quantity"), Quantity) ||
				!FMath::IsFinite(Quantity) || Quantity < 1 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity ||
				!Item->TryGetObjectField(TEXT("provenance"), Provenance) || !Provenance || !Provenance->IsValid() ||
				(*Provenance)->Values.Num() != 3 ||
				!ReadGuid(*Provenance, TEXT("raidInstanceId"), Origin) || Origin != Context.RaidId ||
				!(*Provenance)->TryGetStringField(TEXT("source"), Source) || Source != TEXT("WorldLoot") ||
				!(*Provenance)->TryGetArrayField(TEXT("transferHistory"), History) || !History || !History->IsEmpty()) return false;
			Entry.DefinitionId = FName(*Definition);
			const int32* ExpectedQuantity = Plan.AuthoredItems.Find(Definition);
			if (!ExpectedQuantity || Quantity != *ExpectedQuantity || Definitions.Contains(Entry.DefinitionId)) return false;
			Entry.Quantity = static_cast<int32>(Quantity);
			Entry.RaidInstanceId = Context.RaidId;
			Entry.ProvenanceSource = FName(TEXT("WorldLoot"));
			Plan.Snapshot.Items.Add(Entry);
			ItemIds.Add(Entry.InstanceId);
			Definitions.Add(Entry.DefinitionId);
		}
		Context.CustodyIds.Add(Plan.Snapshot.LootCustodyId);
		Context.ContainerIds.Add(Plan.Snapshot.ContainerId);
		Context.ItemIds.Append(ItemIds);
		return true;
	}

	void Advance(const TSharedRef<FComposition>& Context)
	{
		AProximaGameMode* Mode = Context->Mode.Get();
		UProximaGameApiSubsystem* Api = Context->Api.Get();
		if (!Mode || !Mode->HasAuthority() || !Mode->GetWorld() || !Api)
		{
			Context->Completion.ExecuteIfBound(false, TEXT("Raid world disappeared while opening durable world loot."));
			return;
		}
		if (Context->Next >= Context->Sources.Num())
		{
			const TArray<FGuid> ItemIds = Context->ItemIds.Array();
			if (ItemIds.IsEmpty())
			{
				Context->Completion.ExecuteIfBound(true, FString());
				return;
			}
			FGuid ReservationId;
			if (!Mode->ReserveLootInstancesOnServer(Context->RaidId, ItemIds, ReservationId))
			{
				Context->Completion.ExecuteIfBound(false, TEXT("World loot item batch could not be reserved."));
				return;
			}
			TArray<AProximaLootSource*> Spawned;
			const auto Rollback = [&]()
			{
				for (AProximaLootSource* Source : Spawned) if (IsValid(Source)) Source->Destroy();
				Mode->RollbackLootInstanceReservationOnServer(ReservationId);
			};
			for (const FSourcePlan& Plan : Context->Sources)
			{
				if (!Plan.Snapshot.bClaimAvailable) continue;
				ATargetPoint* Marker = Plan.Marker.Get();
				FActorSpawnParameters Parameters;
				Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				AProximaLootSource* Source = Marker ? Mode->GetWorld()->SpawnActor<AProximaLootSource>(
					AProximaLootSource::StaticClass(), Marker->GetActorTransform(), Parameters) : nullptr;
				if (!Source || !Source->InitializeWorldLootFromDurableCustodySnapshotOnServer(Plan.Snapshot, ReservationId))
				{
					if (Source) Source->Destroy();
					Rollback();
					Context->Completion.ExecuteIfBound(false, TEXT("Durable world loot could not initialize; raid remains inactive."));
					return;
				}
				Source->Tags.Add(FName(*FString::Printf(TEXT("ShipLootSource.%s"), *Plan.LootId)));
				Spawned.Add(Source);
			}
			if (!Mode->CommitLootInstanceReservationOnServer(ReservationId))
			{
				Rollback();
				Context->Completion.ExecuteIfBound(false, TEXT("World loot item batch could not commit; raid remains inactive."));
				return;
			}
			Context->Completion.ExecuteIfBound(true, FString());
			return;
		}
		const int32 Index = Context->Next++;
		const FSourcePlan& Plan = Context->Sources[Index];
		const FString StableKey = FMD5::HashAnsiString(*(Context->AdmissionId + TEXT("|") + Plan.LootId));
		FString Failure;
		const bool bQueued = Api->OpenWorldLootSource(Context->MapId.ToString(), Plan.LootId, StableKey,
			FProximaGameApiCompletion::CreateLambda([Context, Index](const FProximaGameApiResponse& Response)
				{
					if (!Response.bSucceeded || !ParseSourceSnapshot(Response.Body, *Context, Context->Sources[Index]))
					{
						Context->Completion.ExecuteIfBound(false, TEXT("World loot custody response did not match its catalog source and admission."));
						return;
					}
					Advance(Context);
				}), Failure);
		if (!bQueued) Context->Completion.ExecuteIfBound(false, Failure);
	}
}

bool ProximaRaidServices::ComposeCatalogWorldLoot(AProximaGameMode* GameMode, UProximaGameApiSubsystem* Api,
	const TSharedPtr<FJsonObject>& Catalog, FName MapId, const FGuid& RaidId,
	const FProximaParticipantId& ParticipantId, const FString& AdmissionId,
	FProximaWorldLootCompositionCompletion Completion, FString& OutFailure)
{
	OutFailure = TEXT("World loot requires unique authored markers and the canonical server catalog.");
	const TArray<TSharedPtr<FJsonValue>>* Sources = nullptr;
	if (!IsValid(GameMode) || !GameMode->HasAuthority() || !GameMode->GetWorld() || !IsValid(Api) ||
		!Catalog.IsValid() || !RaidId.IsValid() || !ParticipantId.IsValid() || AdmissionId.IsEmpty() ||
		!Completion.IsBound() || !Catalog->TryGetArrayField(TEXT("loot_sources"), Sources) || !Sources) return false;
	const TSharedRef<FComposition> Context = MakeShared<FComposition>();
	Context->Mode = GameMode;
	Context->Api = Api;
	Context->MapId = MapId;
	Context->RaidId = RaidId;
	Context->ParticipantId = ParticipantId;
	Context->AdmissionId = AdmissionId;
	Context->Completion = Completion;
	TSet<FString> LootIds, MarkerIds;
	const FName LayoutTag(*FString::Printf(TEXT("ShipLayout.%s"), *MapId.ToString()));
	for (const TSharedPtr<FJsonValue>& Value : *Sources)
	{
		const TSharedPtr<FJsonObject> Source = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Map;
		if (!Source.IsValid() || !Source->TryGetStringField(TEXT("map_id"), Map)) return false;
		if (Map != MapId.ToString()) continue;
		FSourcePlan Plan;
		FString MarkerId;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Source->TryGetStringField(TEXT("loot_id"), Plan.LootId) || Plan.LootId.IsEmpty() ||
			!Source->TryGetStringField(TEXT("marker_id"), MarkerId) || MarkerId.IsEmpty() ||
			LootIds.Contains(Plan.LootId) || MarkerIds.Contains(MarkerId) ||
			!Source->TryGetArrayField(TEXT("items"), Items) || !Items || Items->IsEmpty()) return false;
		const FName MarkerTag(*FString::Printf(TEXT("ShipMarker.%s"), *MarkerId));
		for (TActorIterator<AActor> It(GameMode->GetWorld()); It; ++It)
		{
			if (!It->ActorHasTag(LayoutTag) || !It->ActorHasTag(MarkerTag)) continue;
			if (Plan.Marker.IsValid() || !Cast<ATargetPoint>(*It)) return false;
			Plan.Marker = Cast<ATargetPoint>(*It);
		}
		if (!Plan.Marker.IsValid()) return false;
		for (const TSharedPtr<FJsonValue>& ItemValue : *Items)
		{
			const TSharedPtr<FJsonObject> Item = ItemValue.IsValid() ? ItemValue->AsObject() : nullptr;
			FString Definition;
			double Quantity = 0;
			if (!Item.IsValid() || !Item->TryGetStringField(TEXT("definition_id"), Definition) ||
				!Item->HasTypedField<EJson::Number>(TEXT("quantity")) || !Item->TryGetNumberField(TEXT("quantity"), Quantity) ||
				!FMath::IsFinite(Quantity) || Quantity < 1 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity ||
				Plan.AuthoredItems.Contains(Definition) ||
				!GameMode->IsLootItemDefinitionApprovedOnServer(FName(*Definition), static_cast<int32>(Quantity))) return false;
			Plan.AuthoredItems.Add(Definition, static_cast<int32>(Quantity));
		}
		LootIds.Add(Plan.LootId);
		MarkerIds.Add(MarkerId);
		Context->Sources.Add(MoveTemp(Plan));
	}
	if (Context->Sources.IsEmpty()) return false;
	OutFailure.Reset();
	Advance(Context);
	return true;
}
