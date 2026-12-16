#include "UI/ProximaFrontEndHUD.h"

#include "Animation/AnimInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Raid/ProximaGameState.h"
#include "UI/ProximaFrontendCharacterPreview.h"

namespace
{
	constexpr const TCHAR* DefaultPreviewMeshPath =
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple");
	constexpr const TCHAR* DefaultPreviewAnimClassPath =
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.ABP_Unarmed_C");
	constexpr const TCHAR* DefaultPreviewMaterialPath =
		TEXT("/Game/Characters/ShipCrew/MI_Crew_Player.MI_Crew_Player");
}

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
	return SetCharacterPreviewAppearanceInternal(AccountId, Mesh, AnimationClass, nullptr);
}

bool AProximaFrontEndHUD::SetCharacterPreviewAppearanceInternal(const FString& AccountId, USkeletalMesh* Mesh,
	TSubclassOf<UAnimInstance> AnimationClass, UMaterialInterface* MaterialOverride)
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
	if (!IsValid(CharacterPreview) || !CharacterPreview->SetAppearance(Mesh, AnimationClass, MaterialOverride))
	{
		ClearCharacterPreviewAppearance();
		return false;
	}
	PreviewAccountId = AccountId;
	AutoPreviewAttemptedAccountId = AccountId;
	return true;
}

void AProximaFrontEndHUD::EnsureFrontendCharacterPreview(const FString& AccountId)
{
	const FString ResolvedAccountId = AccountId.IsEmpty() ? FString(TEXT("local-operator-preview")) : AccountId;
	if (!FApp::CanEverRender() || IsRunningDedicatedServer() || !IsValid(PlayerOwner) ||
		!PlayerOwner->IsLocalController() || !GetWorld())
	{
		return;
	}
	if (IsValid(CharacterPreview) && CharacterPreview->GetPreviewTexture() && PreviewAccountId == ResolvedAccountId)
	{
		return;
	}
	if (AutoPreviewAttemptedAccountId == ResolvedAccountId)
	{
		return;
	}
	AutoPreviewAttemptedAccountId = ResolvedAccountId;

	const FString MeshPackage = FPackageName::ObjectPathToPackageName(FString(DefaultPreviewMeshPath));
	if (!FPackageName::DoesPackageExist(MeshPackage))
	{
		return;
	}
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, DefaultPreviewMeshPath);
	if (!IsValid(Mesh))
	{
		return;
	}

	TSubclassOf<UAnimInstance> AnimClass = nullptr;
	const FString AnimPackage = FPackageName::ObjectPathToPackageName(FString(DefaultPreviewAnimClassPath));
	if (FPackageName::DoesPackageExist(AnimPackage))
	{
		AnimClass = LoadClass<UAnimInstance>(nullptr, DefaultPreviewAnimClassPath);
	}

	UMaterialInterface* MaterialOverride = nullptr;
	const FString MaterialPackage = FPackageName::ObjectPathToPackageName(FString(DefaultPreviewMaterialPath));
	if (FPackageName::DoesPackageExist(MaterialPackage))
	{
		MaterialOverride = LoadObject<UMaterialInterface>(nullptr, DefaultPreviewMaterialPath);
	}

	SetCharacterPreviewAppearanceInternal(ResolvedAccountId, Mesh, AnimClass, MaterialOverride);
}

void AProximaFrontEndHUD::RotateFrontendCharacterPreview(float DeltaDegrees)
{
	if (IsValid(CharacterPreview))
	{
		CharacterPreview->AddPreviewYaw(DeltaDegrees);
	}
}

UTexture* AProximaFrontEndHUD::GetFrontendPreviewTexture(const FString& AccountId) const
{
	const FString ResolvedAccountId = AccountId.IsEmpty() ? FString(TEXT("local-operator-preview")) : AccountId;
	return !ResolvedAccountId.IsEmpty() && ResolvedAccountId == PreviewAccountId && IsValid(CharacterPreview)
		? CharacterPreview->GetPreviewTexture() : nullptr;
}

void AProximaFrontEndHUD::ClearCharacterPreviewAppearance()
{
	PreviewAccountId.Reset();
	AutoPreviewAttemptedAccountId.Reset();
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
