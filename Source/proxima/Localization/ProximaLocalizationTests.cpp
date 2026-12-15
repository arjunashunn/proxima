#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Localization/ProximaLocalizationSubsystem.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace ProximaLocalization
{
	bool ResolveLanguage(const FString& RequestedLanguage, const TArray<FString>& SupportedLanguages, FString& OutLanguage);
	bool ParseCatalog(const FString& Json, FString& OutSourceLanguage, TMap<FString, TMap<FString, FString>>& OutCatalog);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaLocalizationLanguageResolutionTest,
	"Proxima.Localization.LanguageResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLocalizationLanguageResolutionTest::RunTest(const FString& Parameters)
{
	const TArray<FString> Supported = { TEXT("en"), TEXT("es"), TEXT("fr") };
	FString Resolved;

	TestTrue(TEXT("Supported language is accepted"), ProximaLocalization::ResolveLanguage(TEXT("es"), Supported, Resolved));
	TestEqual(TEXT("Language codes normalize to lowercase"), Resolved, FString(TEXT("es")));
	TestTrue(TEXT("A regional locale resolves to the supported language"), ProximaLocalization::ResolveLanguage(TEXT("fr-CA"), Supported, Resolved));
	TestEqual(TEXT("Regional locale persists only its supported base"), Resolved, FString(TEXT("fr")));
	TestFalse(TEXT("Unsupported languages are rejected"), ProximaLocalization::ResolveLanguage(TEXT("de-DE"), Supported, Resolved));
	TestFalse(TEXT("Empty language codes are rejected"), ProximaLocalization::ResolveLanguage(TEXT("  "), Supported, Resolved));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaLocalizationCatalogParsingTest,
	"Proxima.Localization.CatalogParsing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLocalizationCatalogParsingTest::RunTest(const FString& Parameters)
{
	const FString ValidJson = TEXT("{\"schemaVersion\":1,\"sourceLanguage\":\"en\",\"cultures\":{\"en\":{\"ui.title\":\"Title\"},\"es\":{\"ui.title\":\"Título\"}}}");
	FString SourceLanguage;
	TMap<FString, TMap<FString, FString>> Catalog;

	TestTrue(TEXT("Well-formed catalog parses"), ProximaLocalization::ParseCatalog(ValidJson, SourceLanguage, Catalog));
	TestEqual(TEXT("Source language is retained"), SourceLanguage, FString(TEXT("en")));
	const TMap<FString, FString>* Spanish = Catalog.Find(TEXT("es"));
	TestNotNull(TEXT("Spanish catalog exists"), Spanish);
	if (Spanish)
	{
		TestEqual(TEXT("Unicode translations are preserved"), Spanish->FindRef(TEXT("ui.title")), FString(TEXT("Título")));
	}
	TestFalse(TEXT("Unknown schema versions fail safely"),
		ProximaLocalization::ParseCatalog(TEXT("{\"schemaVersion\":2,\"sourceLanguage\":\"en\",\"cultures\":{}}"), SourceLanguage, Catalog));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaLocalizationAuthoredCatalogTest,
	"Proxima.Localization.AuthoredCatalogCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLocalizationAuthoredCatalogTest::RunTest(const FString& Parameters)
{
	const FString CatalogPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Localization/ProximaUI.json"));
	FString Json;
	TestTrue(TEXT("Authored runtime catalog is available"), FFileHelper::LoadFileToString(Json, *CatalogPath));
	if (Json.IsEmpty())
	{
		return false;
	}

	FString SourceLanguage;
	TMap<FString, TMap<FString, FString>> Catalog;
	TestTrue(TEXT("Authored runtime catalog parses"), ProximaLocalization::ParseCatalog(Json, SourceLanguage, Catalog));
	const TMap<FString, FString>* Source = Catalog.Find(SourceLanguage.ToLower());
	TestNotNull(TEXT("Source language catalog exists"), Source);
	if (!Source)
	{
		return false;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	TestTrue(TEXT("Catalog translation status is readable"), FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid());
	if (!Root.IsValid())
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* TranslationStatuses = nullptr;
	TestTrue(TEXT("Catalog declares translation review status"),
		Root->TryGetObjectField(TEXT("translationStatus"), TranslationStatuses) &&
		TranslationStatuses && TranslationStatuses->IsValid());
	if (!TranslationStatuses || !TranslationStatuses->IsValid())
	{
		return false;
	}

	for (const TCHAR* Culture : { TEXT("en"), TEXT("es"), TEXT("fr") })
	{
		const TMap<FString, FString>* Translation = Catalog.Find(Culture);
		TestTrue(FString::Printf(TEXT("Configured catalog exists for %s"), Culture), Translation != nullptr);
		if (!Translation)
		{
			continue;
		}
		FString ReviewStatus;
		TestTrue(FString::Printf(TEXT("Review status exists for %s"), Culture),
			(*TranslationStatuses)->TryGetStringField(Culture, ReviewStatus));
		TestEqual(FString::Printf(TEXT("Unreviewed locales are never marked verified: %s"), Culture),
			ReviewStatus, FString(FCString::Stricmp(Culture, TEXT("en")) == 0 ? TEXT("source") : TEXT("draft-unreviewed")));

		for (const TPair<FString, FString>& Entry : *Translation)
		{
			TestTrue(FString::Printf(TEXT("%s translation key %s has source text"), Culture, *Entry.Key),
				Source->Contains(Entry.Key));
			TestTrue(FString::Printf(TEXT("%s translation value %s is non-empty"), Culture, *Entry.Key),
				!Entry.Value.IsEmpty());
		}
		if (FCString::Stricmp(Culture, TEXT("en")) == 0)
		{
			const FString HudPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Source/proxima/UI/ProximaRaidHUD.cpp"));
			FString HudSource;
			TestTrue(TEXT("Released HUD source is readable"), FFileHelper::LoadFileToString(HudSource, *HudPath));
			for (const TPair<FString, FString>& Entry : *Source)
			{
				if (Entry.Key.StartsWith(TEXT("hud.")))
				{
					TestTrue(FString::Printf(TEXT("HUD source uses catalog key %s"), *Entry.Key),
						HudSource.Contains(FString::Printf(TEXT("TEXT(\"%s\")"), *Entry.Key)));
				}
			}
		}
	}
	return true;
}

#endif
