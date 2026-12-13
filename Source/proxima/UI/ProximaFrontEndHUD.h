#pragma once

#include "UI/ProximaRaidHUD.h"
#include "ProximaFrontEndHUD.generated.h"

class AProximaFrontendCharacterPreview;
class UAnimInstance;
class USkeletalMesh;

struct PROXIMA_API FProximaFrontendVisibility
{
	static bool ShowsMenu(const AProximaGameState* State);
};

UCLASS()
class PROXIMA_API AProximaFrontEndHUD : public AProximaRaidHUD
{
	GENERATED_BODY()

public:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Call only after the authoritative appearance provider has resolved an approved mesh.
	UFUNCTION(BlueprintCallable, Category = "Proxima|Frontend")
	bool SetCharacterPreviewAppearance(const FString& AccountId, USkeletalMesh* Mesh, TSubclassOf<UAnimInstance> AnimationClass);

	UFUNCTION(BlueprintCallable, Category = "Proxima|Frontend")
	void ClearCharacterPreviewAppearance();

protected:
	virtual bool IsPrimaryMenuContext() const override;
	virtual UTexture* GetFrontendPreviewTexture(const FString& AccountId) const override;

private:
	UPROPERTY(Transient)
	TObjectPtr<AProximaFrontendCharacterPreview> CharacterPreview;
	FString PreviewAccountId;
};
