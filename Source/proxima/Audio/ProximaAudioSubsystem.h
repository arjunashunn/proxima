#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ProximaAudioSubsystem.generated.h"

class UAudioComponent;
class USoundAttenuation;
class USoundBase;

UENUM(BlueprintType)
enum class EProximaAudioEvent : uint8
{
	UiConfirm,
	UiCancel,
	WeaponFireConfirmed,
	WeaponDryFire,
	Footstep,
	DoorOpened,
	ExtractionHoldStart,
	ExtractionHoldCancelled,
	ExtractionCompleted,
	DoorClosed,
	WeaponReloadStarted,
	WeaponReloadCompleted,
	HitConfirm,
	LootTake,
	CivilianHarmAlarm
};

UENUM(BlueprintType)
enum class EProximaAudioRoute : uint8
{
	Local2D,
	World3D
};

UENUM(BlueprintType)
enum class EProximaAudioCategory : uint8
{
	UI,
	World,
	Music,
	Dialogue
};

DECLARE_MULTICAST_DELEGATE_ThreeParams(FProximaAudioPresented, EProximaAudioEvent, EProximaAudioCategory, EProximaAudioRoute);

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaAudioSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	float Master = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	float UI = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	float World = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	float Music = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio")
	float Dialogue = 1.0f;
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaAudioBinding
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Audio")
	EProximaAudioEvent Event = EProximaAudioEvent::UiConfirm;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Audio")
	EProximaAudioRoute Route = EProximaAudioRoute::Local2D;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Audio")
	EProximaAudioCategory Category = EProximaAudioCategory::UI;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Audio")
	TObjectPtr<USoundBase> Sound;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Audio")
	TObjectPtr<USoundAttenuation> Attenuation;
};

UCLASS(BlueprintType)
class PROXIMA_API UProximaAudioBank : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Audio")
	TArray<FProximaAudioBinding> Bindings;
};

namespace ProximaAudio
{
	PROXIMA_API bool IsValidSettings(const FProximaAudioSettings& Settings);
	PROXIMA_API bool IsValidBank(const UProximaAudioBank* Bank);
	PROXIMA_API float Gain(const FProximaAudioSettings& Settings, EProximaAudioCategory Category);
}

/**
 * Client-local one-shot presentation. A successful post means a component was
 * spawned, not that a listener heard it or that a gameplay outcome occurred.
 */
UCLASS()
class PROXIMA_API UProximaAudioSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// All-or-nothing; changing banks stops voices and clears occurrence history.
	UFUNCTION(BlueprintCallable, Category = "Proxima|Audio")
	bool BindBank(UProximaAudioBank* Bank);

	// Explicit retry after content becomes available; never replaces an existing bank.
	UFUNCTION(BlueprintCallable, Category = "Proxima|Audio")
	bool TryBindDefaultBank();

	UFUNCTION(BlueprintPure, Category = "Proxima|Audio")
	FProximaAudioSettings GetAudioSettings() const { return Settings; }

	// Persists machine-wide preferences and updates active subsystem-owned voices.
	UFUNCTION(BlueprintCallable, Category = "Proxima|Audio")
	bool SetAudioSettings(const FProximaAudioSettings& Requested);

	// OccurrenceId must uniquely identify the event within the session (1-128 characters).
	UFUNCTION(BlueprintCallable, Category = "Proxima|Audio")
	bool PostLocal(EProximaAudioEvent Event, const FString& OccurrenceId);

	UFUNCTION(BlueprintCallable, Category = "Proxima|Audio")
	bool PostWorld(EProximaAudioEvent Event, const FString& OccurrenceId, FVector Location);

	// Fires after spawn and occurrence recording; a component does not prove audibility.
	FProximaAudioPresented OnEventPresented;

private:
	struct FActiveVoice
	{
		TWeakObjectPtr<UAudioComponent> Component;
		EProximaAudioCategory Category;
	};

	bool Post(EProximaAudioEvent Event, const FString& OccurrenceId, EProximaAudioRoute Route, FVector Location);
	void StopVoices();

	UPROPERTY(Transient)
	TObjectPtr<UProximaAudioBank> BoundBank;
	FProximaAudioSettings Settings;
	TArray<FActiveVoice> Voices;
	TArray<FString> RecentOccurrences;
	bool bTriedDefaultBank = false;
};
