#pragma once

#include "CoreMinimal.h"
#include "Core/ProximaGameApiSubsystem.h"

struct FProximaFrontendItem
{
	FString InstanceId;
	FString DefinitionId;
	int32 Quantity = 0;
};

struct FProximaFrontendSlot
{
	FString SlotId;
	FString InstanceId;
};

struct FProximaFrontendSupportedSlot
{
	FString SlotId;
	FString DisplayName;
	TArray<FString> AllowedDefinitionIds;
};

enum class EProximaFrontendItemAvailability : uint8
{
	NoSlot,
	Incompatible,
	AssignedElsewhere,
	EquippedHere,
	Compatible
};

struct FProximaFrontendCatalog
{
	FString AccountId;
	FString CatalogId;
	FString CatalogVersion;
	TMap<FString, FString> ItemDisplayNames;
	TMap<FString, FString> ItemCategories;
	TMap<FString, FString> ItemDescriptions;
	FString IconManifestId;
	FString IconManifestVersion;
	TMap<FString, FString> ItemIconKeys;

	bool Read(const TSharedPtr<FJsonObject>& Body);
};

struct FProximaFrontendProfile
{
	FString AccountId;
	FString CatalogId;
	FString CatalogVersion;
	int64 Revision = 0;
	bool bHasStashCapacity = false;
	int32 StashCapacitySlots = 0;
	TArray<FProximaFrontendItem> Stash;
	TArray<FProximaFrontendSlot> Slots;
	TArray<FProximaFrontendItem> LoadoutItems;
	TArray<FProximaFrontendSupportedSlot> SupportedSlots;
	TMap<FString, FString> ItemDisplayNames;
	TMap<FString, FString> ItemCategories;
	TMap<FString, FString> ItemDescriptions;
	FString IconManifestId;
	FString IconManifestVersion;
	TMap<FString, FString> ItemIconKeys;

	bool Read(const TSharedPtr<FJsonObject>& Body);
	bool BuildSaveRequest(TArray<FProximaGameApiLoadoutSlot>& OutSlots, FString& OutError) const;
	bool ConfirmsSavedLoadout(const FProximaFrontendProfile& Submitted) const;
	bool ApplyCatalog(const FProximaFrontendCatalog& Catalog);
	FString ItemDisplayName(const FString& DefinitionId) const;
	bool HasAllItemDisplayNames() const;
	TArray<FString> EditableSlotIds() const;
	TArray<FString> StagingSummaryLines(int32 MaxSlotLines = 4) const;
	EProximaFrontendItemAvailability ItemAvailability(int32 SlotIndex, int32 ItemIndex) const;
};

struct FProximaFrontendRaidMapChoice
{
	FName MapId = NAME_None;
	FString DisplayName;
};

struct FProximaFrontendRaidMapChoices
{
	FString AccountId;
	FString CatalogId;
	FString CatalogVersion;
	TArray<FProximaFrontendRaidMapChoice> Maps;

	bool Read(const TSharedPtr<FJsonObject>& Body, const FProximaFrontendProfile& Profile);
};

enum class EProximaMissionAvailability : uint8
{
	Unknown,
	Available,
	Unavailable
};

struct FProximaFrontendMission
{
	FString MissionId;
	FString Title;
	FString Status;
	FString ProviderId;
	EProximaMissionAvailability Availability = EProximaMissionAvailability::Unknown;
	FString UnavailableReason;
	TArray<FString> Objectives;
};

enum class EProximaFrontendProbation : uint8
{
	Unknown,
	Loading,
	Active,
	Cleared
};

struct FProximaFrontendSecurityStatus
{
	EProximaFrontendProbation Probation = EProximaFrontendProbation::Unknown;
	FString ConsequenceId;
	FString Effect;
	FString RecoveryRequirement;
	int32 IncidentCount = 0;

	bool Read(const TSharedPtr<FJsonObject>& Body, const FString& ExpectedAccountId);
	bool ReadProbationObject(const TSharedPtr<FJsonObject>& Details);
};

struct FProximaFrontendMissions
{
	FString AccountId;
	FString ProviderId;
	TArray<FProximaFrontendMission> Missions;
	bool bHasSecurityProbation = false;
	FProximaFrontendSecurityStatus EmbeddedSecurityStatus;

	bool Read(const TSharedPtr<FJsonObject>& Body);
	bool MatchesProvider(const FString& ExpectedProviderId) const;
};

enum class EProximaMissionReceiptOutcome : uint8
{
	Unconfirmed,
	Accepted,
	Denied
};

struct FProximaMissionReceipt
{
	EProximaMissionReceiptOutcome Outcome = EProximaMissionReceiptOutcome::Unconfirmed;
	bool bReplayed = false;
	FString DenialReason;
	bool Read(const TSharedPtr<FJsonObject>& Body, const FString& ExpectedAccountId, const FString& ExpectedMissionId);
};
