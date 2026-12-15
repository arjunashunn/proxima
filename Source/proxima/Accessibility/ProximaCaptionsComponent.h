#pragma once

#include "CoreMinimal.h"
#include "Audio/ProximaAudioSubsystem.h"
#include "Components/ActorComponent.h"
#include "ProximaCaptionsComponent.generated.h"

class AProximaRaidHUD;
class UCanvas;

struct PROXIMA_API FProximaCaptionQueue
{
	void Add(EProximaAudioEvent Event, double Now);
	void Clear();
	void Read(double Now, TArray<EProximaAudioEvent>& OutEvents) const;
	static bool IsSupported(EProximaAudioCategory Category, EProximaAudioRoute Route);
	static FText Label(EProximaAudioEvent Event);

private:
	struct FEntry
	{
		EProximaAudioEvent Event;
		double ExpiresAt;
	};
	TArray<FEntry> Entries;
};

UCLASS()
class PROXIMA_API UProximaCaptionsComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UProximaCaptionsComponent();
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	void Draw(AProximaRaidHUD& HUD, UCanvas& Canvas, float MinimumY = 0.0f) const;
	float GetReservedHeight(const UCanvas& Canvas) const;

private:
	void RefreshBinding();
	void HandlePresented(EProximaAudioEvent Event, EProximaAudioCategory Category, EProximaAudioRoute Route);
	void RemoveBinding();

	TWeakObjectPtr<UProximaAudioSubsystem> BoundAudio;
	FDelegateHandle AudioHandle;
	FProximaCaptionQueue Queue;
};
