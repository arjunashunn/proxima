#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InputComponent.h"
#include "EnhancedInputComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "InputMappingContext.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaInputConfig.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaNativeInputAutomationTest,
	"Proxima.Player.Input.NativeDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNativeInputAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaNativeInputTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	if (!TestNotNull(TEXT("Controller spawned"), Controller) || !TestNotNull(TEXT("Character spawned"), Character))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Player = NewObject<ULocalPlayer>(GEngine);
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
	const FName UnrelatedAxis(TEXT("Proxima_Test_UnrelatedAxis"));
	Controller->PlayerInput->AddAxisMapping(FInputAxisKeyMapping(UnrelatedAxis, EKeys::Up, 1.0f));
	Controller->Possess(Character);
	UInputComponent* Input = NewObject<UInputComponent>(Character);
	Character->SetupPlayerInputComponent(Input);

	if (!TestEqual(TEXT("Two movement axes bound"), Input->AxisBindings.Num(), 2) ||
		!TestTrue(TEXT("Mouse and gamepad look axes bound"), Input->AxisKeyBindings.Num() >= 4) ||
		!TestTrue(TEXT("Keyboard and gamepad actions bound"), Input->KeyBindings.Num() >= 4))
	{
		World->DestroyWorld(false);
		return false;
	}
	const int32 LookBindingCount = Input->AxisKeyBindings.Num();
	const int32 ActionBindingCount = Input->KeyBindings.Num();
	const FName ForwardAxis = Input->AxisBindings[0].AxisName;
	const FName RightAxis = Input->AxisBindings[1].AxisName;
	auto HasMapping = [Controller](FName Axis, FKey Key, float Scale)
	{
		return Controller->PlayerInput->GetKeysForAxis(Axis).ContainsByPredicate(
			[Key, Scale](const FInputAxisKeyMapping& Mapping) { return Mapping.Key == Key && Mapping.Scale == Scale; });
	};
	TestTrue(TEXT("W moves forward"), HasMapping(ForwardAxis, EKeys::W, 1.0f));
	TestTrue(TEXT("S moves backward"), HasMapping(ForwardAxis, EKeys::S, -1.0f));
	TestTrue(TEXT("D moves right"), HasMapping(RightAxis, EKeys::D, 1.0f));
	TestTrue(TEXT("A moves left"), HasMapping(RightAxis, EKeys::A, -1.0f));
	TestTrue(TEXT("Gamepad stick moves forward"), HasMapping(ForwardAxis, EKeys::Gamepad_LeftY, 1.0f));
	TestTrue(TEXT("Gamepad stick moves right"), HasMapping(RightAxis, EKeys::Gamepad_LeftX, 1.0f));
	Input->AxisBindings[0].AxisDelegate.Execute(1.0f);
	TestTrue(TEXT("Forward axis supplies forward movement"),
		Character->ConsumeMovementInputVector().Equals(Character->GetActorForwardVector()));
	Input->AxisBindings[0].AxisDelegate.Execute(1.0f);
	Input->AxisBindings[0].AxisDelegate.Execute(-1.0f);
	TestTrue(TEXT("Opposing movement cancels"), Character->ConsumeMovementInputVector().IsNearlyZero());
	const FInputDeviceId Keyboard = FInputDeviceId::CreateFromInternalId(0);
	const TArray<UInputComponent*> InputStack{ Input };
	Controller->PlayerInput->InputKey(FInputKeyParams(EKeys::W, IE_Pressed, 1.0, false, Keyboard));
	Controller->PlayerInput->ProcessInputStack(InputStack, 1.0f / 60.0f, false);
	TestTrue(TEXT("W input reaches the movement handler"),
		Character->ConsumeMovementInputVector().Equals(Character->GetActorForwardVector()));
	Controller->PlayerInput->InputKey(FInputKeyParams(EKeys::S, IE_Pressed, 1.0, false, Keyboard));
	Controller->PlayerInput->ProcessInputStack(InputStack, 1.0f / 60.0f, false);
	TestTrue(TEXT("W and S cancel through the input stack"), Character->ConsumeMovementInputVector().IsNearlyZero());
	Controller->PlayerInput->InputKey(FInputKeyParams(EKeys::W, IE_Released, 0.0, false, Keyboard));
	Controller->PlayerInput->InputKey(FInputKeyParams(EKeys::S, IE_Released, 0.0, false, Keyboard));
	Controller->PlayerInput->ProcessInputStack(InputStack, 1.0f / 60.0f, false);
	Character->ConsumeMovementInputVector();
	TestTrue(TEXT("Mouse X is a float-axis binding"), Input->AxisKeyBindings[0].AxisKey == EKeys::MouseX);
	TestTrue(TEXT("Mouse Y is a float-axis binding"), Input->AxisKeyBindings[1].AxisKey == EKeys::MouseY);
	TestTrue(TEXT("Gamepad X is a float-axis binding"), Input->AxisKeyBindings[2].AxisKey == EKeys::Gamepad_RightX);
	TestTrue(TEXT("Gamepad Y is a float-axis binding"), Input->AxisKeyBindings[3].AxisKey == EKeys::Gamepad_RightY);
	TestTrue(TEXT("Interact is bound on press"), Input->KeyBindings[0].Chord.Key == EKeys::E && Input->KeyBindings[0].KeyEvent == IE_Pressed);
	TestTrue(TEXT("Fire is bound on press"), Input->KeyBindings[1].Chord.Key == EKeys::LeftMouseButton && Input->KeyBindings[1].KeyEvent == IE_Pressed);
	TestTrue(TEXT("Reload is bound on press"), Input->KeyBindings[2].Chord.Key == EKeys::R && Input->KeyBindings[2].KeyEvent == IE_Pressed);
	TestTrue(TEXT("Gamepad west interacts on press"), Input->KeyBindings[3].Chord.Key == EKeys::Gamepad_FaceButton_Left && Input->KeyBindings[3].KeyEvent == IE_Pressed);

	Character->SetupPlayerInputComponent(Input);
	TestEqual(TEXT("Repeated setup does not duplicate movement"), Input->AxisBindings.Num(), 2);
	TestEqual(TEXT("Repeated setup does not duplicate look axes"), Input->AxisKeyBindings.Num(), LookBindingCount);
	TestEqual(TEXT("Repeated setup does not duplicate actions"), Input->KeyBindings.Num(), ActionBindingCount);
	Controller->UnPossess();
	TestTrue(TEXT("Unpossession removes forward mappings"), Controller->PlayerInput->GetKeysForAxis(ForwardAxis).IsEmpty());
	TestTrue(TEXT("Unpossession removes right mappings"), Controller->PlayerInput->GetKeysForAxis(RightAxis).IsEmpty());
	TestEqual(TEXT("Unpossession preserves unrelated mappings"), Controller->PlayerInput->GetKeysForAxis(UnrelatedAxis).Num(), 1);
	Controller->Possess(Character);
	Character->SetupPlayerInputComponent(Input);
	TestTrue(TEXT("Re-possession restores native mappings"), HasMapping(ForwardAxis, EKeys::W, 1.0f));
	TestEqual(TEXT("Re-possession does not duplicate bindings on the same component"), Input->AxisBindings.Num(), 2);
	UEnhancedInputComponent* EnhancedInput = NewObject<UEnhancedInputComponent>(Character);
	Character->SetupPlayerInputComponent(EnhancedInput);
	TestEqual(TEXT("Native defaults also bind on an enhanced component"), EnhancedInput->AxisBindings.Num(), 2);
	TestEqual(TEXT("Enhanced component receives the native actions"), EnhancedInput->KeyBindings.Num(), ActionBindingCount);
	Character->SetupPlayerInputComponent(EnhancedInput);
	TestEqual(TEXT("Enhanced component defaults are not duplicated"), EnhancedInput->KeyBindings.Num(), ActionBindingCount);
	Character->Destroy();
	TestTrue(TEXT("EndPlay removes native mappings"), Controller->PlayerInput->GetKeysForAxis(ForwardAxis).IsEmpty());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaInputConfigPrecedenceAutomationTest,
	"Proxima.Player.Input.ConfigPrecedence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInputConfigPrecedenceAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaInputPrecedenceTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	FObjectPropertyBase* ConfigProperty = FindFProperty<FObjectPropertyBase>(AProximaCharacter::StaticClass(), TEXT("InputConfig"));
	if (!TestNotNull(TEXT("Character spawned"), Character) || !TestNotNull(TEXT("Input config property exists"), ConfigProperty))
	{
		World->DestroyWorld(false);
		return false;
	}
	UInputComponent* MissingPlayerInput = NewObject<UInputComponent>(Character);
	AddExpectedError(TEXT("requires a local player input object to install native defaults"), EAutomationExpectedErrorFlags::Contains, 1);
	Character->SetupPlayerInputComponent(MissingPlayerInput);
	TestEqual(TEXT("Missing local player input leaves native actions unbound"), MissingPlayerInput->KeyBindings.Num(), 0);
	UProximaInputConfig* Config = NewObject<UProximaInputConfig>(Character);
	ConfigProperty->SetObjectPropertyValue_InContainer(Character, Config);
	UEnhancedInputComponent* Input = NewObject<UEnhancedInputComponent>(Character);
	AddExpectedError(TEXT("requires an input config and mapping context"), EAutomationExpectedErrorFlags::Contains, 1);
	Character->SetupPlayerInputComponent(Input);
	TestEqual(TEXT("Incomplete explicit config does not install native axes"), Input->AxisBindings.Num(), 0);
	TestEqual(TEXT("Incomplete explicit config does not install native actions"), Input->KeyBindings.Num(), 0);

	Config->MappingContext = NewObject<UInputMappingContext>(Config);
	Config->MoveAction = NewObject<UInputAction>(Config);
	Config->MoveAction->ValueType = EInputActionValueType::Axis2D;
	Config->LookAction = NewObject<UInputAction>(Config);
	Config->LookAction->ValueType = EInputActionValueType::Axis2D;
	Config->InteractAction = NewObject<UInputAction>(Config);
	Config->FireAction = NewObject<UInputAction>(Config);
	Config->ReloadAction = NewObject<UInputAction>(Config);
	Config->InteractAction->ValueType = EInputActionValueType::Boolean;
	Config->FireAction->ValueType = EInputActionValueType::Boolean;
	Config->ReloadAction->ValueType = EInputActionValueType::Boolean;
	Character->SetupPlayerInputComponent(Input);
	TestEqual(TEXT("Explicit config binds its five actions"), Input->GetActionEventBindings().Num(), 5);
	TestEqual(TEXT("Explicit config has no native axes"), Input->AxisBindings.Num(), 0);
	TestEqual(TEXT("Explicit config has no native actions"), Input->KeyBindings.Num(), 0);
	Character->SetupPlayerInputComponent(Input);
	TestEqual(TEXT("Repeated setup does not duplicate enhanced bindings"), Input->GetActionEventBindings().Num(), 5);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaNativeInputClientRestartTest,
	"Proxima.Player.Input.ClientRestartRestoresMappings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNativeInputClientRestartTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaInputClientRestartTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("World created"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	if (!TestNotNull(TEXT("Controller created"), Controller) || !TestNotNull(TEXT("Character created"), Character))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Player = NewObject<ULocalPlayer>(GEngine);
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
	Controller->Possess(Character);
	Character->PawnClientRestart();
	UInputComponent* Input = Character->FindComponentByClass<UInputComponent>();
	FObjectPropertyBase* ControllerProperty = FindFProperty<FObjectPropertyBase>(APawn::StaticClass(), TEXT("Controller"));
	UFunction* OnRepController = Character->FindFunction(TEXT("OnRep_Controller"));
	if (!TestNotNull(TEXT("Input component retained"), Input) ||
		!TestNotNull(TEXT("Replicated controller property exists"), ControllerProperty) ||
		!TestNotNull(TEXT("Controller replication callback exists"), OnRepController) ||
		!TestEqual(TEXT("Native axes installed"), Input->AxisBindings.Num(), 2))
	{
		World->DestroyWorld(false);
		return false;
	}
	const FName ForwardAxis = Input->AxisBindings[0].AxisName;
	TestEqual(TEXT("Native forward keys initially mapped"), Controller->PlayerInput->GetKeysForAxis(ForwardAxis).Num(), 3);
	ControllerProperty->SetObjectPropertyValue_InContainer(Character, nullptr);
	Character->ProcessEvent(OnRepController, nullptr);
	TestTrue(TEXT("Controller loss removes native keys"), Controller->PlayerInput->GetKeysForAxis(ForwardAxis).IsEmpty());
	ControllerProperty->SetObjectPropertyValue_InContainer(Character, Controller);
	Character->PawnClientRestart();
	TestTrue(TEXT("Client restart retains the same input component"), Character->FindComponentByClass<UInputComponent>() == Input);
	TestEqual(TEXT("Client restart restores forward keys without setup"), Controller->PlayerInput->GetKeysForAxis(ForwardAxis).Num(), 3);
	TestEqual(TEXT("Client restart does not duplicate bindings"), Input->AxisBindings.Num(), 2);
	ControllerProperty->SetObjectPropertyValue_InContainer(Character, nullptr);
	Character->ProcessEvent(OnRepController, nullptr);
	ControllerProperty->SetObjectPropertyValue_InContainer(Character, Controller);
	Character->ProcessEvent(OnRepController, nullptr);
	TestEqual(TEXT("Controller replication also restores keys without setup"), Controller->PlayerInput->GetKeysForAxis(ForwardAxis).Num(), 3);
	TestEqual(TEXT("Controller replication does not duplicate bindings"), Input->AxisBindings.Num(), 2);
	World->DestroyWorld(false);
	return true;
}

#endif
