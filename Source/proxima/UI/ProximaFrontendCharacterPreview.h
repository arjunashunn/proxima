#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ProximaFrontendCharacterPreview.generated.h"

class UAnimInstance;
class UMaterialInterface;
class UPointLightComponent;
class USceneCaptureComponent2D;
class USceneComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UTextureRenderTarget2D;

UCLASS(NotBlueprintable, Transient)
class PROXIMA_API AProximaFrontendCharacterPreview : public AActor
{
	GENERATED_BODY()

public:
	AProximaFrontendCharacterPreview();
	bool SetAppearance(USkeletalMesh* Mesh, TSubclassOf<UAnimInstance> AnimationClass,
		UMaterialInterface* MaterialOverride = nullptr);
	void AddPreviewYaw(float DeltaDegrees);
	void ResetPreviewYaw();
	float GetPreviewYaw() const { return PreviewYawDegrees; }
	UTextureRenderTarget2D* GetPreviewTexture() const;

private:
	void UpdateStudioTransform();

	UPROPERTY()
	TObjectPtr<USceneComponent> StudioRoot;
	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> PreviewMesh;
	UPROPERTY()
	TObjectPtr<USceneCaptureComponent2D> Capture;
	UPROPERTY()
	TObjectPtr<UPointLightComponent> KeyLight;
	UPROPERTY()
	TObjectPtr<UPointLightComponent> RimLight;
	UPROPERTY()
	TObjectPtr<UPointLightComponent> FillLight;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> RenderTarget;

	float PreviewYawDegrees = -18.0f;
};
