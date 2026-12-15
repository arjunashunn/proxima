#include "Player/ProximaCharacterMovement.h"

#include "Player/ProximaCharacter.h"

uint8 UProximaCharacterMovement::EncodeIntent(const uint8 Stance, const bool bRun)
{
	return (Stance & 3u) | (bRun ? 4u : 0u);
}

bool UProximaCharacterMovement::DecodeIntent(const uint8 Intent, uint8& OutStance, bool& bOutRun)
{
	OutStance = Intent & 3u;
	bOutRun = (Intent & 4u) != 0;
	return (Intent & ~7u) == 0 && OutStance <= 2u && (!bOutRun || OutStance == 0u);
}

void FProximaSavedMove::Clear()
{
	Super::Clear();
	Intent = 0;
}

void FProximaSavedMove::SetMoveFor(ACharacter* Character, float InDeltaTime, const FVector& NewAccel, FNetworkPredictionData_Client_Character& ClientData)
{
	Super::SetMoveFor(Character, InDeltaTime, NewAccel, ClientData);
	const UProximaCharacterMovement* Movement = Character ? Cast<UProximaCharacterMovement>(Character->GetCharacterMovement()) : nullptr;
	Intent = Movement ? Movement->GetDesiredIntent() : 0;
}

uint8 FProximaSavedMove::GetCompressedFlags() const
{
	uint8 Flags = Super::GetCompressedFlags();
	Flags &= ~FLAG_WantsToCrouch;
	if (Intent & 1u) Flags |= FLAG_Custom_0;
	if (Intent & 2u) Flags |= FLAG_Custom_1;
	if (Intent & 4u) Flags |= FLAG_Custom_2;
	return Flags;
}

bool FProximaSavedMove::CanCombineWith(const FSavedMovePtr& NewMove, ACharacter* Character, float MaxDelta) const
{
	const FProximaSavedMove* Other = static_cast<const FProximaSavedMove*>(NewMove.Get());
	return Other && Intent == Other->Intent && Super::CanCombineWith(NewMove, Character, MaxDelta);
}

bool FProximaSavedMove::IsImportantMove(const FSavedMovePtr& LastAckedMove) const
{
	const FProximaSavedMove* Other = static_cast<const FProximaSavedMove*>(LastAckedMove.Get());
	return !Other || Intent != Other->Intent || Super::IsImportantMove(LastAckedMove);
}

FProximaClientPredictionData::FProximaClientPredictionData(const UCharacterMovementComponent& Movement)
	: FNetworkPredictionData_Client_Character(Movement)
{
}

FSavedMovePtr FProximaClientPredictionData::AllocateNewMove()
{
	return FSavedMovePtr(new FProximaSavedMove());
}

void FProximaMoveResponse::ServerFillResponseData(const UCharacterMovementComponent& Movement, const FClientAdjustment& Adjustment)
{
	FCharacterMoveResponseDataContainer::ServerFillResponseData(Movement, Adjustment);
	const UProximaCharacterMovement* ProximaMovement = Cast<UProximaCharacterMovement>(&Movement);
	bHasIntent = !Adjustment.bAckGoodMove && ProximaMovement &&
		ProximaMovement->GetCorrectionSnapshot(Adjustment.TimeStamp, AuthoritativeIntent);
}

bool FProximaMoveResponse::Serialize(UCharacterMovementComponent& Movement, FArchive& Ar, UPackageMap* PackageMap)
{
	if (!FCharacterMoveResponseDataContainer::Serialize(Movement, Ar, PackageMap))
	{
		return false;
	}
	if (IsCorrection())
	{
		uint8 HasIntent = bHasIntent ? 1u : 0u;
		Ar.SerializeBits(&HasIntent, 1);
		bHasIntent = HasIntent != 0;
		if (bHasIntent)
		{
			if (Ar.IsLoading())
			{
				AuthoritativeIntent = 0;
			}
			Ar.SerializeBits(&AuthoritativeIntent, 3);
		}
	}
	return !Ar.IsError();
}

UProximaCharacterMovement::UProximaCharacterMovement()
{
	SetMoveResponseDataContainer(MoveResponse);
}

void UProximaCharacterMovement::RequestStance(const uint8 Stance)
{
	if (Stance <= 2u)
	{
		const bool bKeepRun = Stance == 0u && (DesiredIntent & 3u) == 0u && (DesiredIntent & 4u) != 0;
		DesiredIntent = EncodeIntent(Stance, bKeepRun);
	}
}

void UProximaCharacterMovement::RequestRun(const bool bRun)
{
	const uint8 Stance = DesiredIntent & 3u;
	if (!bRun || Stance == 0u)
	{
		DesiredIntent = EncodeIntent(Stance, bRun);
	}
}

void UProximaCharacterMovement::ResetIntentForOwnershipLoss()
{
	const AProximaCharacter* Character = Cast<AProximaCharacter>(CharacterOwner);
	DesiredIntent = EncodeIntent(Character ? static_cast<uint8>(Character->GetMovementStance()) : 0u, false);
}

void UProximaCharacterMovement::SyncTrustedAuthorityState()
{
	const AProximaCharacter* Character = Cast<AProximaCharacter>(CharacterOwner);
	if (!Character || !Character->HasAuthority())
	{
		return;
	}
	if (!bApplyingIntent)
	{
		DesiredIntent = EncodeIntent(static_cast<uint8>(Character->GetMovementStance()), Character->GetMovementGait() == EProximaPlayerGait::Run);
	}
	ForceAuthoritativeCorrection();
}

void UProximaCharacterMovement::ForceAuthoritativeCorrection()
{
	if (HasPredictionData_Server())
	{
		GetPredictionData_Server_Character()->bForceClientUpdate = true;
	}
}

void UProximaCharacterMovement::PerformMovement(float DeltaTime)
{
	AProximaCharacter* Character = Cast<AProximaCharacter>(CharacterOwner);
	if (Character && (Character->GetLocalRole() == ROLE_AutonomousProxy ||
		(Character->HasAuthority() && (bProcessingRemoteMove || Character->IsLocallyControlled()))))
	{
		uint8 Stance = 0;
		bool bRun = false;
		const bool bValid = DecodeIntent(DesiredIntent, Stance, bRun);
		bApplyingIntent = true;
		const bool bApplied = bValid && Character->ApplyMovementIntent(
			static_cast<EProximaPlayerStance>(Stance), bRun ? EProximaPlayerGait::Run : EProximaPlayerGait::Walk);
		bApplyingIntent = false;
		if (Character->HasAuthority() && !bApplied)
		{
			ForceAuthoritativeCorrection();
		}
	}
	Super::PerformMovement(DeltaTime);
}

void UProximaCharacterMovement::UpdateFromCompressedFlags(uint8 Flags)
{
	Super::UpdateFromCompressedFlags(Flags & ~FSavedMove_Character::FLAG_WantsToCrouch);
	DesiredIntent = ((Flags & FSavedMove_Character::FLAG_Custom_0) ? 1u : 0u) |
		((Flags & FSavedMove_Character::FLAG_Custom_1) ? 2u : 0u) |
		((Flags & FSavedMove_Character::FLAG_Custom_2) ? 4u : 0u);
}

FNetworkPredictionData_Client* UProximaCharacterMovement::GetPredictionData_Client() const
{
	if (!ClientPredictionData)
	{
		UProximaCharacterMovement* MutableThis = const_cast<UProximaCharacterMovement*>(this);
		MutableThis->ClientPredictionData = new FProximaClientPredictionData(*this);
	}
	return ClientPredictionData;
}

bool UProximaCharacterMovement::ClientUpdatePositionAfterServerUpdate()
{
	const uint8 CurrentIntent = DesiredIntent;
	const bool bReplayed = Super::ClientUpdatePositionAfterServerUpdate();
	DesiredIntent = CurrentIntent;
	return bReplayed;
}

void UProximaCharacterMovement::ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData)
{
	bProcessingRemoteMove = true;
	Super::ServerMove_PerformMovement(MoveData);
	bProcessingRemoteMove = false;
	if (HasPredictionData_Server() && CharacterOwner)
	{
		const FNetworkPredictionData_Server_Character* Data = GetPredictionData_Server_Character();
		const FClientAdjustment& Pending = Data->PendingAdjustment;
		if (!Pending.bAckGoodMove && Pending.TimeStamp > 0.0f &&
			Pending.TimeStamp == MoveData.TimeStamp && Data->CurrentClientTimeStamp == MoveData.TimeStamp)
		{
			const AProximaCharacter* Character = Cast<AProximaCharacter>(CharacterOwner);
			if (Character)
			{
				CorrectionTimeStamp = Pending.TimeStamp;
				CorrectionIntent = EncodeIntent(static_cast<uint8>(Character->GetMovementStance()),
					Character->GetMovementGait() == EProximaPlayerGait::Run);
			}
		}
	}
}

bool UProximaCharacterMovement::GetCorrectionSnapshot(const float TimeStamp, uint8& OutIntent) const
{
	if (TimeStamp != CorrectionTimeStamp)
	{
		return false;
	}
	OutIntent = CorrectionIntent;
	return true;
}

void UProximaCharacterMovement::ClientHandleMoveResponse(const FCharacterMoveResponseDataContainer& Response)
{
	const FProximaMoveResponse& ProximaResponse = static_cast<const FProximaMoveResponse&>(Response);
	const FNetworkPredictionData_Client_Character* Data = HasPredictionData_Client() ? GetPredictionData_Client_Character() : nullptr;
	const int32 MoveIndex = Data ? Data->GetSavedMoveIndex(Response.ClientAdjustment.TimeStamp) : INDEX_NONE;
	uint8 Stance = 0;
	bool bRun = false;
	if (Response.IsCorrection() && (!ProximaResponse.bHasIntent ||
		!DecodeIntent(ProximaResponse.AuthoritativeIntent, Stance, bRun)))
	{
		return;
	}
	Super::ClientHandleMoveResponse(Response);
	if (Response.IsCorrection() && ProximaResponse.bHasIntent && MoveIndex != INDEX_NONE && HasPredictionData_Client())
	{
		Data = GetPredictionData_Client_Character();
		AProximaCharacter* Character = Cast<AProximaCharacter>(CharacterOwner);
		if (Character && Data->bUpdatePosition && Data->LastAckedMove.IsValid() &&
			Data->LastAckedMove->TimeStamp == Response.ClientAdjustment.TimeStamp)
		{
			Character->ApplyMovementCorrection(static_cast<EProximaPlayerStance>(Stance),
				bRun ? EProximaPlayerGait::Run : EProximaPlayerGait::Walk);
			bForceNextFloorCheck = true;
		}
	}
}
