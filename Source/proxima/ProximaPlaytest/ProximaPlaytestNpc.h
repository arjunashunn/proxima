#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ProximaPlaytestNpc.generated.h"

class USceneComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class UTextRenderComponent;

UCLASS()
class PROXIMA_API AProximaPlaytestNpc : public AActor
{
	GENERATED_BODY()

public:
	AProximaPlaytestNpc();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	void SetRoute(const TArray<FVector>& InRoute, bool bEnemy);

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Playtest")
	TObjectPtr<USkeletalMeshComponent> CharacterVisual;

private:
	UPROPERTY(VisibleAnywhere, Category = "Playtest")
	TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Playtest")
	TObjectPtr<UStaticMeshComponent> PlaceholderBody;
	UPROPERTY(VisibleAnywhere, Category = "Playtest")
	TObjectPtr<UStaticMeshComponent> PlaceholderHead;
	UPROPERTY(VisibleAnywhere, Category = "Playtest")
	TObjectPtr<UTextRenderComponent> Label;

	TArray<FVector> Route;
	int32 NextPoint = 0;
};
