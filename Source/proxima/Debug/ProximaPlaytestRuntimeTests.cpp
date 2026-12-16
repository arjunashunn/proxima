#if WITH_DEV_AUTOMATION_TESTS

#include "ProximaPlaytest/ProximaPlaytestCharacter.h"
#include "ProximaPlaytest/ProximaPlaytestGameMode.h"
#include "ProximaPlaytest/ProximaPlaytestNpc.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaPlaytestRuntimeTest,
	"Proxima.Playtest.Runtime.Composition",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlaytestRuntimeTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (UWorld* Candidate = Context.World())
		{
			if (Candidate->GetAuthGameMode<AProximaPlaytestGameMode>())
			{
				World = Candidate;
				break;
			}
		}
	}
	if (!TestNotNull(TEXT("Standalone playtest world exists"), World)) return false;
	APlayerController* Controller = World->GetFirstPlayerController();
	if (!TestNotNull(TEXT("Player controller exists"), Controller)) return false;
	AProximaPlaytestCharacter* Player = Cast<AProximaPlaytestCharacter>(Controller->GetPawn());
	if (!TestNotNull(TEXT("Player possesses the prototype character"), Player)) return false;
	if (TestNotNull(TEXT("Player rig is loaded"), Player->GetMesh()->GetSkeletalMeshAsset()))
	{
		TestEqual(TEXT("Player uses its rig"), Player->GetMesh()->GetSkeletalMeshAsset()->GetName(),
			FString(TEXT("SK_Player")));
	}
	if (UAnimSingleNodeInstance* Animation = Player->GetMesh()->GetSingleNodeInstance())
	{
		TestNotNull(TEXT("Player walk animation is configured"), Animation->GetCurrentAsset());
	}
	else
	{
		AddError(TEXT("Player walk animation instance is missing"));
	}

	int32 Civilians = 0;
	int32 Enemies = 0;
	for (TActorIterator<AProximaPlaytestNpc> It(World); It; ++It)
	{
		const USkeletalMeshComponent* Visual = It->FindComponentByClass<USkeletalMeshComponent>();
		if (!TestNotNull(TEXT("NPC has its rig"), Visual ? Visual->GetSkeletalMeshAsset() : nullptr)) continue;
		if (UAnimSingleNodeInstance* Animation = Visual->GetSingleNodeInstance())
		{
			TestNotNull(TEXT("NPC walk animation is configured"), Animation->GetCurrentAsset());
		}
		else
		{
			AddError(TEXT("NPC walk animation instance is missing"));
		}
		if (Visual->GetSkeletalMeshAsset()->GetName() == TEXT("SK_Civilian")) ++Civilians;
		if (Visual->GetSkeletalMeshAsset()->GetName() == TEXT("SK_Enemy")) ++Enemies;
	}
	TestEqual(TEXT("Two civilians spawned"), Civilians, 2);
	TestEqual(TEXT("Two enemies spawned"), Enemies, 2);

	if (TestNotNull(TEXT("Player input exists"), Controller->PlayerInput.Get()))
	{
		Controller->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.f));
		Controller->PlayerInput->ProcessInputStack(TArray<UInputComponent*>(), 1.f / 60.f, false);
		Player->ConsumeMovementInputVector();
		Player->Tick(1.f / 60.f);
		TestFalse(TEXT("W supplies movement input"), Player->ConsumeMovementInputVector().IsNearlyZero());
		Controller->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.f));
	}
	return true;
}

#endif
