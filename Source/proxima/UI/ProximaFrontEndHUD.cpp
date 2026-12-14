#include "UI/ProximaFrontEndHUD.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Raid/ProximaGameState.h"
#include "UI/ProximaFrontendCharacterPreview.h"
#include "Engine/TextureRenderTarget2D.h"

bool FProximaFrontendVisibility::ShowsMenu(const AProximaGameState* State)
{
	return !IsValid(State) || State->FrontendMode != EProximaFrontendMode::Raid;
}

bool AProximaFrontEndHUD::IsPrimaryMenuContext() const
{
	const UWorld* World = GetWorld();
	const AProximaGameState* State = World ? World->GetGameState<AProximaGameState>() : nullptr;
	return IsMissionProviderOverlayOpen() || FProximaFrontendVisibility::ShowsMenu(State);
}

bool AProximaFrontEndHUD::SetCharacterPreviewAppearance(const FString& AccountId, USkeletalMesh* Mesh, TSubclassOf<UAnimInstance> AnimationClass)
{
	if (AccountId.IsEmpty() || !IsValid(Mesh) || !IsValid(PlayerOwner) || !PlayerOwner->IsLocalController() || !GetWorld())
	{
		ClearCharacterPreviewAppearance();
		return false;
	}
	if (!IsValid(CharacterPreview))
	{
		FVector ViewLocation;
		FRotator ViewRotation;
		PlayerOwner->GetPlayerViewPoint(ViewLocation, ViewRotation);
		CharacterPreview = GetWorld()->SpawnActor<AProximaFrontendCharacterPreview>(
			AProximaFrontendCharacterPreview::StaticClass(), ViewLocation, FRotator::ZeroRotator);
	}
	if (!IsValid(CharacterPreview) || !CharacterPreview->SetAppearance(Mesh, AnimationClass))
	{
		ClearCharacterPreviewAppearance();
		return false;
	}
	PreviewAccountId = AccountId;
	return true;
}

UTexture* AProximaFrontEndHUD::GetFrontendPreviewTexture(const FString& AccountId) const
{
	return !AccountId.IsEmpty() && AccountId == PreviewAccountId && IsValid(CharacterPreview)
		? CharacterPreview->GetPreviewTexture() : nullptr;
}

void AProximaFrontEndHUD::ClearCharacterPreviewAppearance()
{
	PreviewAccountId.Reset();
	if (IsValid(CharacterPreview))
	{
		CharacterPreview->Destroy();
		CharacterPreview = nullptr;
	}
}

void AProximaFrontEndHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ClearCharacterPreviewAppearance();
	Super::EndPlay(EndPlayReason);
}
