#if WITH_DEV_AUTOMATION_TESTS

#include "Weapons/ProximaWeaponAmmoAuthority.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

namespace
{
	FGuid ParseGuid(const TCHAR* Value)
	{
		FGuid Result;
		FGuid::ParseExact(Value, EGuidFormats::DigitsLower, Result);
		return Result;
	}

	FString RepeatedCharacter(const TCHAR Value)
	{
		FString Result;
		Result.Reserve(64);
		for (int32 Index = 0; Index < 64; ++Index)
		{
			Result.AppendChar(Value);
		}
		return Result;
	}

	TSharedPtr<FJsonObject> MakeAmmoSnapshotResponse()
	{
		TSharedPtr<FJsonObject> Snapshot = MakeShared<FJsonObject>();
		Snapshot->SetStringField(TEXT("raid_id"), TEXT("raid-maintenance"));
		Snapshot->SetStringField(TEXT("raid_instance_id"), TEXT("00000000000000000000000000000001"));
		Snapshot->SetStringField(TEXT("participant_id"), TEXT("participant-player"));
		Snapshot->SetStringField(TEXT("account_id"), TEXT("account-local"));
		Snapshot->SetStringField(TEXT("character_id"), TEXT("character-local"));
		Snapshot->SetNumberField(TEXT("lease_epoch"), 4);
		Snapshot->SetNumberField(TEXT("custody_revision"), 12);

		TArray<TSharedPtr<FJsonValue>> Items;
		const auto AddItem = [&Items](const TCHAR* InstanceId, const TCHAR* DefinitionId, const int32 Quantity)
		{
			TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("instance_id"), InstanceId);
			Item->SetStringField(TEXT("definition_id"), DefinitionId);
			Item->SetNumberField(TEXT("quantity"), Quantity);
			Item->SetStringField(TEXT("raid_instance_id"), TEXT("00000000000000000000000000000009"));
			Item->SetObjectField(TEXT("provenance"), MakeShared<FJsonObject>());
			Items.Add(MakeShared<FJsonValueObject>(Item));
		};
		AddItem(TEXT("00000000000000000000000000000002"),
			TEXT("shipboard.weapon.pressure_rivet_carbine"), 1);
		AddItem(TEXT("00000000000000000000000000000003"),
			TEXT("shipboard.ammo.captive_bolt_round"), 5);
		AddItem(TEXT("00000000000000000000000000000004"),
			TEXT("shipboard.ammo.captive_bolt_round"), 6);
		Snapshot->SetArrayField(TEXT("items"), Items);

		TSharedPtr<FJsonObject> Magazine = MakeShared<FJsonObject>();
		Magazine->SetStringField(TEXT("weapon_instance_id"), TEXT("00000000000000000000000000000002"));
		Magazine->SetStringField(TEXT("ammo_definition_id"), TEXT("shipboard.ammo.captive_bolt_round"));
		Magazine->SetNumberField(TEXT("capacity"), 10);
		Magazine->SetNumberField(TEXT("loaded_rounds"), 2);
		Magazine->SetNumberField(TEXT("revision"), 3);
		TArray<TSharedPtr<FJsonValue>> Magazines;
		Magazines.Add(MakeShared<FJsonValueObject>(Magazine));
		Snapshot->SetArrayField(TEXT("magazines"), Magazines);
		const TArray<TSharedPtr<FJsonValue>> Empty;
		Snapshot->SetArrayField(TEXT("pending_effects"), Empty);
		Snapshot->SetArrayField(TEXT("pending_loot_operations"), Empty);
		Snapshot->SetArrayField(TEXT("pending_ammo_projections"), Empty);

		TSharedPtr<FJsonObject> Response = MakeShared<FJsonObject>();
		Response->SetBoolField(TEXT("ok"), true);
		Response->SetObjectField(TEXT("snapshot"), Snapshot);
		Response->SetStringField(TEXT("snapshot_digest"), RepeatedCharacter(TEXT('a')));
		return Response;
	}

	bool ParseFixture(const TSharedPtr<FJsonObject>& Body, ProximaWeaponAmmoAuthority::FSnapshot& Out)
	{
		FString Failure;
		return ProximaWeaponAmmoAuthority::ParseSnapshotResponse(
			Body, TEXT("raid-maintenance"), TEXT("00000000000000000000000000000001"),
			TEXT("participant-player"), TEXT("account-local"), TEXT("character-local"),
			TEXT("00000000000000000000000000000002"),
			TEXT("shipboard.weapon.pressure_rivet_carbine"),
			TEXT("shipboard.ammo.captive_bolt_round"), 10, Out, Failure);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaWeaponAmmoAuthorityProtocolTest,
	"Proxima.Weapons.AmmoAuthorityProtocol",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaWeaponAmmoAuthorityProtocolTest::RunTest(const FString& Parameters)
{
	using namespace ProximaWeaponAmmoAuthority;
	FSnapshot Snapshot;
	if (!TestTrue(TEXT("Strict current snapshot is accepted"), ParseFixture(MakeAmmoSnapshotResponse(), Snapshot)))
	{
		return false;
	}
	TestTrue(TEXT("Clean snapshot permits constructing an operation"), Snapshot.CanStartOperation());
	const FMagazine* InitialMagazine = Snapshot.FindMagazine(TEXT("00000000000000000000000000000002"));
	if (!TestNotNull(TEXT("Selected magazine exists"), InitialMagazine))
	{
		return false;
	}
	TestEqual(TEXT("Snapshot carries authoritative loaded rounds"), InitialMagazine->LoadedRounds, 2);

	TSharedPtr<FJsonObject> Reload;
	FString Failure;
	if (!TestTrue(TEXT("Reload request is bounded by free magazine capacity"),
		BuildReloadRequest(Snapshot, TEXT("00000000000000000000000000000002"),
			TEXT("shipboard.ammo.captive_bolt_round"), 20,
			ParseGuid(TEXT("00000000000000000000000000000005")),
			Reload, Failure)))
	{
		return false;
	}
	double Rounds = 0.0;
	TestTrue(TEXT("Reload consumes only eight rounds"), Reload->TryGetNumberField(TEXT("rounds"), Rounds) && Rounds == 8.0);
	const TArray<TSharedPtr<FJsonValue>>* Debits = nullptr;
	TestTrue(TEXT("Reload carries explicit reserve debits"), Reload->TryGetArrayField(TEXT("debits"), Debits) && Debits);
	if (Debits && Debits->Num() == 2)
	{
		double FirstDebit = 0.0, SecondDebit = 0.0;
		(*Debits)[0]->AsObject()->TryGetNumberField(TEXT("quantity"), FirstDebit);
		(*Debits)[1]->AsObject()->TryGetNumberField(TEXT("quantity"), SecondDebit);
		TestTrue(TEXT("Debits are deterministic by item identity and total to loaded rounds"),
			FirstDebit == 5.0 && SecondDebit == 3.0);
	}
	else
	{
		AddError(TEXT("Reload did not emit the expected two exact debit preimages."));
	}

	TSharedPtr<FJsonObject> EffectPayload = MakeShared<FJsonObject>();
	EffectPayload->SetStringField(TEXT("schema"), TEXT("shot-effect-v1"));
	TSharedPtr<FJsonObject> Fire;
	TestTrue(TEXT("Fire operation includes a stable effect ID and payload"),
		BuildFireRequest(Snapshot, TEXT("00000000000000000000000000000002"),
			FGuid::NewGuid(), FGuid::NewGuid(), EffectPayload, Fire, Failure));
	TestEqual(TEXT("Fire spends exactly one round"), Fire->GetNumberField(TEXT("rounds")), 1.0);
	FSnapshot EmptyMagazineSnapshot = Snapshot;
	EmptyMagazineSnapshot.Magazines[0].LoadedRounds = 0;
	TestFalse(TEXT("Empty authoritative magazine cannot produce a fire request"),
		BuildFireRequest(EmptyMagazineSnapshot, TEXT("00000000000000000000000000000002"),
			FGuid::NewGuid(), FGuid::NewGuid(), EffectPayload, Fire, Failure));

	FSnapshot PendingSnapshot = Snapshot;
	PendingSnapshot.PendingProjectionOperationIds.Add(TEXT("00000000000000000000000000000005"));
	TSharedPtr<FJsonObject> Ack;
	TestTrue(TEXT("Projection ack is built only from the current pending projection"),
		BuildProjectionAcknowledgement(PendingSnapshot,
			ParseGuid(TEXT("00000000000000000000000000000005")),
			RepeatedCharacter(TEXT('b')), Ack, Failure));
	TestEqual(TEXT("Ack echoes the current snapshot digest"), Ack->GetStringField(TEXT("snapshot_digest")),
		Snapshot.Digest);
	TestFalse(TEXT("Unknown projection cannot be acknowledged"),
		BuildProjectionAcknowledgement(Snapshot,
			ParseGuid(TEXT("00000000000000000000000000000005")),
			RepeatedCharacter(TEXT('b')), Ack, Failure));

	TSharedPtr<FJsonObject> Invalid = MakeAmmoSnapshotResponse();
	Invalid->GetObjectField(TEXT("snapshot"))->SetStringField(TEXT("participant_id"), TEXT("foreign-player"));
	TestFalse(TEXT("Foreign participant snapshot is rejected"), ParseFixture(Invalid, Snapshot));
	Invalid = MakeAmmoSnapshotResponse();
	TArray<TSharedPtr<FJsonValue>> DuplicateItems;
	const TSharedPtr<FJsonObject> SnapshotObject = Invalid->GetObjectField(TEXT("snapshot"));
	const TArray<TSharedPtr<FJsonValue>>& OriginalItems = SnapshotObject->GetArrayField(TEXT("items"));
	DuplicateItems = OriginalItems;
	DuplicateItems.Add(OriginalItems[0]);
	SnapshotObject->SetArrayField(TEXT("items"), DuplicateItems);
	TestFalse(TEXT("Duplicate item identity is rejected"), ParseFixture(Invalid, Snapshot));

	Invalid = MakeAmmoSnapshotResponse();
	TArray<TSharedPtr<FJsonValue>> PendingProjections;
	PendingProjections.Add(MakeShared<FJsonValueString>(TEXT("00000000000000000000000000000006")));
	Invalid->GetObjectField(TEXT("snapshot"))->SetArrayField(TEXT("pending_ammo_projections"), PendingProjections);
	TestTrue(TEXT("Snapshot with unresolved projections is parsed but cannot start another operation"),
		ParseFixture(Invalid, Snapshot));
	TestFalse(TEXT("Unresolved projection blocks new ammo operations"), Snapshot.CanStartOperation());
	TestFalse(TEXT("Unresolved projection blocks reload request"),
		BuildReloadRequest(Snapshot, TEXT("00000000000000000000000000000002"),
			TEXT("shipboard.ammo.captive_bolt_round"), 1, FGuid::NewGuid(), Reload, Failure));
	return true;
}

#endif
