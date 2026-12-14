#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ProximaFrontendCharacterPreview.generated.h"

class UAnimInstance;
class USceneCaptureComponent2D;
class USkeletalMesh;
class USkeletalMeshComponent;
class UTextureRenderTarget2D;

UCLASS(NotBlueprintable, Transient)
class PROXIMA_API AProximaFrontendCharacterPreview : public AActor
{
	GENERATED_BODY()

public:
	AProximaFrontendCharacterPreview();
	bool SetAppearance(USkeletalMesh* Mesh, TSubclassOf<UAnimInstance> AnimationClass);
	UTextureRenderTarget2D* GetPreviewTexture() const;

private:
	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> PreviewMesh;
	UPROPERTY()
	TObjectPtr<USceneCaptureComponent2D> Capture;
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> RenderTarget;
};
