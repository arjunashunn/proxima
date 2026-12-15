#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaBossEncounter.generated.h"

class AProximaGameMode;
class AActor;
class UProximaHealthComponent;
class FJsonObject;

UENUM()
enum class EProximaBossActionKind : uint8
{
    SingleTargetAttack,
    AreaAttack,
    Reposition,
    DefensiveAction
};

UENUM()
enum class EProximaBossTargetPolicy : uint8
{
    Required,
    Optional,
    None
};

UENUM()
enum class EProximaBossEncounterState : uint8
{
    Disabled,
    Idle,
    Telegraph,
    AwaitingResolution,
    Recovery,
    Defeated
};

UENUM()
enum class EProximaBossEncounterEventKind : uint8
{
    PhaseChanged,
    TelegraphStarted,
    TelegraphCancelled,
    ActionRequested,
    ActionResolved,
    Defeated,
    Disabled
};

struct PROXIMA_API FProximaBossAbilityDefinition
{
    FName AbilityId;
    EProximaBossActionKind ActionKind = EProximaBossActionKind::SingleTargetAttack;
    EProximaBossTargetPolicy TargetPolicy = EProximaBossTargetPolicy::Required;
    float MinimumRangeCm = 0.0f;
    float MaximumRangeCm = 0.0f;
    float TelegraphSeconds = 0.0f;
    float RecoverySeconds = 0.0f;
    float CooldownSeconds = 0.0f;
};

struct PROXIMA_API FProximaBossPhaseDefinition
{
    FName PhaseId;
    float HealthThreshold = 0.0f;
    TArray<FName> AbilityIds;
};

struct PROXIMA_API FProximaBossEncounterDefinition
{
    FName BossId;
    FString RoleDescription;
    int32 Revision = 0;
    int32 MaxCandidates = 0;
    TArray<FProximaBossAbilityDefinition> Abilities;
    TArray<FProximaBossPhaseDefinition> Phases;

    bool IsValid(FString* OutFailureReason = nullptr) const;
    static bool ParseCatalog(const TSharedPtr<FJsonObject>& Catalog,
        TArray<FProximaBossEncounterDefinition>& OutDefinitions, FString& OutFailureReason);
};

struct PROXIMA_API FProximaBossTargetCandidate
{
    TWeakObjectPtr<AActor> Actor;
    float DistanceCm = 0.0f;
    bool bServerVisible = false;
};

struct PROXIMA_API FProximaBossEncounterFrame
{
    double ServerTimeSeconds = 0.0;
    uint64 FrameSequence = 0;
    float HealthFraction = 0.0f;
    TArray<FProximaBossTargetCandidate> Targets;
};

struct PROXIMA_API FProximaBossActionIntent
{
    FGuid RaidId;
    FGuid BossEntityId;
    // Volatile correlation only; this ID is not a durable idempotency or recovery key.
    FGuid RequestId;
    FName BossId;
    FName PhaseId;
    FName AbilityId;
    EProximaBossActionKind ActionKind = EProximaBossActionKind::SingleTargetAttack;
    uint64 ActionSequence = 0;
    TWeakObjectPtr<AActor> Target;
};

struct PROXIMA_API FProximaBossEncounterEvent
{
    EProximaBossEncounterEventKind Kind = EProximaBossEncounterEventKind::Disabled;
    EProximaBossEncounterState State = EProximaBossEncounterState::Disabled;
    FGuid RaidId;
    FGuid BossEntityId;
    FName BossId;
    FName PhaseId;
    FName AbilityId;
    uint64 EventSequence = 0;
    uint64 ActionSequence = 0;
    FGuid RequestId;
};

struct PROXIMA_API FProximaBossEncounterOutput
{
    EProximaBossEncounterState State = EProximaBossEncounterState::Disabled;
    bool bPhaseChanged = false;
    bool bTelegraphStarted = false;
    bool bTelegraphCancelled = false;
    bool bActionRequested = false;
    bool bActionResolved = false;
    bool bDefeated = false;
    FProximaBossEncounterEvent Event;
    FProximaBossActionIntent ActionIntent;
};

class PROXIMA_API FProximaBossEncounterMachine
{
public:
    bool ConfigureOnServer(const FProximaBossEncounterDefinition& Definition, const FGuid& RaidId,
        const FGuid& BossEntityId, bool bHasAuthority);
    bool AdvanceOnServer(const FProximaBossEncounterFrame& Frame, bool bHasAuthority,
        FProximaBossEncounterOutput& OutOutput);
    bool ResolveActionOnServer(const FGuid& RequestId, uint64 ActionSequence, bool bAccepted,
        double ServerTimeSeconds, bool bHasAuthority, FProximaBossEncounterOutput& OutOutput);
    void DisableOnServer(bool bHasAuthority, FProximaBossEncounterOutput& OutOutput);

    EProximaBossEncounterState GetState() const { return State; }
    int32 GetPhaseIndex() const { return CurrentPhaseIndex; }

private:
    FProximaBossEncounterDefinition Definition;
    FGuid RaidId;
    FGuid BossEntityId;
    EProximaBossEncounterState State = EProximaBossEncounterState::Disabled;
    int32 CurrentPhaseIndex = INDEX_NONE;
    int32 NextAbilityIndex = 0;
    uint64 LastFrameSequence = 0;
    uint64 ActionSequence = 0;
    uint64 EventSequence = 0;
    double LastFrameTimeSeconds = -1.0;
    double StateDeadlineSeconds = 0.0;
    FGuid PendingRequestId;
    uint64 PendingActionSequence = 0;
    FName PendingAbilityId;
    TWeakObjectPtr<AActor> PendingTarget;
    TMap<FName, double> CooldownUntil;

    int32 SelectPhase(float HealthFraction) const;
    const FProximaBossAbilityDefinition* FindAbility(FName AbilityId) const;
    void SetEvent(FProximaBossEncounterOutput& Output, EProximaBossEncounterEventKind Kind,
        FName AbilityId = NAME_None, FGuid RequestId = FGuid());
};

DECLARE_DELEGATE_RetVal_ThreeParams(bool, FProximaBossBossIdentityAuthorization,
    const FGuid&, const FName&, const FGuid&);
DECLARE_DELEGATE_RetVal_OneParam(TArray<FProximaBossTargetCandidate>,
    FProximaBossTargetProvider, const FGuid&);
DECLARE_DELEGATE_RetVal_OneParam(bool, FProximaBossActionExecutor,
    const FProximaBossActionIntent&);
DECLARE_DELEGATE_OneParam(FProximaBossPresentationSink, const FProximaBossEncounterEvent&);

struct PROXIMA_API FProximaBossEncounterPolicies
{
    FProximaBossBossIdentityAuthorization IdentityAuthorization;
    FProximaBossTargetProvider TargetProvider;
    FProximaBossActionExecutor ActionExecutor;
    FProximaBossPresentationSink Presentation;

    bool IsBound() const
    {
        return IdentityAuthorization.IsBound() && TargetProvider.IsBound() &&
            ActionExecutor.IsBound() && Presentation.IsBound();
    }
};

struct PROXIMA_API FProximaBossEncounterMetrics
{
    uint64 ServerFrames = 0;
    uint64 RejectedFrames = 0;
    uint64 CandidateCount = 0;
    uint64 ActionRequests = 0;
    uint64 RejectedActionRequests = 0;
    uint64 RejectedActionReceipts = 0;
    uint64 PhaseChanges = 0;
    uint64 ActionResolutions = 0;
    double TotalTickMilliseconds = 0.0;
    double MaximumTickMilliseconds = 0.0;
};

UCLASS(ClassGroup=(AI), NotBlueprintable, meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaBossEncounterComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaBossEncounterComponent();
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType,
        FActorComponentTickFunction* ThisTickFunction) override;

    bool ConfigureOnServer(const FProximaBossEncounterDefinition& Definition, const FGuid& RaidId,
        const FGuid& BossEntityId, FProximaBossEncounterPolicies Policies);
    bool ResolveActionOnServer(const FGuid& RequestId, uint64 ActionSequence, bool bAccepted);
    const FProximaBossEncounterMetrics& GetServerMetrics() const { return Metrics; }
    EProximaBossEncounterState GetEncounterState() const { return Machine.GetState(); }

private:
    FProximaBossEncounterMachine Machine;
    FProximaBossEncounterPolicies BoundPolicies;
    FProximaBossEncounterMetrics Metrics;
    TWeakObjectPtr<AProximaGameMode> BoundGameMode;
    TWeakObjectPtr<UProximaHealthComponent> BoundHealth;
    FGuid RaidId;
    FGuid BossEntityId;
    FName BossId;
    uint64 FrameSequence = 0;
    int32 MaxCandidates = 0;
    bool bConfigured = false;
    bool bConfigurationAttempted = false;

    bool HasActiveRaidOnServer() const;
    bool CollectFrameOnServer(FProximaBossEncounterFrame& OutFrame);
    void PublishEventOnServer(const FProximaBossEncounterOutput& Output);
    void DisableOnServer();
};
