#include "Raid/ProximaPlayerHealthPolicy.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool FProximaPlayerHealthPolicy::Load(const FString& CatalogId, const FString& CatalogVersion,
	FProximaPlayerHealthPolicy& OutPolicy, FString& OutFailure)
{
	FString Json;
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("game"), TEXT("player-health-policy.json"));
	if (!FFileHelper::LoadFileToString(Json, *Path))
	{
		OutPolicy = FProximaPlayerHealthPolicy();
		OutFailure = TEXT("Explicit local player-health policy is missing.");
		return false;
	}
	return Parse(Json, CatalogId, CatalogVersion, OutPolicy, OutFailure);
}

bool FProximaPlayerHealthPolicy::Parse(const FString& Json, const FString& CatalogId, const FString& CatalogVersion,
	FProximaPlayerHealthPolicy& OutPolicy, FString& OutFailure)
{
	OutPolicy = FProximaPlayerHealthPolicy();
	OutFailure = TEXT("Local player-health policy is invalid or does not match the admitted catalog.");
	TSharedPtr<FJsonObject> Document;
	double Schema = 0, Initial = 0, Maximum = 0, Damage = 0;
	auto ExactText = [&Document](const TCHAR* Key, const FString& Expected)
	{
		FString Value;
		return Document.IsValid() && Document->TryGetStringField(Key, Value) &&
			Value.Equals(Expected, ESearchCase::CaseSensitive);
	};
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Document) ||
		!Document.IsValid() || Document->Values.Num() != 11 ||
		!Document->TryGetNumberField(TEXT("schema_version"), Schema) || Schema != 1 ||
		!CatalogId.Equals(TEXT("proxima.shipboard.first_playable"), ESearchCase::CaseSensitive) ||
		!CatalogVersion.Equals(TEXT("1.0.0"), ESearchCase::CaseSensitive) ||
		!ExactText(TEXT("policy_id"), TEXT("proxima.shipboard.player_health")) ||
		!ExactText(TEXT("policy_version"), TEXT("1.0.0")) ||
		!ExactText(TEXT("catalog_id"), CatalogId) || !ExactText(TEXT("catalog_version"), CatalogVersion) ||
		!ExactText(TEXT("scope"), TEXT("local_development")) ||
		!ExactText(TEXT("initialization"), TEXT("new_raid_participant_only")) ||
		!ExactText(TEXT("persistence"), TEXT("raid_memory_only")) ||
		!Document->TryGetNumberField(TEXT("initial_health"), Initial) ||
		!Document->TryGetNumberField(TEXT("max_health"), Maximum) ||
		!Document->TryGetNumberField(TEXT("max_accepted_damage"), Damage) ||
		!FMath::IsFinite(Initial) || !FMath::IsFinite(Maximum) || !FMath::IsFinite(Damage) ||
		Initial != 100 || Maximum != 100 || Damage != 100)
	{
		return false;
	}
	OutPolicy.InitialHealth = static_cast<float>(Initial);
	OutPolicy.MaxHealth = static_cast<float>(Maximum);
	OutPolicy.MaxAcceptedDamage = static_cast<float>(Damage);
	OutFailure.Reset();
	return true;
}
