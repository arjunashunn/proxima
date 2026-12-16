#include "Audio/ProximaAudioSubsystem.h"

#include "Components/AudioComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogProximaAudio, Log, All);

namespace
{
	constexpr int32 MaxVoices = 64;
	constexpr int32 MaxOccurrences = 256;
	const TCHAR* SettingsSection = TEXT("Proxima.Audio");

	struct FDefaultSound
	{
		EProximaAudioEvent Event;
		const TCHAR* Name;
		EProximaAudioRoute Route;
		EProximaAudioCategory Category;
	};

	const FDefaultSound DefaultSounds[] = {
		{EProximaAudioEvent::UiConfirm, TEXT("UiConfirm"), EProximaAudioRoute::Local2D, EProximaAudioCategory::UI},
		{EProximaAudioEvent::UiCancel, TEXT("UiCancel"), EProximaAudioRoute::Local2D, EProximaAudioCategory::UI},
		{EProximaAudioEvent::WeaponFireConfirmed, TEXT("WeaponFireConfirmed"), EProximaAudioRoute::World3D, EProximaAudioCategory::World},
		{EProximaAudioEvent::WeaponDryFire, TEXT("WeaponDryFire"), EProximaAudioRoute::World3D, EProximaAudioCategory::World},
		{EProximaAudioEvent::Footstep, TEXT("Footstep"), EProximaAudioRoute::World3D, EProximaAudioCategory::World},
		{EProximaAudioEvent::DoorOpened, TEXT("DoorOpened"), EProximaAudioRoute::World3D, EProximaAudioCategory::World},
		{EProximaAudioEvent::ExtractionHoldStart, TEXT("ExtractionHoldStart"), EProximaAudioRoute::Local2D, EProximaAudioCategory::UI},
		{EProximaAudioEvent::ExtractionHoldCancelled, TEXT("ExtractionHoldCancelled"), EProximaAudioRoute::Local2D, EProximaAudioCategory::UI},
		{EProximaAudioEvent::ExtractionCompleted, TEXT("ExtractionCompleted"), EProximaAudioRoute::Local2D, EProximaAudioCategory::UI},
		{EProximaAudioEvent::DoorClosed, TEXT("DoorClosed"), EProximaAudioRoute::World3D, EProximaAudioCategory::World},
		{EProximaAudioEvent::WeaponReloadStarted, TEXT("WeaponReloadStarted"), EProximaAudioRoute::World3D, EProximaAudioCategory::World},
		{EProximaAudioEvent::WeaponReloadCompleted, TEXT("WeaponReloadCompleted"), EProximaAudioRoute::World3D, EProximaAudioCategory::World},
		{EProximaAudioEvent::HitConfirm, TEXT("HitConfirm"), EProximaAudioRoute::Local2D, EProximaAudioCategory::UI},
		{EProximaAudioEvent::LootTake, TEXT("LootTake"), EProximaAudioRoute::Local2D, EProximaAudioCategory::UI},
		{EProximaAudioEvent::CivilianHarmAlarm, TEXT("CivilianHarmAlarm"), EProximaAudioRoute::Local2D, EProximaAudioCategory::UI}
	};

	const FDefaultSound* FindDefaultSound(const EProximaAudioEvent Event)
	{
		for (const FDefaultSound& Entry : DefaultSounds)
		{
			if (Entry.Event == Event)
			{
				return &Entry;
			}
		}
		return nullptr;
	}

	USoundBase* SoftLoadSoundForName(const TCHAR* Name)
	{
		if (!Name || !*Name)
		{
			return nullptr;
		}
		const FString ImportedPackage = FString::Printf(TEXT("/Game/game/audio/Imported/%s"), Name);
		if (FPackageName::DoesPackageExist(ImportedPackage))
		{
			const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *ImportedPackage, Name);
			if (USoundBase* Sound = LoadObject<USoundBase>(nullptr, *ObjectPath))
			{
				return Sound;
			}
		}
		const FString AudioPackage = FString::Printf(TEXT("/Game/Audio/%s"), Name);
		if (FPackageName::DoesPackageExist(AudioPackage))
		{
			const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *AudioPackage, Name);
			if (USoundBase* Sound = LoadObject<USoundBase>(nullptr, *ObjectPath))
			{
				return Sound;
			}
		}
		return nullptr;
	}

	bool ValidUnit(float Value)
	{
		return FMath::IsFinite(Value) && Value >= 0.0f && Value <= 1.0f;
	}

	bool ValidEvent(EProximaAudioEvent Event)
	{
		return static_cast<uint8>(Event) <= static_cast<uint8>(EProximaAudioEvent::CivilianHarmAlarm);
	}

	bool ValidCategory(EProximaAudioCategory Category)
	{
		return static_cast<uint8>(Category) <= static_cast<uint8>(EProximaAudioCategory::Dialogue);
	}

	bool MatchesContract(const FProximaAudioBinding& Binding)
	{
		switch (Binding.Event)
		{
		case EProximaAudioEvent::UiConfirm:
		case EProximaAudioEvent::UiCancel:
		case EProximaAudioEvent::ExtractionHoldStart:
		case EProximaAudioEvent::ExtractionHoldCancelled:
		case EProximaAudioEvent::ExtractionCompleted:
		case EProximaAudioEvent::HitConfirm:
		case EProximaAudioEvent::LootTake:
		case EProximaAudioEvent::CivilianHarmAlarm:
			return Binding.Route == EProximaAudioRoute::Local2D && Binding.Category == EProximaAudioCategory::UI;
		case EProximaAudioEvent::WeaponFireConfirmed:
		case EProximaAudioEvent::WeaponDryFire:
		case EProximaAudioEvent::Footstep:
		case EProximaAudioEvent::DoorOpened:
		case EProximaAudioEvent::DoorClosed:
		case EProximaAudioEvent::WeaponReloadStarted:
		case EProximaAudioEvent::WeaponReloadCompleted:
			return Binding.Route == EProximaAudioRoute::World3D && Binding.Category == EProximaAudioCategory::World;
		default:
			return false;
		}
	}
}

bool ProximaAudio::IsValidSettings(const FProximaAudioSettings& S)
{
	return ValidUnit(S.Master) && ValidUnit(S.UI) && ValidUnit(S.World) &&
		ValidUnit(S.Music) && ValidUnit(S.Dialogue);
}

float ProximaAudio::Gain(const FProximaAudioSettings& S, EProximaAudioCategory Category)
{
	switch (Category)
	{
	case EProximaAudioCategory::UI: return S.Master * S.UI;
	case EProximaAudioCategory::World: return S.Master * S.World;
	case EProximaAudioCategory::Music: return S.Master * S.Music;
	case EProximaAudioCategory::Dialogue: return S.Master * S.Dialogue;
	default: return 0.0f;
	}
}

bool ProximaAudio::IsValidBank(const UProximaAudioBank* Bank)
{
	if (!Bank || Bank->Bindings.IsEmpty())
	{
		return false;
	}
	TSet<EProximaAudioEvent> Events;
	for (const FProximaAudioBinding& Binding : Bank->Bindings)
	{
		if (!ValidEvent(Binding.Event) || !ValidCategory(Binding.Category) || !MatchesContract(Binding) ||
			Events.Contains(Binding.Event) || !Binding.Sound || Binding.Sound->IsLooping())
		{
			return false;
		}
		if (Binding.Route == EProximaAudioRoute::World3D)
		{
			if (!Binding.Attenuation || !Binding.Attenuation->Attenuation.bAttenuate ||
				!Binding.Attenuation->Attenuation.bSpatialize)
			{
				return false;
			}
		}
		else if (Binding.Route != EProximaAudioRoute::Local2D || Binding.Attenuation)
		{
			return false;
		}
		Events.Add(Binding.Event);
	}
	return true;
}

bool UProximaAudioSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

void UProximaAudioSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	FProximaAudioSettings Loaded;
	if (GConfig)
	{
		GConfig->GetFloat(SettingsSection, TEXT("Master"), Loaded.Master, GGameUserSettingsIni);
		GConfig->GetFloat(SettingsSection, TEXT("UI"), Loaded.UI, GGameUserSettingsIni);
		GConfig->GetFloat(SettingsSection, TEXT("World"), Loaded.World, GGameUserSettingsIni);
		GConfig->GetFloat(SettingsSection, TEXT("Music"), Loaded.Music, GGameUserSettingsIni);
		GConfig->GetFloat(SettingsSection, TEXT("Dialogue"), Loaded.Dialogue, GGameUserSettingsIni);
	}
	if (ProximaAudio::IsValidSettings(Loaded))
	{
		Settings = Loaded;
	}
}

void UProximaAudioSubsystem::StopVoices()
{
	for (const FActiveVoice& Voice : Voices)
	{
		if (UAudioComponent* Component = Voice.Component.Get())
		{
			Component->Stop();
		}
	}
	Voices.Empty();
}

void UProximaAudioSubsystem::Deinitialize()
{
	StopVoices();
	BoundBank = nullptr;
	RecentOccurrences.Empty();
	Super::Deinitialize();
}

bool UProximaAudioSubsystem::BindBank(UProximaAudioBank* Bank)
{
	if (!ProximaAudio::IsValidBank(Bank))
	{
		UE_LOG(LogProximaAudio, Warning, TEXT("Audio bank rejected; existing bank retained"));
		return false;
	}
	StopVoices();
	RecentOccurrences.Empty();
	BoundBank = Bank;
	return true;
}

bool UProximaAudioSubsystem::TryBindDefaultBank()
{
	const UWorld* World = GetWorld();
	if (IsRunningDedicatedServer() || !World || World->GetNetMode() == NM_DedicatedServer)
	{
		return false;
	}
	if (BoundBank)
	{
		return true;
	}
	bTriedDefaultBank = true;
	TStrongObjectPtr<UProximaAudioBank> Bank(NewObject<UProximaAudioBank>(this));
	TStrongObjectPtr<USoundAttenuation> Attenuation(NewObject<USoundAttenuation>(Bank.Get()));
	Attenuation->Attenuation.bAttenuate = true;
	Attenuation->Attenuation.bSpatialize = true;
	// Provisional 2 m inner radius and 18 m falloff, not a shipping mix decision.
	Attenuation->Attenuation.AttenuationShapeExtents = FVector(200.0, 0.0, 0.0);
	Attenuation->Attenuation.FalloffDistance = 1800.0f;
	for (const FDefaultSound& Default : DefaultSounds)
	{
		USoundBase* Sound = SoftLoadSoundForName(Default.Name);
		if (!Sound || Sound->IsLooping())
		{
			continue;
		}
		if (const USoundWave* Wave = Cast<USoundWave>(Sound); Wave && Default.Route == EProximaAudioRoute::World3D && Wave->NumChannels != 1)
		{
			continue;
		}
		FProximaAudioBinding& Binding = Bank->Bindings.AddDefaulted_GetRef();
		Binding.Event = Default.Event;
		Binding.Route = Default.Route;
		Binding.Category = Default.Category;
		Binding.Sound = Sound;
		Binding.Attenuation = Default.Route == EProximaAudioRoute::World3D ? Attenuation.Get() : nullptr;
	}
	if (Bank->Bindings.IsEmpty())
	{
		return false;
	}
	return BindBank(Bank.Get());
}

bool UProximaAudioSubsystem::SetAudioSettings(const FProximaAudioSettings& Requested)
{
	if (!ProximaAudio::IsValidSettings(Requested) || !GConfig)
	{
		return false;
	}
	Settings = Requested;
	for (const FActiveVoice& Voice : Voices)
	{
		if (UAudioComponent* Component = Voice.Component.Get())
		{
			Component->SetVolumeMultiplier(ProximaAudio::Gain(Settings, Voice.Category));
		}
	}
	GConfig->SetFloat(SettingsSection, TEXT("Master"), Settings.Master, GGameUserSettingsIni);
	GConfig->SetFloat(SettingsSection, TEXT("UI"), Settings.UI, GGameUserSettingsIni);
	GConfig->SetFloat(SettingsSection, TEXT("World"), Settings.World, GGameUserSettingsIni);
	GConfig->SetFloat(SettingsSection, TEXT("Music"), Settings.Music, GGameUserSettingsIni);
	GConfig->SetFloat(SettingsSection, TEXT("Dialogue"), Settings.Dialogue, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
	return true;
}

bool UProximaAudioSubsystem::PostLocal(EProximaAudioEvent Event, const FString& OccurrenceId)
{
	return Post(Event, OccurrenceId, EProximaAudioRoute::Local2D, FVector::ZeroVector);
}

bool UProximaAudioSubsystem::PostWorld(EProximaAudioEvent Event, const FString& OccurrenceId, FVector Location)
{
	return Post(Event, OccurrenceId, EProximaAudioRoute::World3D, Location);
}

bool UProximaAudioSubsystem::Post(EProximaAudioEvent Event, const FString& OccurrenceId, EProximaAudioRoute Route, FVector Location)
{
	UWorld* World = GetWorld();
	const UGameInstance* Instance = GetGameInstance();
	if (IsRunningDedicatedServer() || !World || World->GetNetMode() == NM_DedicatedServer ||
		!Instance || !Instance->GetFirstGamePlayer() || !World->GetAudioDeviceRaw() ||
		OccurrenceId.IsEmpty() || OccurrenceId.Len() > 128 || Location.ContainsNaN() ||
		RecentOccurrences.Contains(OccurrenceId))
	{
		return false;
	}
	if (!BoundBank && !bTriedDefaultBank)
	{
		TryBindDefaultBank();
	}
	const FProximaAudioBinding* Binding = BoundBank
		? BoundBank->Bindings.FindByPredicate([Event](const FProximaAudioBinding& Candidate) { return Candidate.Event == Event; })
		: nullptr;
	if (!Binding)
	{
		const FDefaultSound* Fallback = FindDefaultSound(Event);
		if (!Fallback || Fallback->Route != Route)
		{
			return false;
		}
		USoundBase* SoftSound = SoftLoadSoundForName(Fallback->Name);
		if (!SoftSound || SoftSound->IsLooping())
		{
			return false;
		}
		const float Volume = ProximaAudio::Gain(Settings, Fallback->Category);
		if (Route == EProximaAudioRoute::Local2D)
		{
			UGameplayStatics::PlaySound2D(World, SoftSound, Volume);
		}
		else
		{
			UGameplayStatics::PlaySoundAtLocation(World, SoftSound, Location, Volume);
		}
		RecentOccurrences.Add(OccurrenceId);
		if (RecentOccurrences.Num() > MaxOccurrences)
		{
			RecentOccurrences.RemoveAt(0);
		}
		OnEventPresented.Broadcast(Event, Fallback->Category, Route);
		return true;
	}
	if (!MatchesContract(*Binding) || Binding->Route != Route || !Binding->Sound ||
		Binding->Sound->IsLooping() || (Route == EProximaAudioRoute::World3D &&
		(!Binding->Attenuation || !Binding->Attenuation->Attenuation.bSpatialize ||
		 !Binding->Attenuation->Attenuation.bAttenuate)))
	{
		UE_LOG(LogProximaAudio, Warning, TEXT("Audio event %d missing or invalid for requested route"), static_cast<int32>(Event));
		return false;
	}
	Voices.RemoveAll([](const FActiveVoice& Voice)
	{
		const UAudioComponent* Component = Voice.Component.Get();
		return !Component || !Component->IsPlaying();
	});
	if (Voices.Num() >= MaxVoices)
	{
		return false;
	}
	const FProximaAudioBinding PresentedBinding = *Binding;
	const float Volume = ProximaAudio::Gain(Settings, PresentedBinding.Category);
	UAudioComponent* Component = Route == EProximaAudioRoute::Local2D
		? UGameplayStatics::SpawnSound2D(World, PresentedBinding.Sound, Volume)
		: UGameplayStatics::SpawnSoundAtLocation(World, PresentedBinding.Sound, Location, FRotator::ZeroRotator,
			Volume, 1.0f, 0.0f, PresentedBinding.Attenuation);
	if (!Component)
	{
		return false;
	}
	Voices.Add({Component, PresentedBinding.Category});
	RecentOccurrences.Add(OccurrenceId);
	if (RecentOccurrences.Num() > MaxOccurrences)
	{
		RecentOccurrences.RemoveAt(0);
	}
	OnEventPresented.Broadcast(PresentedBinding.Event, PresentedBinding.Category, PresentedBinding.Route);
	return true;
}
