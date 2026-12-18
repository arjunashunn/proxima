#include "UI/ProximaFrontendCharacterPreview.h"

#include "Animation/AnimInstance.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

namespace
{
	void ConfigureStudioLight(UPointLightComponent* Light, const FLinearColor& Color, float Intensity,
		const FVector& Location)
	{
		if (!Light)
		{
			return;
		}
		Light->SetLightColor(Color);
		Light->SetIntensity(Intensity);
		Light->SetAttenuationRadius(900.0f);
		Light->SetSourceRadius(36.0f);
		Light->SetCastShadows(false);
		Light->bUseInverseSquaredFalloff = false;
		Light->SetLightFalloffExponent(1.6f);
		Light->LightingChannels.bChannel0 = false;
		Light->LightingChannels.bChannel1 = false;
		Light->LightingChannels.bChannel2 = true;
		Light->SetRelativeLocation(Location);
	}
}

AProximaFrontendCharacterPreview::AProximaFrontendCharacterPreview()
{
	bReplicates = false;
	SetActorEnableCollision(false);

	StudioRoot = CreateDefaultSubobject<USceneComponent>(TEXT("StudioRoot"));
	SetRootComponent(StudioRoot);

	PreviewMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("PreviewMesh"));
	PreviewMesh->SetupAttachment(StudioRoot);
	PreviewMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PreviewMesh->SetVisibleInSceneCaptureOnly(true);
	PreviewMesh->SetCastShadow(false);
	PreviewMesh->LightingChannels.bChannel0 = false;
	PreviewMesh->LightingChannels.bChannel1 = false;
	PreviewMesh->LightingChannels.bChannel2 = true;

	Capture = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("PreviewCapture"));
	Capture->SetupAttachment(StudioRoot);
	Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
	Capture->FOVAngle = 32.0f;
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	Capture->ShowFlags.SetAtmosphere(false);
	Capture->ShowFlags.SetFog(false);
	Capture->ShowFlags.SetVolumetricFog(false);
	Capture->ShowFlags.SetSkyLighting(false);
	Capture->ShowFlags.SetMotionBlur(false);

	// 3-point hard-sci-fi studio lighting isolated to Lighting Channel 2.
	KeyLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("StudioKeyLight"));
	KeyLight->SetupAttachment(StudioRoot);
	ConfigureStudioLight(KeyLight, FLinearColor(1.0f, 0.93f, 0.85f, 1.0f), 16.0f, FVector(210.0f, 155.0f, 175.0f));

	RimLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("StudioRimLight"));
	RimLight->SetupAttachment(StudioRoot);
	ConfigureStudioLight(RimLight, FLinearColor(0.38f, 0.82f, 1.0f, 1.0f), 14.0f, FVector(-185.0f, -150.0f, 165.0f));

	FillLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("StudioFillLight"));
	FillLight->SetupAttachment(StudioRoot);
	ConfigureStudioLight(FillLight, FLinearColor(0.62f, 0.74f, 0.86f, 1.0f), 8.5f, FVector(160.0f, -185.0f, 95.0f));
}

bool AProximaFrontendCharacterPreview::SetAppearance(USkeletalMesh* Mesh,
	TSubclassOf<UAnimInstance> AnimationClass, UMaterialInterface* MaterialOverride)
{
	if (!IsValid(Mesh) || !PreviewMesh || !Capture || !FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}
	PreviewMesh->SetSkeletalMesh(Mesh);
	PreviewMesh->SetAnimInstanceClass(AnimationClass);
	if (IsValid(MaterialOverride))
	{
		const int32 MaterialCount = PreviewMesh->GetNumMaterials();
		for (int32 SlotIndex = 0; SlotIndex < MaterialCount; ++SlotIndex)
		{
			PreviewMesh->SetMaterial(SlotIndex, MaterialOverride);
		}
	}
	const FBoxSphereBounds Bounds = PreviewMesh->GetLocalBounds();
	if (Bounds.Origin.ContainsNaN() || Bounds.BoxExtent.ContainsNaN() || !FMath::IsFinite(Bounds.SphereRadius) ||
		Bounds.SphereRadius <= KINDA_SMALL_NUMBER)
	{
		PreviewMesh->SetSkeletalMesh(nullptr);
		return false;
	}
	if (!RenderTarget)
	{
		RenderTarget = NewObject<UTextureRenderTarget2D>(this);
		RenderTarget->RenderTargetFormat = RTF_RGBA8;
		RenderTarget->ClearColor = FLinearColor(0.026f, 0.042f, 0.056f, 1.0f);
		RenderTarget->InitAutoFormat(512, 768);
		RenderTarget->UpdateResourceImmediate(true);
	}
	Capture->TextureTarget = RenderTarget;
	Capture->ClearShowOnlyComponents();
	Capture->ShowOnlyComponent(PreviewMesh);

	const FVector FocusPoint = Bounds.Origin + FVector(0.0f, 0.0f, Bounds.BoxExtent.Z * 0.04f);
	const float CameraDistance = FMath::Max(Bounds.SphereRadius * 2.85f, 180.0f);
	const FVector CameraLocation = FocusPoint + FVector(CameraDistance, 0.0f, Bounds.BoxExtent.Z * 0.08f);
	Capture->SetRelativeLocation(CameraLocation);
	Capture->SetRelativeRotation((FocusPoint - CameraLocation).Rotation());

	if (KeyLight) { KeyLight->SetRelativeLocation(FocusPoint + FVector(CameraDistance * 0.72f, CameraDistance * 0.55f, Bounds.BoxExtent.Z * 0.85f)); }
	if (RimLight) { RimLight->SetRelativeLocation(FocusPoint + FVector(-CameraDistance * 0.65f, -CameraDistance * 0.52f, Bounds.BoxExtent.Z * 0.80f)); }
	if (FillLight) { FillLight->SetRelativeLocation(FocusPoint + FVector(CameraDistance * 0.58f, -CameraDistance * 0.64f, Bounds.BoxExtent.Z * 0.15f)); }

	UpdateStudioTransform();
	Capture->bCaptureEveryFrame = AnimationClass != nullptr;
	if (!Capture->bCaptureEveryFrame)
	{
		Capture->CaptureScene();
	}
	return true;
}

void AProximaFrontendCharacterPreview::AddPreviewYaw(float DeltaDegrees)
{
	if (!FMath::IsFinite(DeltaDegrees) || FMath::IsNearlyZero(DeltaDegrees))
	{
		return;
	}
	PreviewYawDegrees = FRotator::NormalizeAxis(PreviewYawDegrees + DeltaDegrees);
	UpdateStudioTransform();
	if (IsValid(Capture) && IsValid(RenderTarget) && !Capture->bCaptureEveryFrame)
	{
		Capture->CaptureScene();
	}
}

void AProximaFrontendCharacterPreview::ResetPreviewYaw()
{
	PreviewYawDegrees = -18.0f;
	UpdateStudioTransform();
	if (IsValid(Capture) && IsValid(RenderTarget) && !Capture->bCaptureEveryFrame)
	{
		Capture->CaptureScene();
	}
}

void AProximaFrontendCharacterPreview::UpdateStudioTransform()
{
	if (IsValid(PreviewMesh))
	{
		// Face camera along +X with a slight Tarkov three-quarter angle plus user drag/key yaw.
		PreviewMesh->SetRelativeRotation(FRotator(0.0f, -90.0f + PreviewYawDegrees, 0.0f));
	}
}

UTextureRenderTarget2D* AProximaFrontendCharacterPreview::GetPreviewTexture() const
{
	return IsValid(PreviewMesh) && PreviewMesh->GetSkeletalMeshAsset() && IsValid(RenderTarget)
		? RenderTarget.Get() : nullptr;
}
