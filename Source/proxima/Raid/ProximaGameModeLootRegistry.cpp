#include "Raid/ProximaGameMode.h"

bool AProximaGameMode::RegisterLootInstanceOnServer(const FGuid& RaidId, const FGuid& ItemInstanceId)
{
	FGuid ReservationId;
	return ReserveLootInstancesOnServer(RaidId, { ItemInstanceId }, ReservationId) &&
		CommitLootInstanceReservationOnServer(ReservationId);
}

bool AProximaGameMode::ReserveLootInstancesOnServer(
	const FGuid& RaidId, const TArray<FGuid>& ItemInstanceIds, FGuid& OutReservationId)
{
	OutReservationId.Invalidate();
	const AProximaGameState* State = GetProximaGameState();
	FGuid CurrentRaidId;
	if (!HasAuthority() || !State || ItemInstanceIds.IsEmpty() || ItemInstanceIds.Num() > 128 ||
		(State->RaidPhase != EProximaRaidPhase::WaitingPlayers && State->RaidPhase != EProximaRaidPhase::Active) ||
		!State->RaidInstanceId.TryToGuid(CurrentRaidId) || CurrentRaidId != RaidId)
	{
		return false;
	}
	TSet<FGuid> Unique;
	for (const FGuid& ItemId : ItemInstanceIds)
	{
		if (!ItemId.IsValid() || Unique.Contains(ItemId) || LootInstanceIds.Contains(ItemId))
		{
			return false;
		}
		Unique.Add(ItemId);
	}
	OutReservationId = FGuid::NewGuid();
	for (const FGuid& ItemId : ItemInstanceIds)
	{
		LootInstanceIds.Add(ItemId);
	}
	LootInstanceReservations.Add(OutReservationId, ItemInstanceIds);
	return true;
}

bool AProximaGameMode::CommitLootInstanceReservationOnServer(const FGuid& ReservationId)
{
	return HasAuthority() && ReservationId.IsValid() && LootInstanceReservations.Remove(ReservationId) == 1;
}

bool AProximaGameMode::RollbackLootInstanceReservationOnServer(const FGuid& ReservationId)
{
	if (!HasAuthority() || !ReservationId.IsValid()) return false;
	TArray<FGuid> Reserved;
	if (!LootInstanceReservations.RemoveAndCopyValue(ReservationId, Reserved)) return false;
	for (const FGuid& ItemId : Reserved)
	{
		LootInstanceIds.Remove(ItemId);
	}
	return true;
}
