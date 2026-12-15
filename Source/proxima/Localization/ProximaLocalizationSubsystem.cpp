#include "Localization/ProximaLocalizationSubsystem.h"

#include "Dom/JsonObject.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace ProximaLocalization
{
	const TCHAR* SettingsSection = TEXT("Proxima.Localization");
	const TCHAR* SavedLanguageKey = TEXT("Language");
	const TCHAR* CatalogRelativePath = TEXT("Localization/ProximaUI.json");

	bool ResolveLanguage(const FString& RequestedLanguage, const TArray<FString>& SupportedLanguages, FString& OutLanguage)
	{
		FString Normalized = RequestedLanguage;
		Normalized.TrimStartAndEndInline();
		Normalized.ReplaceInline(TEXT("_"), TEXT("-"));
		Normalized.ToLowerInline();

		for (const FString& Supported : SupportedLanguages)
		{
			if (Normalized.Equals(Supported, ESearchCase::IgnoreCase))
			{
				OutLanguage = Supported;
				return true;
			}
		}

		FString PrimaryLanguage;
		if (!Normalized.Split(TEXT("-"), &PrimaryLanguage, nullptr))
		{
			PrimaryLanguage = Normalized;
		}
		for (const FString& Supported : SupportedLanguages)
		{
			if (PrimaryLanguage.Equals(Supported, ESearchCase::IgnoreCase))
			{
				OutLanguage = Supported;
				return true;
			}
		}
		return false;
	}

	bool ParseCatalog(const FString& Json, FString& OutSourceLanguage, TMap<FString, TMap<FString, FString>>& OutCatalog)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		double SchemaVersion = 0.0;
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
			!Root->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion) || SchemaVersion != 1.0)
		{
			return false;
		}

		if (!Root->TryGetStringField(TEXT("sourceLanguage"), OutSourceLanguage))
		{
			return false;
		}
		const TSharedPtr<FJsonObject>* Cultures = nullptr;
		if (!Root->TryGetObjectField(TEXT("cultures"), Cultures) || !Cultures || !Cultures->IsValid())
		{
			return false;
		}

		TMap<FString, TMap<FString, FString>> Parsed;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& CultureEntry : (*Cultures)->Values)
		{
			const TSharedPtr<FJsonObject> CultureObject = CultureEntry.Value.IsValid()
				? CultureEntry.Value->AsObject() : nullptr;
			if (!CultureObject.IsValid())
			{
				return false;
			}
			TMap<FString, FString> Entries;
			for (const TPair<FString, TSharedPtr<FJsonValue>>& TextEntry : CultureObject->Values)
			{
				if (!TextEntry.Value.IsValid() || TextEntry.Value->Type != EJson::String)
				{
					return false;
				}
				Entries.Add(TextEntry.Key, TextEntry.Value->AsString());
			}
			Parsed.Add(CultureEntry.Key.ToLower(), MoveTemp(Entries));
		}

		if (!Parsed.Contains(OutSourceLanguage.ToLower()))
		{
			return false;
		}
		OutCatalog = MoveTemp(Parsed);
		return true;
	}
}

void UProximaLocalizationSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	if (GConfig)
	{
		GConfig->GetArray(ProximaLocalization::SettingsSection, TEXT("SupportedLanguages"),
			AvailableLanguages, GGameIni);
	}
	if (AvailableLanguages.IsEmpty())
	{
		AvailableLanguages = { TEXT("en"), TEXT("es"), TEXT("fr") };
	}

	for (FString& Language : AvailableLanguages)
	{
		Language.TrimStartAndEndInline();
		Language.ToLowerInline();
	}
	AvailableLanguages.RemoveAll([](const FString& Language) { return Language.IsEmpty(); });
	AvailableLanguages.Sort();
	if (AvailableLanguages.IsEmpty())
	{
		AvailableLanguages = { TEXT("en"), TEXT("es"), TEXT("fr") };
	}

	LoadCatalog();

	FString SavedLanguage;
	if (GConfig)
	{
		GConfig->GetString(ProximaLocalization::SettingsSection, ProximaLocalization::SavedLanguageKey,
			SavedLanguage, GGameUserSettingsIni);
	}
	if (!SavedLanguage.IsEmpty() && ApplyLanguage(SavedLanguage, false))
	{
		return;
	}

	const FCulturePtr SystemCulture = FInternationalization::Get().GetCurrentCulture();
	FString ResolvedSystemLanguage;
	if (SystemCulture.IsValid() &&
		ProximaLocalization::ResolveLanguage(SystemCulture->GetName(), AvailableLanguages, ResolvedSystemLanguage))
	{
		CurrentLanguage = ResolvedSystemLanguage;
	}
	else
	{
		CurrentLanguage = SourceLanguage.IsEmpty() ? AvailableLanguages[0] : SourceLanguage;
	}
}

bool UProximaLocalizationSubsystem::SetLanguage(const FString& LanguageCode)
{
	return ApplyLanguage(LanguageCode, true);
}

FString UProximaLocalizationSubsystem::GetCurrentLanguage() const
{
	return CurrentLanguage;
}

TArray<FString> UProximaLocalizationSubsystem::GetAvailableLanguages() const
{
	return AvailableLanguages;
}

FText UProximaLocalizationSubsystem::GetLocalizedText(const FString& Key) const
{
	const FString Language = CurrentLanguage.ToLower();
	if (const TMap<FString, FString>* Entries = Catalog.Find(Language))
	{
		if (const FString* Text = Entries->Find(Key))
		{
			return FText::FromString(*Text);
		}
	}
	if (const TMap<FString, FString>* SourceEntries = Catalog.Find(SourceLanguage.ToLower()))
	{
		if (const FString* Text = SourceEntries->Find(Key))
		{
			return FText::FromString(*Text);
		}
	}
	return FText::FromString(Key);
}

bool UProximaLocalizationSubsystem::LoadCatalog()
{
	const FString CatalogPath = FPaths::Combine(FPaths::ProjectDir(), ProximaLocalization::CatalogRelativePath);
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *CatalogPath))
	{
		UE_LOG(LogTemp, Warning, TEXT("Proxima localization catalog could not be read: %s"), *CatalogPath);
		return false;
	}

	if (!ProximaLocalization::ParseCatalog(Json, SourceLanguage, Catalog))
	{
		UE_LOG(LogTemp, Warning, TEXT("Proxima localization catalog is malformed: %s"), *CatalogPath);
		SourceLanguage.Reset();
		Catalog.Reset();
		return false;
	}

	SourceLanguage.ToLowerInline();
	for (const FString& Language : AvailableLanguages)
	{
		const TMap<FString, FString>* Translation = Catalog.Find(Language);
		const TMap<FString, FString>* Source = Catalog.Find(SourceLanguage);
		if (!Translation || !Source)
		{
			UE_LOG(LogTemp, Warning, TEXT("Localization catalog is missing configured language '%s'."), *Language);
			continue;
		}
		for (const TPair<FString, FString>& SourceText : *Source)
		{
			if (!Translation->Contains(SourceText.Key))
			{
				UE_LOG(LogTemp, Warning, TEXT("Localization '%s' is missing key '%s'; source text will be used."),
					*Language, *SourceText.Key);
			}
		}
	}
	return true;
}

bool UProximaLocalizationSubsystem::ApplyLanguage(const FString& LanguageCode, bool bPersist)
{
	FString ResolvedLanguage;
	if (!ProximaLocalization::ResolveLanguage(LanguageCode, AvailableLanguages, ResolvedLanguage) ||
		!Catalog.Contains(ResolvedLanguage))
	{
		return false;
	}

	if (!FInternationalization::Get().SetCurrentCulture(ResolvedLanguage))
	{
		return false;
	}
	CurrentLanguage = ResolvedLanguage;

	if (bPersist && GConfig)
	{
		GConfig->SetString(ProximaLocalization::SettingsSection, ProximaLocalization::SavedLanguageKey,
			*ResolvedLanguage, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	OnLanguageChanged.Broadcast(CurrentLanguage);
	return true;
}
