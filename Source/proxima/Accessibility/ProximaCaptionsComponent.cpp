#include "Accessibility/ProximaCaptionsComponent.h"

#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Accessibility/ProximaAccessibleLayout.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "UI/ProximaRaidHUD.h"

#define LOCTEXT_NAMESPACE "ProximaCaptions"

FText FProximaCaptionQueue::Label(EProximaAudioEvent Event)
{
	switch (Event)
	{
	case EProximaAudioEvent::UiConfirm: return LOCTEXT("UiConfirm", "[Menu confirm]");
	case EProximaAudioEvent::UiCancel: return LOCTEXT("UiCancel", "[Menu cancel]");
	case EProximaAudioEvent::ExtractionHoldStart: return LOCTEXT("ExtractionStart", "[Extraction hold started]");
	case EProximaAudioEvent::ExtractionHoldCancelled: return LOCTEXT("ExtractionCancel", "[Extraction hold cancelled]");
	case EProximaAudioEvent::ExtractionCompleted: return LOCTEXT("ExtractionComplete", "[Extraction completed]");
	default: return FText::GetEmpty();
	}
}

bool FProximaCaptionQueue::IsSupported(EProximaAudioCategory Category, EProximaAudioRoute Route)
{
	return Category == EProximaAudioCategory::UI && Route == EProximaAudioRoute::Local2D;
}

void FProximaCaptionQueue::Add(EProximaAudioEvent Event, double Now)
{
	if (!FMath::IsFinite(Now) || Label(Event).IsEmpty()) { return; }
	Entries.RemoveAll([Now, Event](const FEntry& Entry) { return Entry.ExpiresAt <= Now || Entry.Event == Event; });
	while (Entries.Num() >= 3) { Entries.RemoveAt(0); }
	Entries.Add({ Event, Now + 3.0 });
}

void FProximaCaptionQueue::Clear()
{
	Entries.Reset();
}

void FProximaCaptionQueue::Read(double Now, TArray<EProximaAudioEvent>& OutEvents) const
{
	OutEvents.Reset();
	if (!FMath::IsFinite(Now)) { return; }
	for (const FEntry& Entry : Entries)
	{
		if (Entry.ExpiresAt > Now) { OutEvents.Add(Entry.Event); }
	}
}

UProximaCaptionsComponent::UProximaCaptionsComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bTickEvenWhenPaused = true;
}

void UProximaCaptionsComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	RefreshBinding();
	if (!ProximaAccessibility::ReadCaptionsEnabled()) { Queue.Clear(); }
}

void UProximaCaptionsComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RemoveBinding();
	Super::EndPlay(EndPlayReason);
}

void UProximaCaptionsComponent::RefreshBinding()
{
	const AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner());
	const APlayerController* Controller = HUD ? HUD->PlayerOwner : nullptr;
	UGameInstance* Instance = Controller ? Controller->GetGameInstance() : nullptr;
	UProximaAudioSubsystem* Audio = Instance && Instance->GetNumLocalPlayers() == 1 &&
		Controller->IsLocalController() ? Instance->GetSubsystem<UProximaAudioSubsystem>() : nullptr;
	if (BoundAudio.Get() == Audio) { return; }
	RemoveBinding();
	if (Audio)
	{
		BoundAudio = Audio;
		AudioHandle = Audio->OnEventPresented.AddUObject(this, &UProximaCaptionsComponent::HandlePresented);
	}
}

void UProximaCaptionsComponent::RemoveBinding()
{
	if (UProximaAudioSubsystem* Audio = BoundAudio.Get()) { Audio->OnEventPresented.Remove(AudioHandle); }
	BoundAudio.Reset();
	AudioHandle.Reset();
	Queue.Clear();
}

void UProximaCaptionsComponent::HandlePresented(EProximaAudioEvent Event, EProximaAudioCategory Category, EProximaAudioRoute Route)
{
	if (!ProximaAccessibility::ReadCaptionsEnabled()) { return; }
	const AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner());
	const APlayerController* Controller = HUD ? HUD->PlayerOwner : nullptr;
	if (!Controller || !Controller->IsLocalController()) { return; }
	if (FProximaCaptionQueue::IsSupported(Category, Route))
	{
		Queue.Add(Event, FPlatformTime::Seconds());
	}
}

float UProximaCaptionsComponent::GetReservedHeight(const UCanvas& Canvas) const
{
	if (!ProximaAccessibility::ReadCaptionsEnabled() || !GEngine || !GEngine->GetMediumFont()) { return 0.0f; }
	TArray<EProximaAudioEvent> Events;
	Queue.Read(FPlatformTime::Seconds(), Events);
	if (Events.IsEmpty()) { return 0.0f; }
	const float Scale = ProximaAccessibility::ReadMenuTextScale() / 100.0f;
	const float Height = Events.Num() * (GEngine->GetMediumFont()->GetMaxCharHeight() * Scale + 4.0f) + 16.0f;
	return Height <= Canvas.SizeY * 0.95f - 16.0f && Canvas.SizeX * 0.9f > 16.0f ? Height : 0.0f;
}

void UProximaCaptionsComponent::Draw(AProximaRaidHUD& HUD, UCanvas& Canvas, float MinimumY) const
{
	if (!ProximaAccessibility::ReadCaptionsEnabled() || !GEngine || !GEngine->GetMediumFont()) { return; }
	TArray<EProximaAudioEvent> Events;
	Queue.Read(FPlatformTime::Seconds(), Events);
	if (Events.IsEmpty()) { return; }
	if (HUD.IsLootViewOpen() && GetReservedHeight(Canvas) <= 0.0f) { return; }
	UFont* Font = GEngine->GetMediumFont();
	const float Scale = ProximaAccessibility::ReadMenuTextScale() / 100.0f;
	const float Margin = 8.0f;
	const float MaxWidth = Canvas.SizeX * 0.9f - 2.0f * Margin;
	const float LineHeight = Font->GetMaxCharHeight() * Scale + 4.0f;
	if (MaxWidth <= 0.0f) { return; }
	const int32 Capacity = ProximaAccessibility::CaptionCapacity(Canvas.SizeY, MinimumY, LineHeight, Events.Num());
	if (Capacity <= 0) { return; }
	if (Capacity < Events.Num()) { Events.RemoveAt(0, Events.Num() - Capacity); }
	const float X = Canvas.SizeX * 0.05f;
	const float Y = Canvas.SizeY - Events.Num() * LineHeight - 2.0f * Margin;
	HUD.DrawRect(FLinearColor(0, 0, 0, 0.95f), X, Y, Canvas.SizeX * 0.9f, Events.Num() * LineHeight + 2.0f * Margin);
	for (int32 Index = 0; Index < Events.Num(); ++Index)
	{
		const FString Label = FProximaCaptionQueue::Label(Events[Index]).ToString();
		float Width = 0.0f, Height = 0.0f;
		HUD.GetTextSize(Label, Width, Height, Font);
		const float FitScale = Width > 0.0f ? FMath::Min(Scale, MaxWidth / Width) : Scale;
		HUD.DrawText(Label, FLinearColor::White, X + Margin, Y + Margin + Index * LineHeight, Font, FitScale);
	}
}

#undef LOCTEXT_NAMESPACE
