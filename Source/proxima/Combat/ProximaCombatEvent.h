#pragma once

#include "CoreMinimal.h"
#include "Core/ProximaTypes.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "ProximaCombatEvent.generated.h"

class AActor;

UENUM(BlueprintType)
enum class EProximaNpcRole : uint8
{
    Combatant,
    Civilian
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaDamageContext
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    FGuid WeaponInstanceId;

    UPROPERTY(BlueprintReadOnly)
    FName WeaponDefinitionId;

    UPROPERTY(BlueprintReadOnly)
    FName FinalDamageSource;
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaNpcDeathEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    FGuid EventId;

    UPROPERTY(BlueprintReadOnly)
    FGuid RaidInstanceId;

    UPROPERTY(BlueprintReadOnly)
    FGuid VictimEntityId;

    UPROPERTY(BlueprintReadOnly)
    EProximaNpcRole VictimRole = EProximaNpcRole::Combatant;

    UPROPERTY(BlueprintReadOnly)
    TObjectPtr<AActor> VictimActor;

    UPROPERTY(BlueprintReadOnly)
    TObjectPtr<AActor> InstigatorActor;

    UPROPERTY(BlueprintReadOnly)
    FProximaParticipantId InstigatorPlayerId;

    UPROPERTY(BlueprintReadOnly)
    FGuid WeaponInstanceId;

    UPROPERTY(BlueprintReadOnly)
    FName WeaponDefinitionId;

    UPROPERTY(BlueprintReadOnly)
    float Damage = 0.0f;

    UPROPERTY(BlueprintReadOnly)
    FName FinalDamageSource;

    UPROPERTY(BlueprintReadOnly)
    TArray<FProximaInventoryItem> EquipmentItems;

    bool IsValid() const
    {
        if (!EventId.IsValid() || !RaidInstanceId.IsValid() || !VictimEntityId.IsValid() ||
            (VictimRole != EProximaNpcRole::Combatant && VictimRole != EProximaNpcRole::Civilian) ||
            !::IsValid(VictimActor.Get()) || !FMath::IsFinite(Damage) || Damage <= 0.0f)
        {
            return false;
        }

        if ((VictimRole == EProximaNpcRole::Combatant && EquipmentItems.IsEmpty()) ||
            (VictimRole == EProximaNpcRole::Civilian && !EquipmentItems.IsEmpty()))
        {
            return false;
        }

        TSet<FGuid> ItemIds;
        for (const FProximaInventoryItem& Item : EquipmentItems)
        {
            if (!Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() || Item.Quantity <= 0 ||
                Item.RaidInstanceId != RaidInstanceId || Item.ProvenanceSource != FName(TEXT("NpcEquipment")) ||
                !Item.TransferHistory.IsEmpty() || ItemIds.Contains(Item.InstanceId))
            {
                return false;
            }
            ItemIds.Add(Item.InstanceId);
        }
        return true;
    }
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaNpcDeathReceipt
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    FGuid EventId;

    UPROPERTY(BlueprintReadOnly)
    bool bReplayed = false;

    UPROPERTY(BlueprintReadOnly)
    FString CorpseContainerId;

    UPROPERTY(BlueprintReadOnly)
    FString LootCustodyId;

    UPROPERTY(BlueprintReadOnly)
    FString ConsequenceId;

    uint64 SnapshotRevision = 0;

    UPROPERTY(BlueprintReadOnly)
    TArray<FProximaInventoryItem> Items;

    UPROPERTY(BlueprintReadOnly)
    bool bClaimAvailable = false;

    bool IsValidFor(const FProximaNpcDeathEvent& Event) const
    {
        if (!Event.IsValid() || EventId != Event.EventId)
        {
            return false;
        }

        switch (Event.VictimRole)
        {
        case EProximaNpcRole::Combatant:
        {
            FGuid ParsedCorpseContainerId;
            FGuid ParsedLootCustodyId;
            if (!FGuid::ParseExact(CorpseContainerId, EGuidFormats::DigitsLower, ParsedCorpseContainerId) ||
                !FGuid::ParseExact(LootCustodyId, EGuidFormats::DigitsLower, ParsedLootCustodyId) ||
                !ParsedCorpseContainerId.IsValid() || !ParsedLootCustodyId.IsValid() ||
                ParsedCorpseContainerId.ToString(EGuidFormats::DigitsLower) != CorpseContainerId ||
                ParsedLootCustodyId.ToString(EGuidFormats::DigitsLower) != LootCustodyId ||
                !ConsequenceId.IsEmpty() || SnapshotRevision == 0 || !bClaimAvailable ||
                Items.Num() != Event.EquipmentItems.Num())
            {
                return false;
            }
            TSet<FGuid> ItemIds;
            for (const FProximaInventoryItem& Item : Items)
            {
                if (!Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() || Item.Quantity <= 0 ||
                    Item.RaidInstanceId != Event.RaidInstanceId || Item.ProvenanceSource != FName(TEXT("NpcEquipment")) ||
                    !Item.TransferHistory.IsEmpty() || ItemIds.Contains(Item.InstanceId))
                {
                    return false;
                }
                ItemIds.Add(Item.InstanceId);
            }
            for (const FProximaInventoryItem& EventItem : Event.EquipmentItems)
            {
                if (!Items.ContainsByPredicate([&EventItem](const FProximaInventoryItem& Item)
                    {
                        return Item.InstanceId == EventItem.InstanceId &&
                            Item.DefinitionId == EventItem.DefinitionId &&
                            Item.Quantity == EventItem.Quantity &&
                            Item.RaidInstanceId == EventItem.RaidInstanceId &&
                            Item.ProvenanceSource == EventItem.ProvenanceSource &&
                            Item.TransferHistory == EventItem.TransferHistory;
                    }))
                {
                    return false;
                }
            }
            return true;
        }
        case EProximaNpcRole::Civilian:
            return !ConsequenceId.TrimStartAndEnd().IsEmpty() &&
                CorpseContainerId.IsEmpty() && LootCustodyId.IsEmpty() &&
                Items.IsEmpty() && !bClaimAvailable;
        default:
            return false;
        }
    }
};

DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaNpcDeathInstigatorResolver,
    const AActor*, FProximaParticipantId&);
DECLARE_DELEGATE_RetVal_OneParam(FProximaNpcDeathReceipt, FProximaNpcDeathHandler, const FProximaNpcDeathEvent&);
