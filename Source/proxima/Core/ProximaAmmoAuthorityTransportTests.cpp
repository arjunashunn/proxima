#if WITH_DEV_AUTOMATION_TESTS

#include "Core/ProximaGameApiSubsystem.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

namespace
{
	const FString TestRaid = TEXT("raid-test");
	const FString TestRaidInstance = TEXT("00000000000000000000000000000001");
	const FString TestParticipant = TEXT("participant-test");
	const FString TestAccount = TEXT("account-test");
	const FString TestCharacter = TEXT("character-test");
	const FString TestOperation = TEXT("00000000000000000000000000000002");
	const FString TestEffect = TEXT("00000000000000000000000000000003");
	const FString TestWeapon = TEXT("00000000000000000000000000000004");

	TSharedPtr<FJsonObject> Object()
	{
		return MakeShared<FJsonObject>();
	}

	TSharedPtr<FJsonObject> MakeSnapshot(const int64 CustodyRevision = 4)
	{
		TSharedPtr<FJsonObject> Snapshot = Object();
		Snapshot->SetStringField(TEXT("raid_id"), TestRaid);
		Snapshot->SetStringField(TEXT("raid_instance_id"), TestRaidInstance);
		Snapshot->SetStringField(TEXT("participant_id"), TestParticipant);
		Snapshot->SetStringField(TEXT("account_id"), TestAccount);
		Snapshot->SetStringField(TEXT("character_id"), TestCharacter);
		Snapshot->SetNumberField(TEXT("lease_epoch"), 2);
		Snapshot->SetNumberField(TEXT("custody_revision"), CustodyRevision);

		TSharedPtr<FJsonObject> Item = Object();
		Item->SetStringField(TEXT("instance_id"), TestWeapon);
		Item->SetStringField(TEXT("definition_id"), TEXT("weapon-test"));
		Item->SetNumberField(TEXT("quantity"), 1);
		Item->SetStringField(TEXT("raid_instance_id"), TestRaidInstance);
		TSharedPtr<FJsonObject> Provenance = Object();
		Provenance->SetStringField(TEXT("raidInstanceId"), TestRaidInstance);
		Provenance->SetStringField(TEXT("source"), TEXT("StarterGrant"));
		Provenance->SetArrayField(TEXT("transferHistory"), {});
		Item->SetObjectField(TEXT("provenance"), Provenance);
		Snapshot->SetArrayField(TEXT("items"), { MakeShared<FJsonValueObject>(Item) });

		TSharedPtr<FJsonObject> Magazine = Object();
		Magazine->SetStringField(TEXT("weapon_instance_id"), TestWeapon);
		Magazine->SetStringField(TEXT("ammo_definition_id"), TEXT("ammo-test"));
		Magazine->SetNumberField(TEXT("capacity"), 5);
		Magazine->SetNumberField(TEXT("loaded_rounds"), 4);
		Magazine->SetNumberField(TEXT("revision"), 3);
		Snapshot->SetArrayField(TEXT("magazines"), { MakeShared<FJsonValueObject>(Magazine) });
		Snapshot->SetArrayField(TEXT("pending_effects"), {
			MakeShared<FJsonValueObject>([]()
			{
				TSharedPtr<FJsonObject> Pending = Object();
				Pending->SetStringField(TEXT("operation_id"), TestOperation);
				Pending->SetStringField(TEXT("effect_id"), TestEffect);
				return Pending;
			}())
		});
		Snapshot->SetArrayField(TEXT("pending_loot_operations"), {});
		Snapshot->SetArrayField(TEXT("pending_ammo_projections"), {});
		return Snapshot;
	}

	TSharedPtr<FJsonObject> MakeRequest()
	{
		TSharedPtr<FJsonObject> Request = Object();
		Request->SetNumberField(TEXT("schema_version"), 1);
		Request->SetStringField(TEXT("operation_id"), TestOperation);
		Request->SetStringField(TEXT("raid_instance_id"), TestRaidInstance);
		Request->SetStringField(TEXT("participant_id"), TestParticipant);
		Request->SetStringField(TEXT("weapon_instance_id"), TestWeapon);
		Request->SetNumberField(TEXT("lease_epoch"), 2);
		Request->SetNumberField(TEXT("expected_custody_revision"), 3);
		Request->SetNumberField(TEXT("expected_magazine_revision"), 2);
		Request->SetStringField(TEXT("kind"), TEXT("FIRE"));
		Request->SetNumberField(TEXT("rounds"), 1);
		Request->SetArrayField(TEXT("debits"), {});
		TSharedPtr<FJsonObject> Effect = Object();
		Effect->SetStringField(TEXT("effect_id"), TestEffect);
		TSharedPtr<FJsonObject> Payload = Object();
		Payload->SetStringField(TEXT("shot"), TEXT("durable-effect"));
		Effect->SetObjectField(TEXT("payload"), Payload);
		Request->SetObjectField(TEXT("effect"), Effect);
		return Request;
	}

	TSharedPtr<FJsonObject> MakeReceipt()
	{
		TSharedPtr<FJsonObject> Receipt = Object();
		Receipt->SetBoolField(TEXT("ok"), true);
		Receipt->SetStringField(TEXT("status"), TEXT("COMMITTED"));
		Receipt->SetField(TEXT("reason"), MakeShared<FJsonValueNull>());
		Receipt->SetStringField(TEXT("operation_id"), TestOperation);
		Receipt->SetStringField(TEXT("payload_digest"), FString::ChrN(64, TEXT('a')));
		Receipt->SetBoolField(TEXT("replayed"), false);
		Receipt->SetNumberField(TEXT("lease_epoch"), 2);
		Receipt->SetStringField(TEXT("raid_instance_id"), TestRaidInstance);
		Receipt->SetStringField(TEXT("participant_id"), TestParticipant);
		Receipt->SetStringField(TEXT("weapon_instance_id"), TestWeapon);
		Receipt->SetStringField(TEXT("kind"), TEXT("FIRE"));
		Receipt->SetNumberField(TEXT("committed_rounds"), 1);
		Receipt->SetStringField(TEXT("effect_status"), TEXT("PENDING"));
		Receipt->SetObjectField(TEXT("snapshot"), MakeSnapshot());
		Receipt->SetStringField(TEXT("snapshot_digest"), FString::ChrN(64, TEXT('b')));
		return Receipt;
	}

	TSharedPtr<FJsonObject> MakeCompletion()
	{
		TSharedPtr<FJsonObject> Completion = Object();
		Completion->SetBoolField(TEXT("ok"), true);
		Completion->SetStringField(TEXT("status"), TEXT("COMPLETED"));
		Completion->SetStringField(TEXT("operation_id"), TestOperation);
		Completion->SetStringField(TEXT("effect_id"), TestEffect);
		Completion->SetStringField(TEXT("payload_digest"), FString::ChrN(64, TEXT('a')));
		Completion->SetStringField(TEXT("commit_id"), TEXT("combat-commit-1"));
		Completion->SetStringField(TEXT("commit_digest"), FString::ChrN(64, TEXT('c')));
		Completion->SetNumberField(TEXT("lease_epoch"), 2);
		Completion->SetBoolField(TEXT("replayed"), false);
		return Completion;
	}

	TSharedPtr<FJsonObject> MakeAckRequest()
	{
		TSharedPtr<FJsonObject> Request = Object();
		Request->SetNumberField(TEXT("schema_version"), 1);
		Request->SetStringField(TEXT("operation_id"), TestOperation);
		Request->SetStringField(TEXT("raid_instance_id"), TestRaidInstance);
		Request->SetStringField(TEXT("participant_id"), TestParticipant);
		Request->SetNumberField(TEXT("lease_epoch"), 2);
		Request->SetStringField(TEXT("payload_digest"), FString::ChrN(64, TEXT('a')));
		Request->SetNumberField(TEXT("expected_custody_revision"), 4);
		Request->SetStringField(TEXT("snapshot_digest"), FString::ChrN(64, TEXT('e')));
		return Request;
	}

	TSharedPtr<FJsonObject> MakeAcknowledgement()
	{
		TSharedPtr<FJsonObject> Ack = Object();
		Ack->SetBoolField(TEXT("ok"), true);
		Ack->SetStringField(TEXT("status"), TEXT("ACKNOWLEDGED"));
		Ack->SetStringField(TEXT("operation_id"), TestOperation);
		Ack->SetStringField(TEXT("payload_digest"), FString::ChrN(64, TEXT('a')));
		Ack->SetBoolField(TEXT("replayed"), false);
		Ack->SetNumberField(TEXT("lease_epoch"), 2);
		Ack->SetNumberField(TEXT("custody_revision"), 5);
		Ack->SetObjectField(TEXT("snapshot"), MakeSnapshot(5));
		Ack->SetStringField(TEXT("snapshot_digest"), FString::ChrN(64, TEXT('d')));
		Ack->SetStringField(TEXT("effect_status"), TEXT("PENDING"));
		return Ack;
	}

	TSharedPtr<FJsonObject> MakeRecovery()
	{
		TSharedPtr<FJsonObject> Recovery = Object();
		Recovery->SetBoolField(TEXT("ok"), true);
		Recovery->SetStringField(TEXT("state"), TEXT("COMMITTED"));
		Recovery->SetObjectField(TEXT("request"), MakeRequest());
		Recovery->SetObjectField(TEXT("receipt"), MakeReceipt());
		Recovery->SetStringField(TEXT("projection_status"), TEXT("PENDING"));
		Recovery->SetField(TEXT("acknowledged_epoch"), MakeShared<FJsonValueNull>());
		Recovery->SetField(TEXT("acknowledged_revision"), MakeShared<FJsonValueNull>());
		Recovery->SetField(TEXT("acknowledged_digest"), MakeShared<FJsonValueNull>());
		Recovery->SetField(TEXT("acknowledgement"), MakeShared<FJsonValueNull>());
		Recovery->SetObjectField(TEXT("effect_completion"), MakeCompletion());
		return Recovery;
	}

	TSharedPtr<FJsonObject> MakeAcknowledgedRecovery()
	{
		TSharedPtr<FJsonObject> Recovery = MakeRecovery();
		Recovery->SetStringField(TEXT("projection_status"), TEXT("ACKNOWLEDGED"));
		Recovery->SetNumberField(TEXT("acknowledged_epoch"), 2);
		Recovery->SetNumberField(TEXT("acknowledged_revision"), 5);
		Recovery->SetStringField(TEXT("acknowledged_digest"), FString::ChrN(64, TEXT('e')));
		Recovery->SetObjectField(TEXT("acknowledgement"), MakeAcknowledgement());
		return Recovery;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaAmmoAuthorityTransportTest,
	"Proxima.Core.AmmoAuthority.StrictRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaAmmoAuthorityTransportTest::RunTest(const FString& Parameters)
{
	const FString InstanceText = TestRaidInstance;
	const TSharedPtr<FJsonObject> SnapshotResponse = Object();
	SnapshotResponse->SetBoolField(TEXT("ok"), true);
	SnapshotResponse->SetObjectField(TEXT("snapshot"), MakeSnapshot());
	SnapshotResponse->SetStringField(TEXT("snapshot_digest"), FString::ChrN(64, TEXT('b')));
	TestTrue(TEXT("Exact authenticated snapshot wrapper is accepted"),
		UProximaGameApiSubsystem::ValidateAmmoSnapshotContractForTest(SnapshotResponse, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter));
	SnapshotResponse->SetBoolField(TEXT("untrusted_extra"), true);
	TestFalse(TEXT("Snapshot wrapper rejects unrecognized fields"),
		UProximaGameApiSubsystem::ValidateAmmoSnapshotContractForTest(SnapshotResponse, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter));

	const TSharedPtr<FJsonObject> Request = MakeRequest();
	const TSharedPtr<FJsonObject> Recovery = MakeRecovery();
	TestTrue(TEXT("Recovery preserves and validates server effect_completion"),
		UProximaGameApiSubsystem::ValidateAmmoRecoveryContractForTest(Recovery, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter, TestOperation, Request, nullptr));
	const TSharedPtr<FJsonObject> AckRequest = MakeAckRequest();
	const TSharedPtr<FJsonObject> Acknowledged = MakeAcknowledgedRecovery();
	TestTrue(TEXT("Acknowledged recovery distinguishes request and post-ACK snapshot digests"),
		UProximaGameApiSubsystem::ValidateAmmoRecoveryContractForTest(Acknowledged, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter, TestOperation, Request, AckRequest));
	Acknowledged->SetStringField(TEXT("acknowledged_digest"), FString::ChrN(64, TEXT('d')));
	TestFalse(TEXT("Acknowledged recovery rejects a substituted pre-ACK digest"),
		UProximaGameApiSubsystem::ValidateAmmoRecoveryContractForTest(Acknowledged, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter, TestOperation, Request, AckRequest));
	TSharedPtr<FJsonObject> Unknown = Object();
	Unknown->SetBoolField(TEXT("ok"), true);
	Unknown->SetStringField(TEXT("state"), TEXT("UNKNOWN"));
	TestTrue(TEXT("Exact unknown recovery state is decoded without a receipt"),
		UProximaGameApiSubsystem::ValidateAmmoRecoveryContractForTest(Unknown, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter, TestOperation, Request, nullptr));
	Unknown->SetStringField(TEXT("receipt"), TEXT("untrusted"));
	TestFalse(TEXT("Unknown recovery rejects fabricated receipt data"),
		UProximaGameApiSubsystem::ValidateAmmoRecoveryContractForTest(Unknown, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter, TestOperation, Request, nullptr));

	const TSharedPtr<FJsonObject>* CompletionField = nullptr;
	Recovery->TryGetObjectField(TEXT("effect_completion"), CompletionField);
	(*CompletionField)->SetStringField(TEXT("effect_id"), TestOperation);
	TestFalse(TEXT("Recovery rejects completion for another effect"),
		UProximaGameApiSubsystem::ValidateAmmoRecoveryContractForTest(Recovery, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter, TestOperation, Request, nullptr));

	Recovery->SetObjectField(TEXT("effect_completion"), MakeCompletion());
	const TSharedPtr<FJsonObject>* RestoredCompletion = nullptr;
	Recovery->TryGetObjectField(TEXT("effect_completion"), RestoredCompletion);
	(*RestoredCompletion)->SetStringField(TEXT("untrusted_proof"), TEXT("client"));
	TestFalse(TEXT("Recovery rejects caller-supplied proof fields"),
		UProximaGameApiSubsystem::ValidateAmmoRecoveryContractForTest(Recovery, TestRaid,
			InstanceText, TestParticipant, TestAccount, TestCharacter, TestOperation, Request, nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaAdmissionLivenessTest,
	"Proxima.Core.Admission.LookupCancellationFence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaAdmissionLivenessTest::RunTest(const FString& Parameters)
{
	for (const TCHAR* Scenario : { TEXT("timeout"), TEXT("cancellation") })
	{
		bool bStillWanted = false;
		int32 PostQueueCalls = 0;
		int32 CompletionCalls = 0;
		int32 CancellationCalls = 0;
		int32 OtherCompletionCalls = 0;

		const FProximaGameApiCompletion Completion = FProximaGameApiCompletion::CreateLambda(
			[&](const FProximaGameApiResponse& Response)
			{
				++CompletionCalls;
				if (!Response.bSucceeded &&
					Response.ErrorCode == FName(TEXT("ADMISSION_REQUEST_CANCELLED")))
				{
					++CancellationCalls;
				}
				else
				{
					++OtherCompletionCalls;
				}
			});

		UProximaGameApiSubsystem::ContinueAdmissionAfterLookup(
			[&bStillWanted]() { return bStillWanted; },
			[&PostQueueCalls]() { ++PostQueueCalls; },
			Completion);

		const FString Label = FString::Printf(TEXT("After %s"), Scenario);
		TestEqual(*FString::Printf(TEXT("%s queues no admission POST"), *Label), PostQueueCalls, 0);
		TestEqual(*FString::Printf(TEXT("%s completes exactly once"), *Label), CompletionCalls, 1);
		TestEqual(*FString::Printf(TEXT("%s delivers only cancellation"), *Label), CancellationCalls, 1);
		TestEqual(*FString::Printf(TEXT("%s delivers no other result"), *Label), OtherCompletionCalls, 0);
	}

	return true;
}

#endif
