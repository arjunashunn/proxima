#include "AI/ProximaGuardActor.h"

#include "AI/ProximaGuardDecision.h"
#include "AI/ProximaGuardHealthComponent.h"
#include "AI/ProximaNpcDeathRecoverySubsystem.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Dom/JsonObject.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Loot/ProximaLootSource.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Net/UnrealNetwork.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
    const TCHAR* GuardCrewMaterialPackage = TEXT("/Game/Characters/ShipCrew/MI_Crew_SecurityGuard");
    const TCHAR* GuardCrewMaterialAsset = TEXT("/Game/Characters/ShipCrew/MI_Crew_SecurityGuard.MI_Crew_SecurityGuard");
    const TCHAR* NpcDeathAnimPackage = TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01");
    const TCHAR* NpcDeathAnimAsset = TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01.MM_Death_Front_01");
    const TCHAR* DefaultGuardWeaponPackage = TEXT("/Game/ShipArt/Weapons/SM_Weapon_AR7C");
    const TCHAR* DefaultGuardWeaponAsset = TEXT("/Game/ShipArt/Weapons/SM_Weapon_AR7C.SM_Weapon_AR7C");
    const TCHAR* LegacyGuardWeaponPackage = TEXT("/Game/ShipArt/Weapons/SM_PressureRivetCarbine");
    const TCHAR* LegacyGuardWeaponAsset = TEXT("/Game/ShipArt/Weapons/SM_PressureRivetCarbine.SM_PressureRivetCarbine");
    const FName GuardWeaponVisualTag(TEXT("ProximaGuardWeaponVisual"));

    void ResolveGuardWeaponMeshPaths(const FName WeaponDefinitionId, const TCHAR*& OutPackagePath, const TCHAR*& OutAssetPath)
    {
        if (WeaponDefinitionId == FName(TEXT("helios.weapon.ar7c")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_AR7C");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_AR7C.SM_Weapon_AR7C");
        }
        else if (WeaponDefinitionId == FName(TEXT("helios.weapon.br47")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_BR47");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_BR47.SM_Weapon_BR47");
        }
        else if (WeaponDefinitionId == FName(TEXT("helios.weapon.kx9")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_KX9");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_KX9.SM_Weapon_KX9");
        }
        else if (WeaponDefinitionId == FName(TEXT("helios.weapon.mcs12")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_MCS12");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_MCS12.SM_Weapon_MCS12");
        }
        else if (WeaponDefinitionId == FName(TEXT("helios.weapon.dm1_762")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_DM1_762");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_DM1_762.SM_Weapon_DM1_762");
        }
        else if (WeaponDefinitionId == FName(TEXT("helios.weapon.lr9s")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_LR9S");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_LR9S.SM_Weapon_LR9S");
        }
        else if (WeaponDefinitionId == FName(TEXT("helios.weapon.hmg556")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_HMG556");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_HMG556.SM_Weapon_HMG556");
        }
        else if (WeaponDefinitionId == FName(TEXT("helios.weapon.cp9")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_CP9");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_CP9.SM_Weapon_CP9");
        }
        else if (WeaponDefinitionId == FName(TEXT("helios.weapon.cp45")))
        {
            OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_CP45");
            OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_CP45.SM_Weapon_CP45");
        }
        else
        {
            OutPackagePath = DefaultGuardWeaponPackage;
            OutAssetPath = DefaultGuardWeaponAsset;
        }
    }

    bool IsValidChannel(ECollisionChannel Channel)
    {
        return static_cast<int32>(Channel) >= 0 && Channel < ECC_MAX;
    }
}

bool FProximaGuardActorConfig::IsValid() const
{
    if (!RaidId.IsValid() || !NpcEntityId.IsValid() || !WeaponId.IsValid() ||
        WeaponDefinition.IsNone() || AmmoDefinition.IsNone() ||
        !::IsValid(CharacterMesh.Get()) || !AnimationClass || !MeshRelativeTransform.IsValid() ||
        !ProximaGuardDecision::IsConfigurationValid(Behavior.SightRange, Behavior.AttackRange, Behavior.SenseInterval,
            Behavior.AttackInterval, Behavior.RetryInterval, Behavior.WarningInterval, Behavior.MaxCandidates) ||
        !FMath::IsFinite(InitialHealth) || InitialHealth <= 0.0f ||
        !FMath::IsFinite(MaxAcceptedDamage) || MaxAcceptedDamage <= 0.0f ||
        !FMath::IsFinite(CollisionRadius) || CollisionRadius <= 0.0f ||
        !FMath::IsFinite(WeaponFireInterval) || WeaponFireInterval <= 0.0f ||
        !FMath::IsFinite(ReloadDuration) || ReloadDuration <= 0.0f ||
        Capacity <= 0 || InitialAmmo <= 0 || InitialAmmo > Capacity ||
        !FMath::IsFinite(HitscanRange) || HitscanRange < Behavior.AttackRange ||
        !FMath::IsFinite(HitscanDamage) || HitscanDamage <= 0.0f ||
        !IsValidChannel(HitscanChannel) || !IsValidChannel(IncomingDamageChannel) ||
        MaxShotTransactions < InitialAmmo || !bApprovedTracePolicy || !bApprovedNoMitigation ||
        (bEnablePatrol && !Patrol.IsValid()))
    {
        return false;
    }

    TSet<FGuid> EquipmentIds;
    EquipmentIds.Add(WeaponId);
    for (const FProximaInventoryItem& Item : AdditionalEquipmentItems)
    {
        if (!Item.InstanceId.IsValid() || EquipmentIds.Contains(Item.InstanceId) ||
            Item.DefinitionId.IsNone() || Item.Quantity <= 0 || Item.RaidInstanceId != RaidId ||
            Item.ProvenanceSource != FName(TEXT("NpcEquipment")) || !Item.TransferHistory.IsEmpty())
        {
            return false;
        }
        EquipmentIds.Add(Item.InstanceId);
    }
    return true;
}

AProximaGuardActor::AProximaGuardActor()
{
    bReplicates = true;
    SetReplicateMovement(false);
    Collision = CreateDefaultSubobject<USphereComponent>(TEXT("GuardCollision"));
    SetRootComponent(Collision);
    Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Collision->SetCollisionResponseToAllChannels(ECR_Ignore);
    Visual = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("GuardVisual"));
    Visual->SetupAttachment(Collision);
    Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Visual->SetVisibility(false, true);
    Guard = CreateDefaultSubobject<UProximaGuardComponent>(TEXT("GuardBehavior"));
    Guard->SetAutoActivate(false);
    Health = CreateDefaultSubobject<UProximaGuardHealthComponent>(TEXT("GuardHealth"));
    Weapon = CreateDefaultSubobject<UProximaWeaponComponent>(TEXT("GuardWeapon"));
    Equipment = CreateDefaultSubobject<UProximaInventoryContainerComponent>(TEXT("GuardEquipment"));
    Equipment->SetIsReplicated(false);
    Hitscan = CreateDefaultSubobject<UProximaHitscanComponent>(TEXT("GuardHitscan"));
    Patrol = CreateDefaultSubobject<UProximaGuardPatrolComponent>(TEXT("GuardPatrol"));
}

void AProximaGuardActor::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    if (HasAuthority())
    {
        Health->BindLethalDamageCommitOnServer(
            FProximaLethalDamageCommit::CreateUObject(this, &AProximaGuardActor::CommitLethalDamageOnServer));
        Health->BindDamageEligibilityOnServer(
            FProximaDamageEligibilityCheck::CreateUObject(this, &AProximaGuardActor::CanReceiveDamageOnServer));
    }
    Health->OnEliminated.AddUniqueDynamic(this, &AProximaGuardActor::HandleEliminated);
}

void AProximaGuardActor::CommitLethalDamageOnServer(const FProximaDamageResult& Damage)
{
    HandleEliminated(Damage.DamageSource.Get());
}

bool AProximaGuardActor::ConfigureGuard(const FProximaGuardActorConfig& Config, FProximaGuardActorPolicies Policies)
{
    UWorld* World = GetWorld();
    const AProximaGameState* Raid = World ? World->GetGameState<AProximaGameState>() : nullptr;
    AProximaGameMode* GameMode = World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
    FGuid CurrentRaidId;
    if (GameMode)
    {
        if (!Policies.ResolveInstigator.IsBound())
        {
            Policies.ResolveInstigator = GameMode->MakeNpcDeathInstigatorResolverOnServer();
        }
        if (!Policies.NpcDeath.IsBound())
        {
            Policies.NpcDeath = GameMode->MakeNpcDeathHandlerOnServer();
        }
    }
    bool bApprovedEquipment = GameMode && Config.IsValid() &&
        GameMode->IsLootItemDefinitionApprovedOnServer(Config.WeaponDefinition, 1);
    if (bApprovedEquipment)
    {
        for (const FProximaInventoryItem& Item : Config.AdditionalEquipmentItems)
        {
            if (!GameMode->IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity))
            {
                bApprovedEquipment = false;
                break;
            }
        }
    }
    if (!HasAuthority() || GetOwner() || !World || World->GetNetMode() == NM_Client || bConfigurationAttempted ||
        !Config.IsValid() || !Policies.IsBound() || !GameMode || !Raid ||
        !World->GetSubsystem<UProximaNpcDeathRecoverySubsystem>() || !Raid->RaidInstanceId.TryToGuid(CurrentRaidId) ||
        CurrentRaidId != Config.RaidId || !IsValid(Guard) || !Guard->IsRegistered() || Guard->IsActive() ||
        !IsValid(Health) || !Health->IsRegistered() || !Health->HasLethalDamageCommitOnServer() ||
        !Health->HasDamageEligibilityOnServer() ||
        !IsValid(Weapon) || !Weapon->IsRegistered() ||
        !IsValid(Equipment) || !Equipment->IsRegistered() || !IsValid(Visual) || !Visual->IsRegistered() ||
        Config.AdditionalEquipmentItems.Num() + 1 > Equipment->GetMaxItemSlots() ||
        !IsValid(Hitscan) || !Hitscan->IsRegistered() || !IsValid(Collision) || !Collision->IsRegistered() ||
        !bApprovedEquipment ||
        (Config.bEnablePatrol && (!IsValid(Patrol) || !Patrol->IsRegistered() || Patrol->IsActive())))
    {
        return false;
    }

    bConfigurationAttempted = true;
    RaidId = Config.RaidId;
    NpcEntityId = Config.NpcEntityId;
    BoundPolicies = MoveTemp(Policies);
    Guard->SetParticipantValidator(FProximaGuardParticipantCheck::CreateUObject(this, &AProximaGuardActor::IsParticipantEligible));
    Weapon->SetEligibilityValidator(FProximaWeaponEligibilityCheck::CreateUObject(this, &AProximaGuardActor::IsWeaponEligible));
    const bool bInstalled = Guard->ConfigureBehavior(Config.Behavior) &&
        Health->InitializeGuardHealth(Config.InitialHealth, Config.MaxAcceptedDamage) &&
        Hitscan->ConfigureHitscan(Weapon, Config.RaidId, Config.WeaponId, Config.WeaponDefinition,
            Config.HitscanRange, Config.HitscanDamage, Config.HitscanChannel, Config.MaxShotTransactions,
            Config.bApprovedTracePolicy, Config.bApprovedNoMitigation,
            FProximaHitscanShotValidator::CreateUObject(this, &AProximaGuardActor::IsShotEligible),
            FProximaHitscanTargetValidator::CreateUObject(this, &AProximaGuardActor::IsTargetEligible)) &&
        Weapon->SetDurableAmmoAuthorityVerifiedOnServer(true) &&
        Weapon->ConfigureWeapon(Config.RaidId, Config.WeaponId, Config.WeaponDefinition, Config.Capacity,
            Config.InitialAmmo, Config.WeaponFireInterval, Config.ReloadDuration, Config.AmmoDefinition,
            EProximaBallisticPolicy::ServerTrace) &&
        (!Config.bEnablePatrol || Patrol->ConfigurePatrol(Config.Patrol, Guard,
            FProximaGuardPatrolEligibility::CreateUObject(this, &AProximaGuardActor::CanAct)));
    if (!bInstalled || !IsValid(this) || IsActorBeingDestroyed() || Health->IsEliminated() || Health->GetHealth() <= 0.0f)
    {
        DisableGuard();
        return false;
    }

    FProximaInventoryItem EquippedWeapon;
    EquippedWeapon.InstanceId = Config.WeaponId;
    EquippedWeapon.DefinitionId = Config.WeaponDefinition;
    EquippedWeapon.Quantity = 1;
    EquippedWeapon.RaidInstanceId = Config.RaidId;
    EquippedWeapon.ProvenanceSource = FName(TEXT("NpcEquipment"));
    if (!Equipment->InitializeContainer(FGuid::NewGuid(), Config.RaidId, this) ||
        !Equipment->AddItem(EquippedWeapon))
    {
        DisableGuard();
        return false;
    }
    for (const FProximaInventoryItem& Item : Config.AdditionalEquipmentItems)
    {
        if (!Equipment->AddItem(Item))
        {
            DisableGuard();
            return false;
        }
    }

    Collision->SetSphereRadius(Config.CollisionRadius);
    Collision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Collision->SetCollisionResponseToChannel(Config.IncomingDamageChannel, ECR_Block);
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    bConfigured = true;
    SetReplicateMovement(Config.bEnablePatrol);
    NpcDeathCommittedHandle = GameMode->OnNpcDeathCommitted().AddUObject(
        this, &AProximaGuardActor::HandleNpcDeathCommitted);
    if (!NpcDeathCommittedHandle.IsValid())
    {
        DisableGuard();
        return false;
    }
    ReplicatedCharacterMesh = Config.CharacterMesh;
    ReplicatedAnimationClass = Config.AnimationClass;
    ReplicatedMeshRelativeTransform = Config.MeshRelativeTransform;
    ApplyReplicatedPresentation();
    Guard->Activate(true);
    if (Config.bEnablePatrol)
    {
        Patrol->Activate(true);
    }
    return true;
}

bool AProximaGuardActor::SpawnConfiguredLootSourcesOnServer()
{
    UWorld* World = GetWorld();
    if (!HasAuthority() || !World || World->GetNetMode() == NM_Client || !bDeathEventDispatched ||
        !IsValid(Health) || !Health->IsEliminated())
    {
        return false;
    }

    if (IsValid(CommittedLootSource))
    {
        return true;
    }
    if (bHasPendingCommittedReceipt)
    {
        RetryCorpsePlacementOnServer();
    }
    return IsValid(CommittedLootSource);
}

bool AProximaGuardActor::RetryPendingDeathEventOnServer()
{
    if (!HasAuthority() || !bDeathEventDispatched || bDeathEventAccepted ||
        !PendingDeathEvent.IsValid() || !BoundPolicies.NpcDeath.IsBound())
    {
        return false;
    }

    const TWeakObjectPtr<AProximaGuardActor> WeakSelf(this);
    const FProximaNpcDeathHandler Handler = BoundPolicies.NpcDeath;
    const FProximaNpcDeathReceipt Receipt = Handler.Execute(PendingDeathEvent);
    const bool bAccepted = Receipt.IsValidFor(PendingDeathEvent);
    if (!WeakSelf.IsValid())
    {
        return bAccepted;
    }
    bDeathEventAccepted = bAccepted;
    if (!bAccepted)
    {
        UE_LOG(LogTemp, Warning, TEXT("NPC death event %s remains pending after authoritative handler rejection."),
            *PendingDeathEvent.EventId.ToString());
    }
    return bDeathEventAccepted;
}

bool AProximaGuardActor::HasActiveRaid() const
{
    const UWorld* World = GetWorld();
    const AProximaGameState* Raid = World ? World->GetGameState<AProximaGameState>() : nullptr;
    FGuid CurrentRaidId;
    return HasAuthority() && !GetOwner() && World && World->GetNetMode() != NM_Client &&
        Raid && Raid->RaidPhase == EProximaRaidPhase::Active &&
        Raid->RaidInstanceId.TryToGuid(CurrentRaidId) && CurrentRaidId == RaidId;
}

bool AProximaGuardActor::CanAct() const
{
    return bConfigured && HasActiveRaid() && IsValid(Health) && !Health->IsEliminated() &&
        Health->GetHealth() > 0.0f && BoundPolicies.Participant.IsBound() && BoundPolicies.Participant.Execute(this);
}

bool AProximaGuardActor::CanReceiveDamageOnServer() const
{
    return bConfigured && HasActiveRaid() && IsValid(Collision) && Collision->IsQueryCollisionEnabled();
}

bool AProximaGuardActor::IsParticipantEligible(const AActor* Actor) const
{
    return CanAct() && IsValid(Actor) && (Actor == this || BoundPolicies.Participant.Execute(Actor));
}

bool AProximaGuardActor::IsWeaponEligible(const AActor* Actor) const
{
    return Actor == this && CanAct() && BoundPolicies.WeaponEligibility.IsBound() &&
        BoundPolicies.WeaponEligibility.Execute(Actor);
}

bool AProximaGuardActor::IsShotEligible(const FProximaAcceptedShot& Shot) const
{
    return Shot.Attacker == this && CanAct() && BoundPolicies.Shot.IsBound() && BoundPolicies.Shot.Execute(Shot);
}

bool AProximaGuardActor::IsTargetEligible(const FProximaAcceptedShot& Shot, const AActor* Target) const
{
    return Shot.Attacker == this && IsParticipantEligible(Target) && Target != this &&
        BoundPolicies.Target.IsBound() && BoundPolicies.Target.Execute(Shot, Target);
}

void AProximaGuardActor::HandleNpcDeathCommitted(
    const FProximaNpcDeathEvent& Event, const FProximaNpcDeathReceipt& Receipt)
{
    FGuid LootCustodyId;
    FGuid CorpseContainerId;
    if (!HasAuthority() || !bDeathEventDispatched || !PendingDeathEvent.IsValid() ||
        Event.EventId != PendingDeathEvent.EventId || Event.VictimActor.Get() != this ||
        Event.VictimRole != EProximaNpcRole::Combatant || Event.RaidInstanceId != RaidId ||
        Event.VictimEntityId != PendingDeathEvent.VictimEntityId ||
        !Receipt.IsValidFor(Event) || !Receipt.IsValidFor(PendingDeathEvent) ||
        !FGuid::ParseExact(Receipt.LootCustodyId, EGuidFormats::DigitsLower, LootCustodyId) ||
        !FGuid::ParseExact(Receipt.CorpseContainerId, EGuidFormats::DigitsLower, CorpseContainerId))
    {
        return;
    }

    const FProximaNpcDeathReceipt* ExistingReceipt =
        bHasPendingCommittedReceipt ? &PendingCommittedDeathReceipt : nullptr;
    if (ExistingReceipt)
    {
        if (Receipt.LootCustodyId != ExistingReceipt->LootCustodyId ||
            Receipt.CorpseContainerId != ExistingReceipt->CorpseContainerId ||
            Receipt.SnapshotRevision != ExistingReceipt->SnapshotRevision)
        {
            UE_LOG(LogTemp, Warning, TEXT("NPC death event %s received a conflicting replay after custody commit."),
                *Event.EventId.ToString());
            return;
        }
    }
    else
    {
        PendingCommittedDeathReceipt = Receipt;
        bHasPendingCommittedReceipt = true;
    }

    RetryCorpsePlacementOnServer();
}

void AProximaGuardActor::RetryCorpsePlacementOnServer()
{
    UWorld* World = GetWorld();
    if (!HasAuthority() || !World || !bHasPendingCommittedReceipt || bCustodyReadInFlight ||
        IsValid(CommittedLootSource))
    {
        return;
    }
    if (!HasActiveRaid())
    {
        const AProximaGameState* Raid = World->GetGameState<AProximaGameState>();
        FGuid CurrentRaidId;
        if (Raid && Raid->RaidPhase == EProximaRaidPhase::Paused &&
            Raid->RaidInstanceId.TryToGuid(CurrentRaidId) && CurrentRaidId == RaidId)
        {
            World->GetTimerManager().SetTimer(CorpsePlacementRetryTimer, this,
                &AProximaGuardActor::RetryCorpsePlacementOnServer, 1.0f, false);
        }
        return;
    }

    auto BuildCustodyReceipt = [](const FProximaNpcDeathReceipt& InReceipt, FProximaLootCustodyCommitReceipt& OutCustody) -> bool
    {
        OutCustody = FProximaLootCustodyCommitReceipt();
        OutCustody.EventId = InReceipt.EventId;
        OutCustody.SnapshotRevision = InReceipt.SnapshotRevision;
        OutCustody.bClaimAvailable = InReceipt.bClaimAvailable;
        OutCustody.Items = InReceipt.Items;
        return FGuid::ParseExact(InReceipt.LootCustodyId, EGuidFormats::DigitsLower, OutCustody.LootCustodyId) &&
            FGuid::ParseExact(InReceipt.CorpseContainerId, EGuidFormats::DigitsLower, OutCustody.CorpseContainerId) &&
            OutCustody.LootCustodyId.IsValid() && OutCustody.CorpseContainerId.IsValid();
    };

    UGameInstance* GameInstance = World->GetGameInstance();
    UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
    FName MapId;
    const bool bHasApprovedMap = World->GetOutermost() &&
        UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(World->GetOutermost()->GetName(), MapId);
    const bool bCanQueryLiveService = Api && (Api->IsLocalListenServerMode() || Api->IsDedicatedServerMode()) && bHasApprovedMap;

    if (!bCanQueryLiveService)
    {
        FProximaLootCustodyCommitReceipt CustodyReceipt;
        if (BuildCustodyReceipt(PendingCommittedDeathReceipt, CustodyReceipt) &&
            TryPublishCorpseLootSourceOnServer(CustodyReceipt))
        {
            return;
        }
        World->GetTimerManager().SetTimer(CorpsePlacementRetryTimer, this,
            &AProximaGuardActor::RetryCorpsePlacementOnServer, 0.5f, false);
        return;
    }

    bCustodyReadInFlight = true;
    const TWeakObjectPtr<AProximaGuardActor> WeakSelf(this);
    FString Failure;
    const bool bQueued = Api->GetNpcDeathCurrentCustody(MapId.ToString(), RaidId, PendingDeathEvent.EventId,
        FProximaGameApiCompletion::CreateLambda([WeakSelf, BuildCustodyReceipt](const FProximaGameApiResponse& Response)
        {
            AProximaGuardActor* Self = WeakSelf.Get();
            if (!Self || Self->IsActorBeingDestroyed()) return;
            Self->bCustodyReadInFlight = false;
            UWorld* CurrentWorld = Self->GetWorld();
            if (!CurrentWorld || IsValid(Self->CommittedLootSource)) return;
            if (!Self->HasActiveRaid())
            {
                Self->RetryCorpsePlacementOnServer();
                return;
            }

            FString EventId, Custody, Container, State;
            double Revision = 0.0;
            bool bAvailable = false;
            const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
            const FProximaNpcDeathReceipt& Receipt = Self->PendingCommittedDeathReceipt;
            const bool bExactOriginal = Response.bSucceeded && Response.Body.IsValid() &&
                Response.Body->TryGetStringField(TEXT("event_id"), EventId) &&
                EventId == Receipt.EventId.ToString(EGuidFormats::DigitsLower) &&
                Response.Body->TryGetStringField(TEXT("loot_custody_id"), Custody) &&
                Custody == Receipt.LootCustodyId &&
                Response.Body->TryGetStringField(TEXT("corpse_container_id"), Container) &&
                Container == Receipt.CorpseContainerId &&
                Response.Body->TryGetNumberField(TEXT("snapshot_revision"), Revision) &&
                Revision == static_cast<double>(Receipt.SnapshotRevision) &&
                Response.Body->TryGetStringField(TEXT("state"), State) && State == TEXT("AVAILABLE") &&
                Response.Body->TryGetBoolField(TEXT("claim_available"), bAvailable) && bAvailable &&
                Response.Body->TryGetArrayField(TEXT("items"), Items) && Items &&
                Items->Num() == Receipt.Items.Num() && Items->Num() > 0;
            if (bExactOriginal)
            {
                FProximaLootCustodyCommitReceipt CustodyReceipt;
                if (BuildCustodyReceipt(Receipt, CustodyReceipt) &&
                    Self->TryPublishCorpseLootSourceOnServer(CustodyReceipt))
                {
                    return;
                }
                if (UProximaNpcDeathRecoverySubsystem* Recovery = CurrentWorld->GetSubsystem<UProximaNpcDeathRecoverySubsystem>())
                {
                    Recovery->NotifyCustodyFailureOnServer(Self->PendingDeathEvent.EventId,
                        TEXT("Corpse loot floor placement was temporarily blocked; retrying."));
                }
                CurrentWorld->GetTimerManager().SetTimer(Self->CorpsePlacementRetryTimer, Self,
                    &AProximaGuardActor::RetryCorpsePlacementOnServer, 1.5f, false);
                return;
            }

            if (UProximaNpcDeathRecoverySubsystem* Recovery = CurrentWorld->GetSubsystem<UProximaNpcDeathRecoverySubsystem>())
                Recovery->NotifyCustodyFailureOnServer(Self->PendingDeathEvent.EventId,
                    Response.bSucceeded ? TEXT("Current custody changed; complete equipment reconciliation is unavailable.")
                        : Response.ErrorMessage);
            if (!Response.bSucceeded && Response.bRetryable)
                CurrentWorld->GetTimerManager().SetTimer(Self->CorpsePlacementRetryTimer, Self,
                    &AProximaGuardActor::RetryCorpsePlacementOnServer, 2.0f, false);
        }), Failure);
    if (!bQueued)
    {
        bCustodyReadInFlight = false;
        // If the receipt is already committed on the server, still publish locally when outbox read isn't available.
        FProximaLootCustodyCommitReceipt CustodyReceipt;
        if (BuildCustodyReceipt(PendingCommittedDeathReceipt, CustodyReceipt) &&
            TryPublishCorpseLootSourceOnServer(CustodyReceipt))
        {
            return;
        }
        if (UProximaNpcDeathRecoverySubsystem* Recovery = World->GetSubsystem<UProximaNpcDeathRecoverySubsystem>())
            Recovery->NotifyCustodyFailureOnServer(PendingDeathEvent.EventId, Failure);
        World->GetTimerManager().SetTimer(CorpsePlacementRetryTimer, this,
            &AProximaGuardActor::RetryCorpsePlacementOnServer, 2.0f, false);
    }
}

bool AProximaGuardActor::ResolveCorpsePlacementCandidateOnServer(const AActor* Guard, const FVector2D& Offset,
    const float Radius, FVector& OutCandidate)
{
    UWorld* World = IsValid(Guard) ? Guard->GetWorld() : nullptr;
    if (!IsValid(Guard) || !Guard->HasAuthority() || !World || !World->GetPhysicsScene() ||
        !FMath::IsFinite(Radius) || Radius <= 0.0f || Guard->GetActorLocation().ContainsNaN() ||
        !FMath::IsFinite(Offset.X) || !FMath::IsFinite(Offset.Y)) return false;
    const FVector Origin = Guard->GetActorLocation();
    const FVector Probe = Origin + FVector(Offset.X, Offset.Y, 0.0);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaCorpsePlacement), false, Guard);
    FCollisionObjectQueryParams FloorObjects;
    FloorObjects.AddObjectTypesToQuery(ECC_WorldStatic);
    FHitResult Floor;
    if (!World->LineTraceSingleByObjectType(Floor, Probe + FVector(0, 0, 80),
        Probe - FVector(0, 0, 300), FloorObjects, Params) || Floor.bStartPenetrating ||
        Floor.ImpactPoint.ContainsNaN() || Floor.ImpactNormal.ContainsNaN() || Floor.ImpactNormal.Z < 0.7f) return false;
    const FVector Candidate = Floor.ImpactPoint + FVector(0, 0, Radius + 2.0f);
    if (World->OverlapBlockingTestByChannel(Candidate, FQuat::Identity, ECC_Visibility,
        FCollisionShape::MakeSphere(Radius), Params)) return false;
    FHitResult PathHit;
    if (World->LineTraceSingleByChannel(PathHit, Origin, Candidate, ECC_Visibility, Params)) return false;
    OutCandidate = Candidate;
    return true;
}

bool AProximaGuardActor::FindCorpsePlacementLocationOnServer(const AActor* Guard, const float Radius, FVector& OutLocation)
{
    const float ClearanceRadius = FMath::Max(Radius, 40.0f);
    FVector Candidate = FVector::ZeroVector;
    if (ResolveCorpsePlacementCandidateOnServer(Guard, FVector2D::ZeroVector, Radius, Candidate))
    {
        OutLocation = Candidate;
        return true;
    }
    constexpr float FallbackDistances[] = { 60.0f, 110.0f };
    for (const float Distance : FallbackDistances)
    {
        for (int32 Direction = 0; Direction < 8; ++Direction)
        {
            const float AngleRadians = FMath::DegreesToRadians(static_cast<float>(Direction) * 45.0f);
            const FVector2D Offset(FMath::Cos(AngleRadians) * Distance, FMath::Sin(AngleRadians) * Distance);
            if (ResolveCorpsePlacementCandidateOnServer(Guard, Offset, ClearanceRadius, Candidate))
            {
                OutLocation = Candidate;
                return true;
            }
        }
    }
    return false;
}

bool AProximaGuardActor::TryPublishCorpseLootSourceOnServer(const FProximaLootCustodyCommitReceipt& CustodyReceipt)
{
    UWorld* World = GetWorld();
    if (!HasAuthority() || !World || !HasActiveRaid() || !IsValid(Equipment))
    {
        return false;
    }
    if (IsValid(CommittedLootSource))
    {
        return true;
    }

    FVector PlacementLocation = FVector::ZeroVector;
    if (!FindCorpsePlacementLocationOnServer(this, 35.0f, PlacementLocation))
    {
        return false;
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AProximaLootSource* LootSource = World->SpawnActor<AProximaLootSource>(
        PlacementLocation, FRotator::ZeroRotator, SpawnParams);
    if (!IsValid(LootSource))
    {
        return false;
    }
    if (!LootSource->InitializeNpcCorpseLootOnServer(CustodyReceipt, Equipment))
    {
        LootSource->Destroy();
        return false;
    }
    CommittedLootSource = LootSource;
    bHasPendingCommittedReceipt = false;
    World->GetTimerManager().ClearTimer(CorpsePlacementRetryTimer);
    return true;
}

void AProximaGuardActor::HandleEliminated(AActor* DamageSource)
{
    if (!HasAuthority() || bDeathEventDispatched || !bConfigured || !IsValid(Health))
    {
        return;
    }

    TStrongObjectPtr<AProximaGuardActor> KeepAlive(this);
    const FProximaDamageResult& DamageResult = Health->GetLastAppliedDamageResult();
    if (!DamageResult.bEliminated || DamageResult.Target != this || !DamageResult.TransactionId.IsValid())
    {
        return;
    }

    bDeathEventDispatched = true;
    FProximaNpcDeathEvent DeathEvent;
    DeathEvent.EventId = DamageResult.TransactionId;
    DeathEvent.RaidInstanceId = RaidId;
    DeathEvent.VictimEntityId = NpcEntityId;
    DeathEvent.VictimRole = EProximaNpcRole::Combatant;
    DeathEvent.VictimActor = this;
    DeathEvent.InstigatorActor = DamageSource;
    DeathEvent.Damage = DamageResult.Damage;
    DeathEvent.WeaponInstanceId = DamageResult.DamageContext.WeaponInstanceId;
    DeathEvent.WeaponDefinitionId = DamageResult.DamageContext.WeaponDefinitionId;
    DeathEvent.FinalDamageSource = DamageResult.DamageContext.FinalDamageSource;
    if (IsValid(Equipment))
    {
        DeathEvent.EquipmentItems = Equipment->GetItems();
    }

    PendingDeathEvent = DeathEvent;
    UWorld* DeathWorld = GetWorld();
    UProximaNpcDeathRecoverySubsystem* Recovery = DeathWorld
        ? DeathWorld->GetSubsystem<UProximaNpcDeathRecoverySubsystem>() : nullptr;
    if (!Recovery || !Recovery->TrackDeathOnServer(DeathEvent))
    {
        UE_LOG(LogTemp, Error, TEXT("Guard death %s could not be tracked for recovery."), *DeathEvent.EventId.ToString());
        DisableGuard();
        return;
    }
    const TWeakObjectPtr<AProximaGuardActor> WeakSelf(this);
    FProximaParticipantId InstigatorPlayerId;
    const FProximaNpcDeathInstigatorResolver Resolver = BoundPolicies.ResolveInstigator;
    if (Resolver.IsBound() && Resolver.Execute(DamageSource, InstigatorPlayerId) && InstigatorPlayerId.IsValid())
    {
        DeathEvent.InstigatorPlayerId = MoveTemp(InstigatorPlayerId);
    }
    if (!WeakSelf.IsValid() || IsActorBeingDestroyed()) return;
    PendingDeathEvent = DeathEvent;
    if (!DeathEvent.IsValid() || !BoundPolicies.NpcDeath.IsBound())
    {
        UE_LOG(LogTemp, Error, TEXT("NPC death event %s has no valid authoritative handler."),
            *DeathEvent.EventId.ToString());
    }
    else
    {
        const FProximaNpcDeathHandler Handler = BoundPolicies.NpcDeath;
        const FProximaNpcDeathReceipt Receipt = Handler.Execute(DeathEvent);
        const bool bAccepted = Receipt.IsValidFor(DeathEvent);
        if (WeakSelf.IsValid())
        {
            WeakSelf->bDeathEventAccepted = bAccepted;
        }
        if (!bAccepted)
        {
            UE_LOG(LogTemp, Warning, TEXT("NPC death event %s was rejected by the authoritative raid death handler."),
                *DeathEvent.EventId.ToString());
        }
    }
    if (WeakSelf.IsValid())
    {
        WeakSelf->bReplicatedEliminated = true;
        WeakSelf->DisableGuard();
        WeakSelf->ApplyDeathPresentation();
        WeakSelf->ForceNetUpdate();
    }
}

void AProximaGuardActor::DisableGuard()
{
    bConfigured = false;
    if (IsValid(Guard))
    {
        Guard->Deactivate();
    }
    if (IsValid(Patrol))
    {
        Patrol->Deactivate();
    }
    if (IsValid(Weapon))
    {
        Weapon->DisableWeapon(TEXT("GuardUnavailable"));
    }
    if (IsValid(Collision))
    {
        Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
}

void AProximaGuardActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (UWorld* World = GetWorld())
    {
        if (UProximaNpcDeathRecoverySubsystem* Recovery = World->GetSubsystem<UProximaNpcDeathRecoverySubsystem>())
            Recovery->NotifyActorLostOnServer(PendingDeathEvent.EventId, this);
    }
    if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(CorpsePlacementRetryTimer);
    if (NpcDeathCommittedHandle.IsValid())
    {
        if (AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr)
        {
            GameMode->OnNpcDeathCommitted().Remove(NpcDeathCommittedHandle);
        }
        NpcDeathCommittedHandle.Reset();
    }
    if (HasAuthority())
    {
        DisableGuard();
    }
    Super::EndPlay(EndPlayReason);
}

void AProximaGuardActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AProximaGuardActor, ReplicatedCharacterMesh);
    DOREPLIFETIME(AProximaGuardActor, ReplicatedAnimationClass);
    DOREPLIFETIME(AProximaGuardActor, ReplicatedMeshRelativeTransform);
    DOREPLIFETIME(AProximaGuardActor, bReplicatedEliminated);
}

void AProximaGuardActor::OnRep_GuardPresentation()
{
    ApplyReplicatedPresentation();
    if (bReplicatedEliminated)
    {
        ApplyDeathPresentation();
    }
}

void AProximaGuardActor::OnRep_GuardEliminated()
{
    if (bReplicatedEliminated)
    {
        if (IsValid(Collision))
        {
            Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        }
        ApplyDeathPresentation();
    }
}

void AProximaGuardActor::ApplyReplicatedPresentation()
{
    if (!IsValid(Visual))
    {
        return;
    }
    UStaticMeshComponent* WeaponVisual = nullptr;
    TArray<UStaticMeshComponent*> StaticMeshes;
    GetComponents<UStaticMeshComponent>(StaticMeshes);
    for (UStaticMeshComponent* Candidate : StaticMeshes)
    {
        if (IsValid(Candidate) && Candidate->ComponentHasTag(GuardWeaponVisualTag))
        {
            WeaponVisual = Candidate;
            break;
        }
    }
    if (IsValid(ReplicatedCharacterMesh) && IsValid(ReplicatedAnimationClass.Get()))
    {
        Visual->SetSkeletalMesh(ReplicatedCharacterMesh);
        Visual->SetAnimInstanceClass(ReplicatedAnimationClass);
        Visual->SetRelativeTransform(ReplicatedMeshRelativeTransform);
        if (!IsRunningDedicatedServer() && FPackageName::DoesPackageExist(GuardCrewMaterialPackage))
        {
            if (UMaterialInterface* GuardMat = LoadObject<UMaterialInterface>(nullptr, GuardCrewMaterialAsset))
            {
                const int32 NumMaterials = Visual->GetNumMaterials();
                for (int32 SlotIndex = 0; SlotIndex < NumMaterials; ++SlotIndex)
                {
                    Visual->SetMaterial(SlotIndex, GuardMat);
                }
            }
        }
        if (!IsRunningDedicatedServer())
        {
            const FName WeaponDefId = IsValid(Weapon) ? Weapon->GetWeaponDefinitionId() : NAME_None;
            const TCHAR* WeaponPkg = nullptr;
            const TCHAR* WeaponAsset = nullptr;
            ResolveGuardWeaponMeshPaths(WeaponDefId, WeaponPkg, WeaponAsset);
            UStaticMesh* WeaponMesh = nullptr;
            if (WeaponPkg && FPackageName::DoesPackageExist(WeaponPkg))
            {
                WeaponMesh = LoadObject<UStaticMesh>(nullptr, WeaponAsset);
            }
            if (!WeaponMesh && FPackageName::DoesPackageExist(DefaultGuardWeaponPackage))
            {
                WeaponMesh = LoadObject<UStaticMesh>(nullptr, DefaultGuardWeaponAsset);
            }
            if (!WeaponMesh && FPackageName::DoesPackageExist(LegacyGuardWeaponPackage))
            {
                WeaponMesh = LoadObject<UStaticMesh>(nullptr, LegacyGuardWeaponAsset);
            }
            if (WeaponMesh)
            {
                if (!IsValid(WeaponVisual))
                {
                    WeaponVisual = NewObject<UStaticMeshComponent>(this, TEXT("GuardWeaponVisual"));
                    WeaponVisual->ComponentTags.Add(GuardWeaponVisualTag);
                    WeaponVisual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    WeaponVisual->SetCollisionResponseToAllChannels(ECR_Ignore);
                    WeaponVisual->SetCanEverAffectNavigation(false);
                    AddInstanceComponent(WeaponVisual);
                    WeaponVisual->RegisterComponent();
                }
                WeaponVisual->SetStaticMesh(WeaponMesh);
                const FName HandSocket(TEXT("hand_r"));
                if (Visual->DoesSocketExist(HandSocket))
                {
                    WeaponVisual->AttachToComponent(Visual, FAttachmentTransformRules::SnapToTargetNotIncludingScale, HandSocket);
                    WeaponVisual->SetRelativeLocationAndRotation(FVector(8.0f, 0.0f, 0.0f), FRotator(0.0f, 90.0f, 0.0f));
                }
                else
                {
                    WeaponVisual->AttachToComponent(Visual, FAttachmentTransformRules::KeepRelativeTransform);
                    WeaponVisual->SetRelativeLocationAndRotation(FVector(20.0f, 18.0f, 115.0f), FRotator(0.0f, 90.0f, 0.0f));
                }
                WeaponVisual->SetVisibility(true, false);
            }
        }
        Visual->SetVisibility(true, true);
    }
    else
    {
        if (IsValid(WeaponVisual))
        {
            WeaponVisual->SetVisibility(false, false);
        }
        Visual->SetVisibility(false, true);
    }
}

void AProximaGuardActor::ApplyDeathPresentation()
{
    if (IsRunningDedicatedServer() || !IsValid(Visual) || !Visual->IsVisible())
    {
        return;
    }
    if (FPackageName::DoesPackageExist(NpcDeathAnimPackage))
    {
        if (UAnimSequence* DeathAnim = LoadObject<UAnimSequence>(nullptr, NpcDeathAnimAsset))
        {
            Visual->PlayAnimation(DeathAnim, false);
            return;
        }
    }
    FTransform CollapsedTransform = ReplicatedMeshRelativeTransform;
    FRotator CollapsedRotation = CollapsedTransform.Rotator();
    CollapsedRotation.Pitch = -90.0f;
    CollapsedTransform.SetRotation(CollapsedRotation.Quaternion());
    FVector CollapsedLocation = CollapsedTransform.GetLocation();
    if (IsValid(Collision))
    {
        CollapsedLocation.Z -= Collision->GetScaledSphereRadius() * 0.5f;
    }
    CollapsedTransform.SetLocation(CollapsedLocation);
    Visual->SetRelativeTransform(CollapsedTransform);
}
