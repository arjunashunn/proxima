#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ProximaLocalizationSubsystem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FProximaLanguageChanged, const FString&, LanguageCode);

UCLASS()
class PROXIMA_API UProximaLocalizationSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	UFUNCTION(BlueprintCallable, Category = "Proxima|Localization")
	bool SetLanguage(const FString& LanguageCode);

	UFUNCTION(BlueprintPure, Category = "Proxima|Localization")
	FString GetCurrentLanguage() const;

	UFUNCTION(BlueprintPure, Category = "Proxima|Localization")
	TArray<FString> GetAvailableLanguages() const;

	UFUNCTION(BlueprintPure, Category = "Proxima|Localization")
	FText GetLocalizedText(const FString& Key) const;

	UPROPERTY(BlueprintAssignable, Category = "Proxima|Localization")
	FProximaLanguageChanged OnLanguageChanged;

private:
	bool LoadCatalog();
	bool ApplyLanguage(const FString& LanguageCode, bool bPersist);

	UPROPERTY(Transient)
	FString CurrentLanguage;

	UPROPERTY(Transient)
	TArray<FString> AvailableLanguages;

	UPROPERTY(Transient)
	FString SourceLanguage;

	TMap<FString, TMap<FString, FString>> Catalog;
};
