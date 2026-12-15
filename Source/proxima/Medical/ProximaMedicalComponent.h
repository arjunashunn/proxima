#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "ProximaMedicalComponent.generated.h"

// These structures are server-to-server contracts, not client RPC payloads.
struct FProximaMedicalRequest
{
    FGuid ActionId;
    FString RaidId;
    FString ParticipantId;
    FGuid ItemInstanceId;
    FName ItemDefinitionId;
    FGuid ReservationId;

    bool operator==(const FProximaMedicalRequest& Other) const
    {
        return ActionId == Other.ActionId && RaidId == Other.RaidId &&
            ParticipantId == Other.ParticipantId && ItemInstanceId == Other.ItemInstanceId &&
            ItemDefinitionId == Other.ItemDefinitionId && ReservationId == Other.ReservationId;
    }
};

struct FProximaMedicalEffect
{
    FName DefinitionId;
    FName Version;
    float HealthRecovery = 0.0f;
    float DurationSeconds = 0.0f;
};

enum class EProximaMedicalActionStatus : uint8
{
    Treating,
    Completed,
    Interrupted
};

struct FProximaMedicalAction
{
    FProximaMedicalRequest Request;
    FProximaMedicalEffect Effect;
    double StartedAt = 0.0;
    double CompletesAt = 0.0;
    FGuid DamageAtStart;
    FGuid CommitReceiptId;
    EProximaMedicalActionStatus Status = EProximaMedicalActionStatus::Treating;
    FName InterruptionReason;
};

// All four delegates must be installed by trusted server code. Returning true
// for a client-provided "verified" flag is not receipt verification.
DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaResolveMedicalEffect,
    const FProximaMedicalRequest&, FProximaMedicalEffect&);
DECLARE_DELEGATE_RetVal_OneParam(bool, FProximaMedicalEligibility, const FProximaMedicalRequest&);
DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaVerifyMedicalReservation,
    const FProximaMedicalRequest&, const FProximaMedicalEffect&);
DECLARE_DELEGATE_RetVal_ThreeParams(bool, FProximaVerifyMedicalCommit,
    const FProximaMedicalRequest&, const FProximaMedicalEffect&, const FGuid&);

UCLASS(ClassGroup=(Medical), meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaMedicalComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaMedicalComponent();

    bool ConfigureOnServer(UProximaHealthComponent* InHealth,
        FProximaResolveMedicalEffect InResolveEffect, FProximaMedicalEligibility InEligibility,
        FProximaVerifyMedicalReservation InVerifyReservation, FProximaVerifyMedicalCommit InVerifyCommit);

    bool StartOnServer(const FProximaMedicalRequest& Request);
    bool CompleteOnServer(const FGuid& ActionId, const FGuid& CommitReceiptId);
    bool InterruptOnServer(const FGuid& ActionId, FName Reason);
    bool GetActionOnServer(const FGuid& ActionId, FProximaMedicalAction& OutAction) const;

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UFUNCTION()
    void HandleDamage(const FProximaDamageResult& Result);

    bool IsServerReady() const;
    void InterruptActive(FName Reason);

    UPROPERTY()
    TObjectPtr<UProximaHealthComponent> Health;

    FProximaResolveMedicalEffect ResolveEffect;
    FProximaMedicalEligibility Eligibility;
    FProximaVerifyMedicalReservation VerifyReservation;
    FProximaVerifyMedicalCommit VerifyCommit;
    TMap<FGuid, FProximaMedicalAction> Actions;
    TMap<FGuid, FGuid> UsedReceipts;
    FGuid ActiveActionId;
    bool bProcessing = false;
};
