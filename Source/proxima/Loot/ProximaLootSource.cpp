#include "Loot/ProximaLootSource.h"

#include "Components/SceneComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Misc/PackageName.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"

namespace
{
	const TCHAR* HeliosFootLockerPackage = TEXT("/Game/ShipArt/Containers/SM_Container_FootLocker");
	const TCHAR* HeliosFootLockerAsset = TEXT("/Game/ShipArt/Containers/SM_Container_FootLocker.SM_Container_FootLocker");
	const TCHAR* HeliosWeaponCratePackage = TEXT("/Game/ShipArt/Containers/SM_Container_WeaponCrate");
	const TCHAR* HeliosWeaponCrateAsset = TEXT("/Game/ShipArt/Containers/SM_Container_WeaponCrate.SM_Container_WeaponCrate");
	const TCHAR* HeliosMedicalStoragePackage = TEXT("/Game/ShipArt/Containers/SM_Container_MedicalStorage");
	const TCHAR* HeliosMedicalStorageAsset = TEXT("/Game/ShipArt/Containers/SM_Container_MedicalStorage.SM_Container_MedicalStorage");
	const TCHAR* HeliosBiometricCasePackage = TEXT("/Game/ShipArt/Containers/SM_Container_BiometricCase");
	const TCHAR* HeliosBiometricCaseAsset = TEXT("/Game/ShipArt/Containers/SM_Container_BiometricCase.SM_Container_BiometricCase");
	const TCHAR* HeliosToolChestPackage = TEXT("/Game/ShipArt/Containers/SM_Container_ToolChest");
	const TCHAR* HeliosToolChestAsset = TEXT("/Game/ShipArt/Containers/SM_Container_ToolChest.SM_Container_ToolChest");
	const TCHAR* DefaultLootCratePackage = TEXT("/Game/ShipArt/Props/SM_ShipLootCrate");
	const TCHAR* DefaultLootCrateAsset = TEXT("/Game/ShipArt/Props/SM_ShipLootCrate.SM_ShipLootCrate");

	void ResolveLootContainerMeshPaths(const UProximaInventoryContainerComponent* Contents, const bool bIsCorpseLoot,
		const TCHAR*& OutPackagePath, const TCHAR*& OutAssetPath)
	{
		if (bIsCorpseLoot)
		{
			OutPackagePath = HeliosWeaponCratePackage;
			OutAssetPath = HeliosWeaponCrateAsset;
			return;
		}
		if (IsValid(Contents))
		{
			bool bHasWeaponOrAmmo = false;
			bool bHasMission = false;
			bool bHasMedical = false;
			bool bHasSalvage = false;
			for (const FProximaInventoryItem& Item : Contents->GetItems())
			{
				const FString Def = Item.DefinitionId.ToString().ToLower();
				if (Def.Contains(TEXT(".weapon.")) || Def.Contains(TEXT(".ammo.")))
				{
					bHasWeaponOrAmmo = true;
				}
				else if (Def.Contains(TEXT(".mission.")) || Def.Contains(TEXT("manifest")) || Def.Contains(TEXT("record")))
				{
					bHasMission = true;
				}
				else if (Def.Contains(TEXT(".medical.")) || Def.Contains(TEXT("patch")) || Def.Contains(TEXT("med")))
				{
					bHasMedical = true;
				}
				else if (Def.Contains(TEXT(".salvage.")) || Def.Contains(TEXT("cable")) || Def.Contains(TEXT("filter")) ||
					Def.Contains(TEXT("rivet")) || Def.Contains(TEXT("cell")))
				{
					bHasSalvage = true;
				}
			}
			if (bHasWeaponOrAmmo)
			{
				OutPackagePath = HeliosWeaponCratePackage;
				OutAssetPath = HeliosWeaponCrateAsset;
				return;
			}
			if (bHasMission)
			{
				OutPackagePath = HeliosBiometricCasePackage;
				OutAssetPath = HeliosBiometricCaseAsset;
				return;
			}
			if (bHasMedical)
			{
				OutPackagePath = HeliosMedicalStoragePackage;
				OutAssetPath = HeliosMedicalStorageAsset;
				return;
			}
			if (bHasSalvage)
			{
				OutPackagePath = HeliosToolChestPackage;
				OutAssetPath = HeliosToolChestAsset;
				return;
			}
		}
		OutPackagePath = HeliosFootLockerPackage;
		OutAssetPath = HeliosFootLockerAsset;
	}

	bool AreInventoryItemsEqual(const FProximaInventoryItem& Left, const FProximaInventoryItem& Right)
	{
		return Left.InstanceId == Right.InstanceId && Left.DefinitionId == Right.DefinitionId &&
			Left.Quantity == Right.Quantity && Left.RaidInstanceId == Right.RaidInstanceId &&
			Left.ProvenanceSource == Right.ProvenanceSource && Left.TransferHistory == Right.TransferHistory;
	}

	bool AreInventoryItemArraysEqual(const TArray<FProximaInventoryItem>& Left, const TArray<FProximaInventoryItem>& Right)
	{
		if (Left.Num() != Right.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Left.Num(); ++Index)
		{
			if (!AreInventoryItemsEqual(Left[Index], Right[Index]))
			{
				return false;
			}
		}
		return true;
	}
}

AProximaLootSource::AProximaLootSource()
{
	bReplicates = true;
	LootCollision = CreateDefaultSubobject<USphereComponent>(TEXT("LootCollision"));
	SetRootComponent(LootCollision);
	LootCollision->InitSphereRadius(35.0f);
	LootCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	LootCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
	LootCollision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	LootMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LootMesh"));
	LootMesh->SetupAttachment(LootCollision);
	LootMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -35.0f));
	LootMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	LootMesh->SetCollisionResponseToAllChannels(ECR_Ignore);
	LootMesh->SetCanEverAffectNavigation(false);

	Contents = CreateDefaultSubobject<UProximaInventoryContainerComponent>(TEXT("LootContents"));
	Contents->SetIsReplicated(false);
}

void AProximaLootSource::BeginPlay()
{
	Super::BeginPlay();
	EnsureLootCrateMeshLoaded();
}

void AProximaLootSource::EnsureLootCrateMeshLoaded()
{
	if (IsRunningDedicatedServer() || !IsValid(LootMesh))
	{
		return;
	}
	const TCHAR* PreferredPackage = nullptr;
	const TCHAR* PreferredAsset = nullptr;
	ResolveLootContainerMeshPaths(Contents, LootEventId.IsValid(), PreferredPackage, PreferredAsset);

	UStaticMesh* CrateMesh = nullptr;
	if (PreferredPackage && FPackageName::DoesPackageExist(PreferredPackage))
	{
		CrateMesh = LoadObject<UStaticMesh>(nullptr, PreferredAsset);
	}
	if (!CrateMesh && FPackageName::DoesPackageExist(HeliosFootLockerPackage))
	{
		CrateMesh = LoadObject<UStaticMesh>(nullptr, HeliosFootLockerAsset);
	}
	if (!CrateMesh && FPackageName::DoesPackageExist(DefaultLootCratePackage))
	{
		CrateMesh = LoadObject<UStaticMesh>(nullptr, DefaultLootCrateAsset);
	}
	if (CrateMesh)
	{
		if (LootMesh->GetStaticMesh() != CrateMesh)
		{
			LootMesh->SetStaticMesh(CrateMesh);
		}
		const float CollisionRadius = IsValid(LootCollision) ? LootCollision->GetUnscaledSphereRadius() : 35.0f;
		const FBox Bounds = CrateMesh->GetBoundingBox();
		const float BottomOffsetZ = Bounds.IsValid ? -Bounds.Min.Z : 0.0f;
		LootMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -CollisionRadius + BottomOffsetZ));
	}
}

bool AProximaLootSource::InitializeLootOnServer(const FProximaInventoryItem& Item)
{
	const AProximaGameState* RaidState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	FGuid RaidId;
	if (!HasAuthority() || !IsValid(Contents) || !RaidState || !RaidState->RaidInstanceId.TryToGuid(RaidId) ||
		Item.RaidInstanceId != RaidId || !Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() ||
		Item.Quantity <= 0 || Item.ProvenanceSource.IsNone() || !Item.TransferHistory.IsEmpty() ||
		Contents->GetContainerId().IsValid() || !GameMode ||
		!GameMode->IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity) ||
		!GameMode->ConfigureLootSourceOnServer(this))
	{
		return false;
	}
	const bool bInitialized = GameMode->RegisterLootInstanceOnServer(RaidId, Item.InstanceId) &&
		Contents->MarkLootClaimOnly() && Contents->InitializeContainer(FGuid::NewGuid(), RaidId, this) && Contents->AddItem(Item);
	if (bInitialized)
	{
		ContentsChangedHandle = Contents->OnContentChanged().AddUObject(this, &AProximaLootSource::HandleContentsChanged);
		EnsureLootCrateMeshLoaded();
	}
	return bInitialized;
}

bool AProximaLootSource::InitializeNpcCorpseLootOnServer(const FProximaLootCustodyCommitReceipt& Receipt,
	UProximaInventoryContainerComponent* NpcEquipmentContainer)
{
	return InitializeCorpseLootFromReceiptOnServer(Receipt, NpcEquipmentContainer, true);
}

bool AProximaLootSource::InitializeLootFromDurableCustodySnapshotOnServer(const FProximaLootCustodyCommitReceipt& Snapshot)
{
	return InitializeCorpseLootFromReceiptOnServer(Snapshot, nullptr, false);
}

bool AProximaLootSource::InitializeWorldLootFromDurableCustodySnapshotOnServer(
	const FProximaWorldLootCustodySnapshot& Snapshot)
{
	const AProximaGameState* RaidState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	FGuid CurrentRaidId;
	if (!HasAuthority() || !RaidState || !RaidState->RaidInstanceId.TryToGuid(CurrentRaidId) ||
		!Snapshot.RaidInstanceId.IsValid() || Snapshot.RaidInstanceId != CurrentRaidId)
	{
		return false;
	}
	return InitializeDurableLootOnServer(FGuid(), Snapshot.LootCustodyId, Snapshot.ContainerId,
		Snapshot.RaidInstanceId, Snapshot.SnapshotRevision, Snapshot.bClaimAvailable, Snapshot.Items,
		FName(TEXT("WorldLoot")), nullptr, false, false, FGuid());
}

bool AProximaLootSource::InitializeWorldLootFromDurableCustodySnapshotOnServer(
	const FProximaWorldLootCustodySnapshot& Snapshot, const FGuid& ReservationId)
{
	const AProximaGameState* RaidState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	FGuid CurrentRaidId;
	if (!ReservationId.IsValid() || !HasAuthority() || !RaidState ||
		!RaidState->RaidInstanceId.TryToGuid(CurrentRaidId) ||
		!Snapshot.RaidInstanceId.IsValid() || Snapshot.RaidInstanceId != CurrentRaidId)
	{
		return false;
	}
	return InitializeDurableLootOnServer(FGuid(), Snapshot.LootCustodyId,
		Snapshot.ContainerId, Snapshot.RaidInstanceId, Snapshot.SnapshotRevision, Snapshot.bClaimAvailable,
		Snapshot.Items, FName(TEXT("WorldLoot")), nullptr, false, false, ReservationId);
}

bool AProximaLootSource::InitializeCorpseLootFromReceiptOnServer(const FProximaLootCustodyCommitReceipt& Receipt,
	UProximaInventoryContainerComponent* NpcEquipmentContainer, const bool bRetireNpcEquipment)
{
	return InitializeDurableLootOnServer(Receipt.EventId, Receipt.LootCustodyId, Receipt.CorpseContainerId,
		FGuid(), Receipt.SnapshotRevision, Receipt.bClaimAvailable, Receipt.Items,
		FName(TEXT("NpcEquipment")), NpcEquipmentContainer, bRetireNpcEquipment, true, FGuid());
}

bool AProximaLootSource::InitializeDurableLootOnServer(const FGuid& EventId, const FGuid& InLootCustodyId,
	const FGuid& InContainerId, const FGuid& SnapshotRaidId, const uint64 SnapshotRevision,
	const bool bClaimAvailable, const TArray<FProximaInventoryItem>& Items, const FName ExpectedProvenance,
	UProximaInventoryContainerComponent* NpcEquipmentContainer, const bool bRetireNpcEquipment,
	const bool bRequireEventId, const FGuid& SharedReservationId)
{
	if (LootCustodyId.IsValid())
	{
		return IsValid(Contents) && bClaimAvailable &&
			EventId == LootEventId && InLootCustodyId == LootCustodyId &&
			InContainerId == Contents->GetContainerId() &&
			(!SnapshotRaidId.IsValid() || SnapshotRaidId == Contents->GetRaidInstanceId()) &&
			SnapshotRevision == LootCustodyRevision &&
			AreInventoryItemArraysEqual(Items, CommittedCustodyItems);
	}

	const AProximaGameState* RaidState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	FGuid RaidId;
	if (!HasAuthority() || !IsValid(Contents) ||
		(bRetireNpcEquipment && (!IsValid(NpcEquipmentContainer) ||
			!IsValid(NpcEquipmentContainer->GetOwner()) || NpcEquipmentContainer->GetOwner() == this ||
			NpcEquipmentContainer->GetWorld() != GetWorld() ||
			!NpcEquipmentContainer->GetOwner()->HasAuthority() ||
			!NpcEquipmentContainer->GetContainerId().IsValid() || NpcEquipmentContainer->IsLootClaimOnly() ||
			!NpcEquipmentContainer->CanParticipantAccess(NpcEquipmentContainer->GetOwner()) ||
			!NpcEquipmentContainer->CanMutateContent() || NpcEquipmentContainer->StateVersion == MAX_int64)) ||
		(bRequireEventId && !EventId.IsValid()) || (!bRequireEventId && EventId.IsValid()) ||
		!InLootCustodyId.IsValid() || !InContainerId.IsValid() ||
		(bRetireNpcEquipment && InContainerId == NpcEquipmentContainer->GetContainerId()) ||
		SnapshotRevision == 0 || !bClaimAvailable || Items.IsEmpty() ||
		!RaidState || !RaidState->RaidInstanceId.TryToGuid(RaidId) ||
		(SnapshotRaidId.IsValid() && SnapshotRaidId != RaidId) ||
		(bRetireNpcEquipment && NpcEquipmentContainer->GetRaidInstanceId() != RaidId) || !GameMode ||
		Contents->GetContainerId().IsValid() || !Contents->Items.IsEmpty() ||
		Contents->GetMaxItemSlots() < Items.Num() || !Contents->CanMutateContent() ||
		Contents->StateVersion == MAX_int64 ||
		!GameMode->ConfigureLootSourceOnServer(this))
	{
		return false;
	}

	TSet<FGuid> ItemIds;
	for (const FProximaInventoryItem& Item : Items)
	{
		if (!Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() || Item.Quantity <= 0 ||
			Item.RaidInstanceId != RaidId || Item.ProvenanceSource != ExpectedProvenance ||
			!Item.TransferHistory.IsEmpty() || ItemIds.Contains(Item.InstanceId) ||
			!GameMode->IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity) ||
			(bRetireNpcEquipment && !NpcEquipmentContainer->Items.ContainsByPredicate([&Item](const FProximaInventoryItem& Candidate)
			{
				return AreInventoryItemsEqual(Item, Candidate);
			})))
		{
			return false;
		}
		ItemIds.Add(Item.InstanceId);
	}

	if (bRetireNpcEquipment && Items.Num() > NpcEquipmentContainer->Items.Num())
	{
		return false;
	}
	if (bRetireNpcEquipment)
	{
		for (const FProximaInventoryItem& Item : NpcEquipmentContainer->Items)
		{
			if (ItemIds.Contains(Item.InstanceId) &&
				!Items.ContainsByPredicate([&Item](const FProximaInventoryItem& Candidate)
			{
				return AreInventoryItemsEqual(Candidate, Item);
				}))
			{
				return false;
			}
		}
	}

	TArray<FGuid> ItemInstanceIds;
	ItemInstanceIds.Reserve(Items.Num());
	for (const FProximaInventoryItem& Item : Items)
	{
		if (!RegisteredLootInstanceIds.Contains(Item.InstanceId))
		{
			ItemInstanceIds.Add(Item.InstanceId);
		}
	}
	FGuid ReservationId = SharedReservationId;
	const bool bOwnsReservation = !ReservationId.IsValid() && !ItemInstanceIds.IsEmpty();
	if (bOwnsReservation && !GameMode->ReserveLootInstancesOnServer(RaidId, ItemInstanceIds, ReservationId))
	{
		return false;
	}

	if (!Contents->MarkLootClaimOnly())
	{
		if (bOwnsReservation)
		{
			GameMode->RollbackLootInstanceReservationOnServer(ReservationId);
		}
		return false;
	}
	if (!Contents->InitializeContainer(InContainerId, RaidId, this))
	{
		Contents->bLootClaimOnly = false;
		if (bOwnsReservation)
		{
			GameMode->RollbackLootInstanceReservationOnServer(ReservationId);
		}
		return false;
	}

	const int64 PriorContentsStateVersion = Contents->StateVersion;
	const uint64 PriorContentsRevision = Contents->ContentRevision;
	const int64 PriorEquipmentStateVersion = bRetireNpcEquipment ? NpcEquipmentContainer->StateVersion : 0;
	const uint64 PriorEquipmentRevision = bRetireNpcEquipment ? NpcEquipmentContainer->ContentRevision : 0;
	const TArray<FProximaInventoryItem> PriorEquipmentItems = bRetireNpcEquipment
		? NpcEquipmentContainer->Items : TArray<FProximaInventoryItem>();

	Contents->Items = Items;
	if (bRetireNpcEquipment)
	{
		NpcEquipmentContainer->Items.RemoveAll([&ItemIds](const FProximaInventoryItem& Item)
		{
			return ItemIds.Contains(Item.InstanceId);
		});
		++NpcEquipmentContainer->StateVersion;
		NpcEquipmentContainer->MarkContentMutated();
	}
	++Contents->StateVersion;
	Contents->MarkContentMutated();

	if (bOwnsReservation && !GameMode->CommitLootInstanceReservationOnServer(ReservationId))
	{
		if (bRetireNpcEquipment)
		{
			NpcEquipmentContainer->Items = PriorEquipmentItems;
			NpcEquipmentContainer->StateVersion = PriorEquipmentStateVersion;
			NpcEquipmentContainer->ContentRevision = PriorEquipmentRevision;
		}
		Contents->Items.Reset();
		Contents->StateVersion = PriorContentsStateVersion;
		Contents->ContentRevision = PriorContentsRevision;
		Contents->ContainerId.Invalidate();
		Contents->RaidInstanceId.Invalidate();
		Contents->ContainerOwner = nullptr;
		Contents->bLootClaimOnly = false;
		GameMode->RollbackLootInstanceReservationOnServer(ReservationId);
		Contents->GetOwner()->ForceNetUpdate();
		return false;
	}

	for (const FGuid& ItemInstanceId : ItemInstanceIds)
	{
		RegisteredLootInstanceIds.Add(ItemInstanceId);
	}
	Contents->GetOwner()->ForceNetUpdate();
	if (bRetireNpcEquipment)
	{
		NpcEquipmentContainer->GetOwner()->ForceNetUpdate();
	}
	LootEventId = EventId;
	LootCustodyId = InLootCustodyId;
	LootCustodyRevision = SnapshotRevision;
	CommittedCustodyItems = Items;
	ContentsChangedHandle = Contents->OnContentChanged().AddUObject(this, &AProximaLootSource::HandleContentsChanged);
	EnsureLootCrateMeshLoaded();
	Contents->PublishContentChanged();
	if (bRetireNpcEquipment)
	{
		NpcEquipmentContainer->PublishContentChanged();
	}
	return true;
}

void AProximaLootSource::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority() && IsInGameThread())
	{
		TArray<TPair<FGuid, FPendingLootTake>> PendingAtEndPlay;
		for (const TPair<FGuid, FPendingLootTake>& Pair : PendingLootTakes)
		{
			PendingAtEndPlay.Add(Pair);
		}
		for (const TPair<FGuid, FPendingLootTake>& Pair : PendingAtEndPlay)
		{
			APawn* Participant = Pair.Value.Participant.Get();
			UProximaInventoryComponent* Inventory = IsValid(Participant)
				? Participant->FindComponentByClass<UProximaInventoryComponent>() : nullptr;
			if (IsValid(Inventory))
			{
				Inventory->NotifyLootSourceUnavailableOnServer(Pair.Value.OperationId, Pair.Key);
			}
		}
	}
	if (IsValid(Contents) && ContentsChangedHandle.IsValid())
	{
		Contents->OnContentChanged().Remove(ContentsChangedHandle);
		ContentsChangedHandle.Reset();
	}
	BrowseSnapshots.Reset();
	Super::EndPlay(EndPlayReason);
}

void AProximaLootSource::SetLootAccessValidator(FProximaLootAccessValidator Validator)
{
	if (HasAuthority())
	{
		AccessValidator = MoveTemp(Validator);
	}
}

bool AProximaLootSource::IsParticipantAllowed(const APawn* Participant) const
{
	const AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	const AProximaGameState* RaidState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	FGuid RaidId;
	if (!HasAuthority() || !IsValid(Participant) || Participant->GetWorld() != GetWorld() ||
		!IsValid(Contents) || !Contents->GetContainerId().IsValid() || !RaidState ||
		!RaidState->RaidInstanceId.TryToGuid(RaidId) || Contents->GetRaidInstanceId() != RaidId ||
		!GameMode || !GameMode->IsActiveParticipant(Participant) || !AccessValidator.IsBound())
	{
		return false;
	}

	// The policy is server-bound; recheck authoritative state after calling it.
	return AccessValidator.Execute(Participant, this) && IsValid(this) && IsValid(Participant) && IsValid(Contents) &&
		IsValid(GameMode) && IsValid(RaidState) &&
		GameMode->IsActiveParticipant(Participant) && RaidState->RaidInstanceId.TryToGuid(RaidId) &&
		Contents->GetRaidInstanceId() == RaidId;
}

bool AProximaLootSource::SearchOnServer(APawn* Participant, UProximaInteractionComponent* Interaction, const FGuid& SessionId,
	TArray<FProximaLootViewItem>& OutItems, FGuid& OutSnapshotId)
{
	OutItems.Reset();
	OutSnapshotId.Invalidate();
	if (!SessionId.IsValid() || !IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		!Interaction->IsTargetReachableOnServer(this) || !IsParticipantAllowed(Participant) ||
		!IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		!Interaction->IsTargetReachableOnServer(this))
	{
		return false;
	}

	FProximaLootBrowseSnapshot Snapshot;
	Snapshot.SessionId = SessionId;
	Snapshot.SnapshotId = FGuid::NewGuid();
	Snapshot.ContentRevision = Contents->GetContentRevision();
	for (const FProximaInventoryItem& Item : Contents->GetItems())
	{
		if (!Item.InstanceId.IsValid())
		{
			OutItems.Reset();
			return false;
		}
		Snapshot.ItemIds.Add(Item.InstanceId);
		FProximaLootViewItem& ViewItem = OutItems.AddDefaulted_GetRef();
		ViewItem.ItemId = Item.InstanceId;
		ViewItem.DefinitionId = Item.DefinitionId;
		ViewItem.Quantity = Item.Quantity;
	}
	if (!IsParticipantAllowed(Participant) || !IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		!Interaction->IsTargetReachableOnServer(this) ||
		Contents->GetContentRevision() != Snapshot.ContentRevision)
	{
		OutItems.Reset();
		return false;
	}

	BrowseSnapshots.Add(TWeakObjectPtr<AActor>(Participant), MoveTemp(Snapshot));
	OutSnapshotId = BrowseSnapshots.FindChecked(TWeakObjectPtr<AActor>(Participant)).SnapshotId;
	return true;
}

bool AProximaLootSource::IsBrowseSnapshotCurrent(const APawn* Participant, UProximaInteractionComponent* Interaction,
	const FGuid& SessionId, const FGuid& SnapshotId) const
{
	if (!HasAuthority() || !IsValid(Contents) || !SessionId.IsValid() || !SnapshotId.IsValid())
	{
		return false;
	}
	const FProximaLootBrowseSnapshot* Snapshot = BrowseSnapshots.Find(
		TWeakObjectPtr<AActor>(const_cast<APawn*>(Participant)));
	if (!Snapshot || Snapshot->SessionId != SessionId || Snapshot->SnapshotId != SnapshotId ||
		Contents->GetContentRevision() != Snapshot->ContentRevision ||
		Snapshot->ItemIds.Num() != Contents->GetItems().Num() ||
		!IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		Interaction->InteractionSessionId != SessionId || !Interaction->IsAuthoritySessionBound() ||
		!Interaction->IsTargetReachableOnServer(const_cast<AProximaLootSource*>(this)))
	{
		return false;
	}
	return IsParticipantAllowed(Participant) && IsValid(Interaction) && Interaction->GetOwner() == Participant &&
		Interaction->InteractionSessionId == SessionId && Interaction->IsAuthoritySessionBound() &&
		Interaction->IsTargetReachableOnServer(const_cast<AProximaLootSource*>(this));
}

void AProximaLootSource::ForgetBrowseSnapshot(APawn* Participant, UProximaInteractionComponent* Interaction, const FGuid& SessionId)
{
	if (!IsValid(Participant) || !IsValid(Interaction) || Interaction->GetOwner() != Participant)
	{
		return;
	}
	const TWeakObjectPtr<AActor> Key(Participant);
	if (const FProximaLootBrowseSnapshot* Snapshot = BrowseSnapshots.Find(Key))
	{
		if (!SessionId.IsValid() || Snapshot->SessionId == SessionId)
		{
			BrowseSnapshots.Remove(Key);
		}
	}
}

bool AProximaLootSource::TakeOnServer(APawn* Participant, UProximaInteractionComponent* Interaction,
	const FGuid& ItemId, const FGuid& SnapshotId, const FGuid& OperationId,
	FName& OutReason, FProximaLootTakeCompletion Completion)
{
	OutReason = FName(TEXT("Unavailable"));
	const FProximaLootBrowseSnapshot* Snapshot = BrowseSnapshots.Find(TWeakObjectPtr<AActor>(Participant));
	if (!IsValid(Interaction) || Interaction->GetOwner() != Participant || !ItemId.IsValid() ||
		!SnapshotId.IsValid() || !OperationId.IsValid() || !Snapshot || !Snapshot->ItemIds.Contains(ItemId) ||
		!IsBrowseSnapshotCurrent(Participant, Interaction, Interaction->InteractionSessionId, SnapshotId))
	{
		return false;
	}
	if (!Contents->GetItems().ContainsByPredicate([&ItemId](const FProximaInventoryItem& Item) { return Item.InstanceId == ItemId; }))
	{
		return false;
	}
	const FGuid SessionId = Interaction->InteractionSessionId;
	FPendingLootTake* ExistingPendingTake = PendingLootTakes.Find(ItemId);
	const bool bRetryingExistingTake = ExistingPendingTake != nullptr;
	uint64 ExpectedCustodyRevision = LootCustodyRevision;
	if (ExistingPendingTake)
	{
		if (ExistingPendingTake->Participant.Get() != Participant ||
			ExistingPendingTake->Interaction.Get() != Interaction ||
			ExistingPendingTake->OperationId != OperationId ||
			ExistingPendingTake->SessionId != SessionId)
		{
			OutReason = FName(TEXT("LootClaimOperationMismatch"));
			return false;
		}
		ExpectedCustodyRevision = ExistingPendingTake->ExpectedCustodyRevision;
	}

	UProximaInventoryComponent* Inventory = Participant->FindComponentByClass<UProximaInventoryComponent>();
	FGuid DestinationId;
	int64 RequestSequence = -1;
	if (!IsValid(Inventory) || !Inventory->ResolvePrimaryDestinationOnServer(DestinationId) ||
		!Inventory->RegisterContainer(Contents) ||
		!Inventory->GetNextTransferSequenceOnServer(RequestSequence) || !Contents->BeginLootClaim(Participant))
	{
		return false;
	}
	if (ExistingPendingTake)
	{
		ExistingPendingTake->bRequestReturned = false;
		ExistingPendingTake->bDeferred = false;
		ExistingPendingTake->bHasRetryableResult = false;
		ExistingPendingTake->RetryableReason = NAME_None;
		ExistingPendingTake->bHasTerminalResult = false;
		ExistingPendingTake->TerminalStatus = EProximaInventoryDurableTransferStatus::Rejected;
		ExistingPendingTake->TerminalReason = NAME_None;
	}

	const TWeakObjectPtr<AProximaLootSource> WeakSource(this);
	const TWeakObjectPtr<APawn> WeakParticipant(Participant);
	const TWeakObjectPtr<UProximaInteractionComponent> WeakInteraction(Interaction);
	const TWeakObjectPtr<UProximaInventoryComponent> WeakInventory(Inventory);
	FProximaInventoryTransferValidator PreCommit = FProximaInventoryTransferValidator::CreateLambda(
		[WeakSource, WeakParticipant, WeakInteraction, WeakInventory, SnapshotId](const AActor* TransferParticipant,
			const UProximaInventoryContainerComponent* Source,
			const UProximaInventoryContainerComponent* Destination, const FProximaInventoryItem&)
		{
			AProximaLootSource* LootSource = WeakSource.Get();
			APawn* CurrentParticipant = WeakParticipant.Get();
			UProximaInteractionComponent* CurrentInteraction = WeakInteraction.Get();
			UProximaInventoryComponent* CurrentInventory = WeakInventory.Get();
			FGuid CurrentDestinationId;
			return IsValid(LootSource) && IsValid(CurrentParticipant) && IsValid(CurrentInteraction) &&
				IsValid(CurrentInventory) && TransferParticipant == CurrentParticipant &&
				Source == LootSource->Contents && Destination != LootSource->Contents &&
				CurrentInteraction->GetOwner() == CurrentParticipant &&
				LootSource->IsBrowseSnapshotCurrent(CurrentParticipant, CurrentInteraction,
					CurrentInteraction->InteractionSessionId, SnapshotId) &&
				IsValid(Destination) && CurrentInventory->ResolvePrimaryDestinationOnServer(CurrentDestinationId) &&
				Destination->GetContainerId() == CurrentDestinationId;
		});
	FProximaInventoryTransferValidator CommitValidator = FProximaInventoryTransferValidator::CreateLambda(
		[WeakSource, WeakParticipant, WeakInteraction, WeakInventory, SessionId, SnapshotId](const AActor* TransferParticipant,
			const UProximaInventoryContainerComponent* Source,
			const UProximaInventoryContainerComponent* Destination, const FProximaInventoryItem&)
		{
			AProximaLootSource* LootSource = WeakSource.Get();
			APawn* CurrentParticipant = WeakParticipant.Get();
			UProximaInteractionComponent* CurrentInteraction = WeakInteraction.Get();
			UProximaInventoryComponent* CurrentInventory = WeakInventory.Get();
			FGuid CurrentDestinationId;
			return IsValid(LootSource) && IsValid(CurrentParticipant) && IsValid(CurrentInteraction) &&
				IsValid(CurrentInventory) && TransferParticipant == CurrentParticipant &&
				Source == LootSource->Contents && Destination != LootSource->Contents &&
				CurrentInteraction->GetOwner() == CurrentParticipant &&
				CurrentInteraction->InteractionSessionId == SessionId && CurrentInteraction->IsAuthoritySessionBound() &&
				LootSource->IsParticipantAllowed(CurrentParticipant) &&
				LootSource->IsBrowseSnapshotCurrent(CurrentParticipant, CurrentInteraction, SessionId, SnapshotId) &&
				CurrentInteraction->IsTargetReachableOnServer(LootSource) &&
				IsValid(Destination) && CurrentInventory->ResolvePrimaryDestinationOnServer(CurrentDestinationId) &&
				Destination->GetContainerId() == CurrentDestinationId;
		});
	int64 StateVersion = 0;
	if (LootCustodyId.IsValid())
	{
		FGuid DurableOperationId = OperationId;
		FPendingLootTake* PendingTake = PendingLootTakes.Find(ItemId);
		if (PendingTake)
		{
			DurableOperationId = PendingTake->OperationId;
		}
		else
		{
			FPendingLootTake& NewPendingTake = PendingLootTakes.Add(ItemId);
			NewPendingTake.OperationId = DurableOperationId;
			NewPendingTake.SessionId = SessionId;
			NewPendingTake.ExpectedCustodyRevision = ExpectedCustodyRevision;
			NewPendingTake.Participant = Participant;
			NewPendingTake.Interaction = Interaction;
			NewPendingTake.Completion = MoveTemp(Completion);
		}

		FProximaInventoryDurableTransferCompletionHandler CompletionHandler =
			FProximaInventoryDurableTransferCompletionHandler::CreateLambda(
				[WeakSource, ItemId, DurableOperationId](const EProximaInventoryDurableTransferStatus Status,
					const FProximaInventoryDurableTransferReceipt& Receipt, const FName CompletionReason)
				{
					if (AProximaLootSource* Source = WeakSource.Get())
					{
						Source->HandleDurableTakeCompletionOnServer(ItemId, DurableOperationId, Status,
							Receipt, CompletionReason);
					}
				});
		const EProximaInventoryDurableTransferRequestResult RequestResult =
			Inventory->RequestDurableTransferOnServer(Contents->GetContainerId(), DestinationId, ItemId,
				DurableOperationId, RequestSequence, LootCustodyId, ExpectedCustodyRevision,
				MoveTemp(PreCommit), MoveTemp(CommitValidator), MoveTemp(CompletionHandler),
				OutReason, StateVersion);
		PendingTake = PendingLootTakes.Find(ItemId);
		if (PendingTake && PendingTake->OperationId == DurableOperationId)
		{
			PendingTake->bRequestReturned = true;
		}
		if (RequestResult == EProximaInventoryDurableTransferRequestResult::CommittedReplay)
		{
			PendingTake = PendingLootTakes.Find(ItemId);
			if (bRetryingExistingTake && PendingTake && PendingTake->OperationId == DurableOperationId)
			{
				PendingTake->bRequestReturned = true;
				PendingTake->bDeferred = true;
				if (PendingTake->bHasTerminalResult)
				{
					ResolveDurableTakeCallbackOnServer(ItemId);
				}
			}
			PendingLootTakes.Remove(ItemId);
			if (IsValid(Contents))
			{
				Contents->EndLootClaim();
			}
			return true;
		}
		if (RequestResult == EProximaInventoryDurableTransferRequestResult::Queued)
		{
			if (PendingTake && PendingTake->OperationId == DurableOperationId)
			{
				PendingTake->bDeferred = true;
				if (PendingTake->bHasTerminalResult)
				{
					ResolveDurableTakeCallbackOnServer(ItemId);
				}
				else if (PendingTake->bHasRetryableResult)
				{
					ResolveDurableTakeProgressOnServer(ItemId);
				}
			}
			OutReason = FName(TEXT("DurableCommitPending"));
			return false;
		}
		PendingTake = PendingLootTakes.Find(ItemId);
		if (bRetryingExistingTake && PendingTake && PendingTake->OperationId == DurableOperationId)
		{
			TArray<TPair<FGuid, FGuid>> PendingOperations;
			Inventory->GetPendingLootRecoveryOperationsOnServer(PendingOperations);
			if (PendingOperations.ContainsByPredicate([&](const TPair<FGuid, FGuid>& Entry)
				{ return Entry.Key == DurableOperationId && Entry.Value == ItemId; }))
			{
				PendingTake->bRequestReturned = true;
				PendingTake->bDeferred = true;
				PendingTake->bHasRetryableResult = true;
				PendingTake->RetryableReason = FName(TEXT("DurableCommitRetryable"));
				if (IsValid(Contents))
				{
					Contents->EndLootClaim();
				}
				OutReason = FName(TEXT("DurableCommitRetryable"));
				ResolveDurableTakeProgressOnServer(ItemId);
				return false;
			}
			PendingTake->bRequestReturned = true;
			PendingTake->bDeferred = true;
			PendingTake->bHasTerminalResult = true;
			PendingTake->TerminalStatus = EProximaInventoryDurableTransferStatus::Rejected;
			PendingTake->TerminalReason = OutReason.IsNone()
				? FName(TEXT("DurableCommitRejected")) : OutReason;
			ResolveDurableTakeCallbackOnServer(ItemId);
		}
		PendingLootTakes.Remove(ItemId);
	}
	else
	{
		const bool bTransferred = Inventory->TransferItemOnServer(Contents->GetContainerId(), DestinationId, ItemId,
			OperationId, RequestSequence, OutReason, StateVersion, MoveTemp(PreCommit));
		if (IsValid(Contents))
		{
			Contents->EndLootClaim();
		}
		return bTransferred;
	}
	if (IsValid(Contents))
	{
		Contents->EndLootClaim();
	}
	return false;
}

void AProximaLootSource::HandleDurableTakeCompletionOnServer(const FGuid& ItemId, const FGuid& OperationId,
	const EProximaInventoryDurableTransferStatus Status, const FProximaInventoryDurableTransferReceipt& Receipt,
	const FName Reason)
{
	if (!HasAuthority())
	{
		return;
	}
	FPendingLootTake* PendingTake = PendingLootTakes.Find(ItemId);
	if (!PendingTake || PendingTake->OperationId != OperationId)
	{
		return;
	}
	if (IsValid(Contents))
	{
		Contents->EndLootClaim();
	}
	if (Status == EProximaInventoryDurableTransferStatus::RetryableFailure)
	{
		PendingTake->bHasRetryableResult = true;
		PendingTake->RetryableReason = Reason.IsNone()
			? FName(TEXT("DurableCommitRetryable")) : Reason;
		if (PendingTake->bRequestReturned && PendingTake->bDeferred)
		{
			ResolveDurableTakeProgressOnServer(ItemId);
		}
		return;
	}
	if (Status == EProximaInventoryDurableTransferStatus::Committed)
	{
		if (Receipt.OperationId != OperationId || Receipt.LootCustodyId != LootCustodyId ||
			Receipt.SourceContainerId != (Contents ? Contents->GetContainerId() : FGuid()) ||
			Receipt.CommittedCustodyRevision <= PendingTake->ExpectedCustodyRevision)
		{
			return;
		}
		LootCustodyRevision = FMath::Max(LootCustodyRevision, Receipt.CommittedCustodyRevision);
		PendingTake->TerminalStatus = EProximaInventoryDurableTransferStatus::Committed;
		PendingTake->TerminalReason = NAME_None;
	}
	else
	{
		PendingTake->TerminalStatus = EProximaInventoryDurableTransferStatus::Rejected;
		PendingTake->TerminalReason = Reason.IsNone() ? FName(TEXT("DurableCommitRejected")) : Reason;
	}
	PendingTake->bHasTerminalResult = true;
	if (PendingTake->bRequestReturned && PendingTake->bDeferred)
	{
		ResolveDurableTakeCallbackOnServer(ItemId);
	}
}

void AProximaLootSource::ResolveDurableTakeCallbackOnServer(const FGuid& ItemId)
{
	FPendingLootTake* PendingTake = PendingLootTakes.Find(ItemId);
	if (!PendingTake || !PendingTake->bHasTerminalResult || !PendingTake->bRequestReturned || !PendingTake->bDeferred)
	{
		return;
	}
	FPendingLootTake Resolved = MoveTemp(*PendingTake);
	PendingLootTakes.Remove(ItemId);
	Resolved.Completion.ExecuteIfBound(Resolved.OperationId, Resolved.TerminalStatus, Resolved.TerminalReason);
}

void AProximaLootSource::ResolveDurableTakeProgressOnServer(const FGuid& ItemId)
{
	FPendingLootTake* PendingTake = PendingLootTakes.Find(ItemId);
	if (!PendingTake || !PendingTake->bHasRetryableResult || !PendingTake->bRequestReturned || !PendingTake->bDeferred)
	{
		return;
	}
	const FGuid OperationId = PendingTake->OperationId;
	const FName Reason = PendingTake->RetryableReason.IsNone()
		? FName(TEXT("DurableCommitRetryable")) : PendingTake->RetryableReason;
	FProximaLootTakeCompletion Progress = PendingTake->Completion;
	PendingTake->bHasRetryableResult = false;
	PendingTake->RetryableReason = NAME_None;
	Progress.ExecuteIfBound(OperationId, EProximaInventoryDurableTransferStatus::RetryableFailure, Reason);
}

void AProximaLootSource::HandleContentsChanged(UProximaInventoryContainerComponent* Container, uint64 Revision)
{
	if (Container != Contents || !HasAuthority())
	{
		return;
	}
	TArray<TWeakObjectPtr<AActor>> Participants;
	BrowseSnapshots.GetKeys(Participants);
	for (const TWeakObjectPtr<AActor>& ParticipantKey : Participants)
	{
		APawn* Participant = Cast<APawn>(ParticipantKey.Get());
		UProximaInteractionComponent* Interaction = IsValid(Participant)
			? Participant->FindComponentByClass<UProximaInteractionComponent>() : nullptr;
		if (IsValid(Interaction))
		{
			Interaction->InvalidateLootBrowseSnapshot(this);
		}
		else
		{
			BrowseSnapshots.Remove(ParticipantKey);
		}
	}
}
