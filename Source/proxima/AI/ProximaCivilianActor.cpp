#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaNpcDeathRecoverySubsystem.h"

#include "AI/ProximaNpcHealthComponent.h"
#include "AI/ProximaGuardActor.h"
#include "AI/ProximaGuardComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Net/UnrealNetwork.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "TimerManager.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
    const TCHAR* CivilianCrewMaterialPackage = TEXT("/Game/Characters/ShipCrew/MI_Crew_Civilian");
    const TCHAR* CivilianCrewMaterialAsset = TEXT("/Game/Characters/ShipCrew/MI_Crew_Civilian.MI_Crew_Civilian");
    const TCHAR* CivilianDeathAnimPackage = TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01");
    const TCHAR* CivilianDeathAnimAsset = TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01.MM_Death_Front_01");

    bool IsValidDamageChannel(const ECollisionChannel Channel)
    {
        return static_cast<int32>(Channel) >= 0 && Channel < ECC_MAX;
    }

    bool IsValidProviderId(const FString& Id)
    {
        if (Id.IsEmpty()) return true;
        if (Id.Len() > 128) return false;
        for (const TCHAR Char : Id)
        {
            if (!((Char >= TEXT('A') && Char <= TEXT('Z')) ||
                (Char >= TEXT('a') && Char <= TEXT('z')) ||
                (Char >= TEXT('0') && Char <= TEXT('9')) ||
                Char == TEXT('_') || Char == TEXT('.') || Char == TEXT(':') || Char == TEXT('-')))
                return false;
        }
        return true;
    }
}

bool FProximaCivilianActorConfig::IsValid() const
{
    return RaidId.IsValid() && NpcEntityId.IsValid() && IsValidProviderId(MissionProviderId) &&
        FMath::IsFinite(InitialHealth) && InitialHealth > 0.0f &&
        FMath::IsFinite(MaxAcceptedDamage) && MaxAcceptedDamage > 0.0f &&
        FMath::IsFinite(CollisionRadius) && CollisionRadius > 0.0f &&
        IsValidDamageChannel(IncomingDamageChannel) &&
        ::IsValid(CharacterMesh.Get()) && AnimationClass &&
        MeshRelativeTransform.IsValid() && Routine.IsValid();
}

AProximaCivilianActor::AProximaCivilianActor()
{
    PrimaryActorTick.bCanEverTick = true;
    bReplicates = true;
    SetReplicateMovement(true);
    Collision = CreateDefaultSubobject<USphereComponent>(TEXT("CivilianCollision"));
    SetRootComponent(Collision);
    Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Collision->SetCollisionResponseToAllChannels(ECR_Ignore);
    Health = CreateDefaultSubobject<UProximaNpcHealthComponent>(TEXT("CivilianHealth"));
    Visual = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("CivilianVisual"));
    Visual->SetupAttachment(Collision);
    Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Visual->SetVisibility(false, true);
    Routine = CreateDefaultSubobject<UProximaCivilianRoutineComponent>(TEXT("CivilianRoutine"));
}

void AProximaCivilianActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (HasAuthority() && bConfigured &&
        (!IsValid(Routine) || !Routine->IsOperational()))
    {
        bConfigured = false;
        ReplicatedMissionProviderId.Reset();
        ReplicatedCollisionRadius = 0.0f;
        ReplicatedIncomingDamageChannel = ECC_MAX;
        bReactingToViolence = false;
        if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(ViolenceReactionTimer);
        if (IsValid(Collision)) Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ForceNetUpdate();
    }
}

void AProximaCivilianActor::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    if (HasAuthority())
    {
        Health->BindLethalDamageCommitOnServer(
            FProximaLethalDamageCommit::CreateUObject(this, &AProximaCivilianActor::CommitLethalDamageOnServer));
        Health->BindDamageEligibilityOnServer(
            FProximaDamageEligibilityCheck::CreateUObject(this, &AProximaCivilianActor::CanReceiveDamageOnServer));
    }
    Health->OnEliminated.AddUniqueDynamic(this, &AProximaCivilianActor::OnEliminated);
}

void AProximaCivilianActor::CommitLethalDamageOnServer(const FProximaDamageResult& Damage)
{
    HandleEliminated(Damage.DamageSource.Get());
}

bool AProximaCivilianActor::ConfigureCivilian(const FProximaCivilianActorConfig& Config,
    FProximaCivilianActorPolicies Policies)
{
    UWorld* World = GetWorld();
    const AProximaGameState* Raid = World ? World->GetGameState<AProximaGameState>() : nullptr;
    AProximaGameMode* GameMode = World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
    FGuid CurrentRaidId;
    if (!HasAuthority() || GetOwner() || !World || World->GetNetMode() == NM_Client || bConfigurationAttempted ||
        !Config.IsValid() || !Policies.IsBound() || !GameMode || !Raid ||
        !World->GetSubsystem<UProximaNpcDeathRecoverySubsystem>() || !Raid->RaidInstanceId.TryToGuid(CurrentRaidId) ||
        CurrentRaidId != Config.RaidId || !IsValid(Collision) || !Collision->IsRegistered() ||
        !IsValid(Health) || !Health->IsRegistered() || !Health->HasLethalDamageCommitOnServer() ||
        !Health->HasDamageEligibilityOnServer() ||
        !IsValid(Visual) || !Visual->IsRegistered() ||
        !IsValid(Routine) || !Routine->IsRegistered() || !World->GetPhysicsScene() ||
        FVector::DistSquared(GetActorLocation(), Config.Routine.Post) >
            FMath::Square(static_cast<double>(Config.Routine.AcceptanceRadius)))
    {
        return false;
    }

    FCollisionQueryParams PlacementParams(SCENE_QUERY_STAT(ProximaCivilianPlacement), false, this);
    const FCollisionShape PlacementShape = FCollisionShape::MakeSphere(Config.CollisionRadius);
    if (World->OverlapBlockingTestByChannel(GetActorLocation(), FQuat::Identity, ECC_Pawn, PlacementShape, PlacementParams) ||
        World->OverlapBlockingTestByChannel(GetActorLocation(), FQuat::Identity, ECC_Visibility, PlacementShape, PlacementParams) ||
        World->OverlapBlockingTestByChannel(GetActorLocation(), FQuat::Identity, ECC_Camera, PlacementShape, PlacementParams))
    {
        return false;
    }

    bConfigurationAttempted = true;
    RaidId = Config.RaidId;
    NpcEntityId = Config.NpcEntityId;
    BoundPolicies = MoveTemp(Policies);
    if (!Health->InitializeNpcHealth(Config.InitialHealth, Config.MaxAcceptedDamage))
    {
        Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        return false;
    }

    Collision->SetSphereRadius(Config.CollisionRadius);
    Collision->SetCollisionObjectType(ECC_WorldDynamic);
    Collision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    Collision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Collision->SetCollisionResponseToChannel(Config.IncomingDamageChannel, ECR_Block);
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    ReplicatedCharacterMesh = Config.CharacterMesh;
    ReplicatedAnimationClass = Config.AnimationClass;
    ReplicatedMeshRelativeTransform = Config.MeshRelativeTransform;
    ReplicatedCollisionRadius = Config.CollisionRadius;
    ReplicatedIncomingDamageChannel = Config.IncomingDamageChannel;
    ReplicatedMissionProviderId = Config.MissionProviderId;
    ApplyReplicatedPresentation();
    bConfigured = true;

    const FProximaCivilianRoutineEligibility Eligibility =
        FProximaCivilianRoutineEligibility::CreateUObject(this, &AProximaCivilianActor::CanFollowRoutine);
    if (!Routine->ConfigureRoutine(Config.Routine, Collision, Eligibility))
    {
        bConfigured = false;
        Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ReplicatedCharacterMesh = nullptr;
        ReplicatedAnimationClass = nullptr;
        ReplicatedCollisionRadius = 0.0f;
        ReplicatedIncomingDamageChannel = ECC_MAX;
        ReplicatedMissionProviderId.Reset();
        ApplyReplicatedPresentation();
        Visual->SetVisibility(false, true);
        return false;
    }
    return true;
}

FString AProximaCivilianActor::GetMissionProviderId() const
{
    return IsValid(Health) && Health->IsEliminated() ? FString() : ReplicatedMissionProviderId;
}

FText AProximaCivilianActor::GetInteractionPrompt_Implementation() const
{
    return GetMissionProviderId().IsEmpty()
        ? FText::GetEmpty() : FText::FromString(TEXT("Speak to crew member"));
}

bool AProximaCivilianActor::CanInteract_Implementation(AActor* InteractingActor) const
{
    const UWorld* World = GetWorld();
    const AProximaGameMode* GameMode = World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
    const APawn* Pawn = Cast<APawn>(InteractingActor);
    return HasAuthority() && !ReplicatedMissionProviderId.IsEmpty() && IsConfiguredForRaid(RaidId) &&
        GameMode && Pawn && GameMode->IsActiveParticipant(Pawn);
}

bool AProximaCivilianActor::Interact_Implementation(AActor* InteractingActor)
{
    return CanInteract_Implementation(InteractingActor);
}

bool AProximaCivilianActor::IsConfiguredForRaid(const FGuid& ExpectedRaidId) const
{
    const UWorld* World = GetWorld();
    const AProximaGameState* Raid = World ? World->GetGameState<AProximaGameState>() : nullptr;
    FGuid CurrentRaidId;
    return bConfigured && HasAuthority() && ExpectedRaidId.IsValid() && RaidId == ExpectedRaidId &&
        Raid && Raid->RaidPhase == EProximaRaidPhase::Active &&
        Raid->RaidInstanceId.TryToGuid(CurrentRaidId) && CurrentRaidId == RaidId &&
        IsValid(Health) && !Health->IsEliminated() && Health->GetHealth() > 0.0f &&
        IsValid(Visual) && IsValid(Visual->GetSkeletalMeshAsset()) && IsValid(Routine) && Routine->IsOperational();
}

bool AProximaCivilianActor::CanFollowRoutine() const
{
    return IsConfiguredForRaid(RaidId);
}

bool AProximaCivilianActor::CanReceiveDamageOnServer() const
{
    return IsConfiguredForRaid(RaidId) && IsValid(Collision) && Collision->IsQueryCollisionEnabled();
}

bool AProximaCivilianActor::IsReactingToViolence() const
{
    return bReactingToViolence && IsValid(Health) && !Health->IsEliminated();
}

void AProximaCivilianActor::NotifyNearbyDamageOnServer(const FProximaDamageResult& Damage)
{
    AActor* Target = Damage.Target.Get();
    UWorld* World = IsValid(Target) ? Target->GetWorld() : nullptr;
    if (!World || !Target->HasAuthority() || World->GetNetMode() == NM_Client) return;
    for (TActorIterator<AProximaCivilianActor> It(World); It; ++It)
    {
        if (IsValid(*It)) It->ObserveDamageOnServer(Damage);
    }
}

bool AProximaCivilianActor::ObserveDamageOnServer(const FProximaDamageResult& Damage)
{
    constexpr double WitnessRange = 1500.0;
    constexpr float ReactionSeconds = 3.0f;
    UWorld* World = GetWorld();
    AActor* Target = Damage.Target.Get();
    const UProximaHealthComponent* TargetHealth = IsValid(Target)
        ? Target->FindComponentByClass<UProximaHealthComponent>() : nullptr;
    if (!HasAuthority() || !World || !IsConfiguredForRaid(RaidId) || !IsValid(Target) ||
        Target->GetWorld() != World || !Target->HasAuthority() || !IsValid(TargetHealth) ||
        !Damage.TransactionId.IsValid() || !IsValid(Routine)) return false;
    const FProximaDamageResult& Actual = TargetHealth->GetLastAppliedDamageResult();
    if (Actual.TransactionId != Damage.TransactionId || Actual.Target.Get() != Target ||
        Actual.DamageSource != Damage.DamageSource || Actual.Damage != Damage.Damage ||
        Actual.DamageContext.WeaponInstanceId != Damage.DamageContext.WeaponInstanceId ||
        Actual.DamageContext.WeaponDefinitionId != Damage.DamageContext.WeaponDefinitionId ||
        Actual.DamageContext.FinalDamageSource != Damage.DamageContext.FinalDamageSource ||
        !FMath::IsFinite(Damage.Damage) || Damage.Damage <= 0.0f ||
        GetActorLocation().ContainsNaN() || Target->GetActorLocation().ContainsNaN() ||
        FVector::DistSquared(GetActorLocation(), Target->GetActorLocation()) > FMath::Square(WitnessRange)) return false;

    if (Target != this)
    {
        FHitResult Hit;
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaCivilianWitness), false, this);
        if (World->LineTraceSingleByChannel(Hit, GetActorLocation(), Target->GetActorLocation(),
            ECC_Visibility, Params) && Hit.GetActor() != Target) return false;
    }
    if (!Routine->PauseForViolenceOnServer(ReactionSeconds)) return false;
    bReactingToViolence = true;
    World->GetTimerManager().SetTimer(ViolenceReactionTimer, this,
        &AProximaCivilianActor::EndViolenceReactionOnServer, ReactionSeconds, false);
    ForceNetUpdate();
    return true;
}

void AProximaCivilianActor::EndViolenceReactionOnServer()
{
    if (HasAuthority() && bReactingToViolence)
    {
        bReactingToViolence = false;
        ForceNetUpdate();
    }
}

bool AProximaCivilianActor::MatchesLethalEventOnServer(const FProximaNpcDeathEvent& Event) const
{
    if (!HasAuthority() || !bDeathEventDispatched || !IsValid(Health) || !Health->IsEliminated() ||
        Event.VictimRole != EProximaNpcRole::Civilian || Event.VictimActor.Get() != this ||
        !Event.IsValid() || Event.RaidInstanceId != RaidId || Event.VictimEntityId != NpcEntityId ||
        Event.InstigatorPlayerId.Value != PendingDeathEvent.InstigatorPlayerId.Value)
    {
        return false;
    }
    const FProximaDamageResult& Damage = Health->GetLastAppliedDamageResult();
    return Damage.bEliminated && Damage.Target.Get() == this && Damage.TransactionId == Event.EventId &&
        Damage.DamageSource.Get() == Event.InstigatorActor.Get() && Damage.Damage == Event.Damage &&
        Damage.DamageContext.WeaponInstanceId == Event.WeaponInstanceId &&
        Damage.DamageContext.WeaponDefinitionId == Event.WeaponDefinitionId &&
        Damage.DamageContext.FinalDamageSource == Event.FinalDamageSource;
}

bool AProximaCivilianActor::RetryPendingDeathEventOnServer()
{
    if (!HasAuthority() || !bDeathEventDispatched || bDeathEventAccepted ||
        !PendingDeathEvent.IsValid() || !BoundPolicies.NpcDeath.IsBound())
    {
        return false;
    }

    const TWeakObjectPtr<AProximaCivilianActor> WeakSelf(this);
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
        UE_LOG(LogTemp, Warning, TEXT("Civilian death event %s remains pending after authoritative handler rejection."),
            *PendingDeathEvent.EventId.ToString());
    }
    return bDeathEventAccepted;
}

void AProximaCivilianActor::HandleEliminated(AActor* DamageSource)
{
    if (!HasAuthority() || !bConfigured || bDeathEventDispatched || !IsValid(Health))
    {
        return;
    }

    TStrongObjectPtr<AProximaCivilianActor> KeepAlive(this);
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
    DeathEvent.VictimRole = EProximaNpcRole::Civilian;
    DeathEvent.VictimActor = this;
    DeathEvent.InstigatorActor = DamageSource;
    DeathEvent.Damage = DamageResult.Damage;
    DeathEvent.WeaponInstanceId = DamageResult.DamageContext.WeaponInstanceId;
    DeathEvent.WeaponDefinitionId = DamageResult.DamageContext.WeaponDefinitionId;
    DeathEvent.FinalDamageSource = DamageResult.DamageContext.FinalDamageSource;

    PendingDeathEvent = DeathEvent;
    UWorld* DeathWorld = GetWorld();
    UProximaNpcDeathRecoverySubsystem* Recovery = DeathWorld
        ? DeathWorld->GetSubsystem<UProximaNpcDeathRecoverySubsystem>() : nullptr;
    if (!Recovery || !Recovery->TrackDeathOnServer(DeathEvent))
    {
        UE_LOG(LogTemp, Error, TEXT("Civilian death %s could not be tracked for recovery."), *DeathEvent.EventId.ToString());
        bConfigured = false;
        ReplicatedMissionProviderId.Reset();
        ReplicatedCollisionRadius = 0.0f;
        ReplicatedIncomingDamageChannel = ECC_MAX;
        bReactingToViolence = false;
        if (IsValid(Collision)) Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        if (IsValid(Routine)) Routine->Deactivate();
        ForceNetUpdate();
        return;
    }
    const TWeakObjectPtr<AProximaCivilianActor> WeakSelf(this);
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
        UE_LOG(LogTemp, Error, TEXT("Civilian death event %s has no valid authoritative handler."),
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
            UE_LOG(LogTemp, Warning, TEXT("Civilian death event %s was rejected by the authoritative raid death handler."),
                *DeathEvent.EventId.ToString());
        }
    }

    if (WeakSelf.IsValid() && !WeakSelf->IsActorBeingDestroyed() &&
        DeathEvent.IsValid() && DeathEvent.InstigatorPlayerId.IsValid())
    {
        if (UWorld* World = WeakSelf->GetWorld())
        {
            for (TActorIterator<AProximaGuardActor> It(World); It; ++It)
            {
                if (UProximaGuardComponent* Guard = It->GetGuardComponent())
                {
                    Guard->AlertCivilianDeathOnServer(DeathEvent);
                }
            }
        }
    }

    if (WeakSelf.IsValid())
    {
        WeakSelf->bConfigured = false;
        WeakSelf->bReplicatedEliminated = true;
        WeakSelf->ReplicatedMissionProviderId.Reset();
        WeakSelf->ReplicatedCollisionRadius = 0.0f;
        WeakSelf->ReplicatedIncomingDamageChannel = ECC_MAX;
        WeakSelf->bReactingToViolence = false;
        if (UWorld* World = WeakSelf->GetWorld())
            World->GetTimerManager().ClearTimer(WeakSelf->ViolenceReactionTimer);
        if (IsValid(WeakSelf->Collision))
        {
            WeakSelf->Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        }
        if (IsValid(WeakSelf->Routine))
        {
            WeakSelf->Routine->Deactivate();
        }
        WeakSelf->ApplyDeathPresentation();
        WeakSelf->ForceNetUpdate();
    }
}

void AProximaCivilianActor::OnEliminated(AActor* DamageSource)
{
    if (!HasAuthority())
    {
        if (IsValid(Collision))
        {
            Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        }
        bReactingToViolence = false;
        ApplyDeathPresentation();
    }
    HandleEliminated(DamageSource);
}

void AProximaCivilianActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (UWorld* World = GetWorld())
    {
        if (UProximaNpcDeathRecoverySubsystem* Recovery = World->GetSubsystem<UProximaNpcDeathRecoverySubsystem>())
            Recovery->NotifyActorLostOnServer(PendingDeathEvent.EventId, this);
    }
    if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(ViolenceReactionTimer);
    BoundPolicies.ResolveInstigator.Unbind();
    BoundPolicies.NpcDeath.Unbind();
    if (IsValid(Routine))
    {
        Routine->Deactivate();
    }
    Super::EndPlay(EndPlayReason);
}

void AProximaCivilianActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AProximaCivilianActor, ReplicatedCharacterMesh);
    DOREPLIFETIME(AProximaCivilianActor, ReplicatedAnimationClass);
    DOREPLIFETIME(AProximaCivilianActor, ReplicatedMeshRelativeTransform);
    DOREPLIFETIME(AProximaCivilianActor, ReplicatedCollisionRadius);
    DOREPLIFETIME(AProximaCivilianActor, ReplicatedIncomingDamageChannel);
    DOREPLIFETIME(AProximaCivilianActor, bReactingToViolence);
    DOREPLIFETIME(AProximaCivilianActor, bReplicatedEliminated);
    DOREPLIFETIME(AProximaCivilianActor, ReplicatedMissionProviderId);
}

void AProximaCivilianActor::OnRep_CivilianPresentation()
{
    ApplyReplicatedPresentation();
    if (bReplicatedEliminated)
    {
        ApplyDeathPresentation();
    }
}

void AProximaCivilianActor::OnRep_CivilianEliminated()
{
    if (bReplicatedEliminated)
    {
        if (IsValid(Collision))
        {
            Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        }
        bReactingToViolence = false;
        ApplyDeathPresentation();
    }
}

void AProximaCivilianActor::ApplyReplicatedPresentation()
{
    if (!IsValid(Visual))
    {
        return;
    }

    const bool bHasPresentation = IsValid(ReplicatedCharacterMesh) && IsValid(ReplicatedAnimationClass.Get());
    if (!HasAuthority() && IsValid(Collision))
    {
        const bool bCanTrace = bHasPresentation && !bReplicatedEliminated &&
            FMath::IsFinite(ReplicatedCollisionRadius) &&
            ReplicatedCollisionRadius > 0.0f && IsValidDamageChannel(ReplicatedIncomingDamageChannel) &&
            IsValid(Health) && !Health->IsEliminated();
        if (bCanTrace)
        {
            Collision->SetSphereRadius(ReplicatedCollisionRadius);
            Collision->SetCollisionObjectType(ECC_WorldDynamic);
            Collision->SetCollisionResponseToAllChannels(ECR_Ignore);
            Collision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
            Collision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
            Collision->SetCollisionResponseToChannel(ReplicatedIncomingDamageChannel, ECR_Block);
        }
        Collision->SetCollisionEnabled(bCanTrace ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
    }
    if (bHasPresentation)
    {
        Visual->SetSkeletalMesh(ReplicatedCharacterMesh);
        Visual->SetRelativeTransform(ReplicatedMeshRelativeTransform);
        Visual->SetAnimInstanceClass(ReplicatedAnimationClass);
        if (!IsRunningDedicatedServer() && FPackageName::DoesPackageExist(CivilianCrewMaterialPackage))
        {
            if (UMaterialInterface* CivilianMat = LoadObject<UMaterialInterface>(nullptr, CivilianCrewMaterialAsset))
            {
                const int32 NumMaterials = Visual->GetNumMaterials();
                for (int32 SlotIndex = 0; SlotIndex < NumMaterials; ++SlotIndex)
                {
                    Visual->SetMaterial(SlotIndex, CivilianMat);
                }
            }
        }
        Visual->SetVisibility(true, true);
    }
    else
    {
        Visual->SetVisibility(false, true);
    }
}

void AProximaCivilianActor::ApplyDeathPresentation()
{
    if (IsRunningDedicatedServer() || !IsValid(Visual) || !Visual->IsVisible())
    {
        return;
    }
    if (FPackageName::DoesPackageExist(CivilianDeathAnimPackage))
    {
        if (UAnimSequence* DeathAnim = LoadObject<UAnimSequence>(nullptr, CivilianDeathAnimAsset))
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
