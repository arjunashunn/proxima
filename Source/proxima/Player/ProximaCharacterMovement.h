#pragma once

#include "CoreMinimal.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "ProximaCharacterMovement.generated.h"

struct FProximaMoveResponse : FCharacterMoveResponseDataContainer
{
	uint8 AuthoritativeIntent = 0;
	bool bHasIntent = false;

	virtual void ServerFillResponseData(const UCharacterMovementComponent& Movement, const FClientAdjustment& Adjustment) override;
	virtual bool Serialize(UCharacterMovementComponent& Movement, FArchive& Ar, UPackageMap* PackageMap) override;
};

class FProximaSavedMove : public FSavedMove_Character
{
public:
	using Super = FSavedMove_Character;
	uint8 Intent = 0;
	virtual void Clear() override;
	virtual void SetMoveFor(ACharacter* Character, float InDeltaTime, const FVector& NewAccel, FNetworkPredictionData_Client_Character& ClientData) override;
	virtual uint8 GetCompressedFlags() const override;
	virtual bool CanCombineWith(const FSavedMovePtr& NewMove, ACharacter* Character, float MaxDelta) const override;
	virtual bool IsImportantMove(const FSavedMovePtr& LastAckedMove) const override;
};

class FProximaClientPredictionData : public FNetworkPredictionData_Client_Character
{
public:
	explicit FProximaClientPredictionData(const UCharacterMovementComponent& Movement);
	virtual FSavedMovePtr AllocateNewMove() override;
};

UCLASS()
class PROXIMA_API UProximaCharacterMovement : public UCharacterMovementComponent
{
	GENERATED_BODY()

public:
	UProximaCharacterMovement();
	uint8 GetDesiredIntent() const { return DesiredIntent; }
	void RequestStance(uint8 Stance);
	void RequestRun(bool bRun);
	void ResetIntentForOwnershipLoss();
	void SyncTrustedAuthorityState();
	virtual void PerformMovement(float DeltaTime) override;
	virtual void UpdateFromCompressedFlags(uint8 Flags) override;
	virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;
	virtual bool ClientUpdatePositionAfterServerUpdate() override;
	virtual void ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData) override;
	virtual void ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& Response) override;

	bool GetCorrectionSnapshot(float TimeStamp, uint8& OutIntent) const;
	static uint8 EncodeIntent(uint8 Stance, bool bRun);
	static bool DecodeIntent(uint8 Intent, uint8& OutStance, bool& bOutRun);

protected:
	virtual bool ShouldUsePackedMovementRPCs() const override { return true; }

private:
	friend class FProximaMovementPredictionAutomationTest;
	void ForceAuthoritativeCorrection();
	uint8 DesiredIntent = 0;
	uint8 CorrectionIntent = 0;
	float CorrectionTimeStamp = -1.0f;
	bool bApplyingIntent = false;
	bool bProcessingRemoteMove = false;
	FProximaMoveResponse MoveResponse;
};
