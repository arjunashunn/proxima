#include "UI/ProximaFrontendCharacterPreview.h"

#include "Animation/AnimInstance.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/App.h"

AProximaFrontendCharacterPreview::AProximaFrontendCharacterPreview()
{
	bReplicates = false;
	SetActorEnableCollision(false);
	PreviewMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("PreviewMesh"));
	SetRootComponent(PreviewMesh);
	PreviewMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PreviewMesh->SetVisibleInSceneCaptureOnly(true);
	Capture = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("PreviewCapture"));
	Capture->SetupAttachment(PreviewMesh);
	Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
}

bool AProximaFrontendCharacterPreview::SetAppearance(USkeletalMesh* Mesh, TSubclassOf<UAnimInstance> AnimationClass)
{
	if (!IsValid(Mesh) || !PreviewMesh || !Capture || !FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}
	PreviewMesh->SetSkeletalMesh(Mesh);
	PreviewMesh->SetAnimInstanceClass(AnimationClass);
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
		RenderTarget->ClearColor = FLinearColor(0.025f, 0.040f, 0.048f, 1.0f);
		RenderTarget->InitAutoFormat(512, 768);
		RenderTarget->UpdateResourceImmediate(true);
	}
	Capture->TextureTarget = RenderTarget;
	Capture->ClearShowOnlyComponents();
	Capture->ShowOnlyComponent(PreviewMesh);
	const FVector CameraLocation = Bounds.Origin + FVector(Bounds.SphereRadius * 3.2f, 0.0f, 0.0f);
	Capture->SetRelativeLocation(CameraLocation);
	Capture->SetRelativeRotation((Bounds.Origin - CameraLocation).Rotation());
	Capture->bCaptureEveryFrame = AnimationClass != nullptr;
	Capture->CaptureScene();
	return true;
}

UTextureRenderTarget2D* AProximaFrontendCharacterPreview::GetPreviewTexture() const
{
	return IsValid(PreviewMesh) && PreviewMesh->GetSkeletalMeshAsset() && IsValid(RenderTarget)
		? RenderTarget.Get() : nullptr;
}
