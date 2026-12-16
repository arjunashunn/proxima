#include "ProximaPlaytest/ProximaPlaytestCharacter.h"

#include "Camera/CameraComponent.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputCoreTypes.h"
#include "UObject/ConstructorHelpers.h"

AProximaPlaytestCharacter::AProximaPlaytestCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	GetCapsuleComponent()->InitCapsuleSize(34.f, 88.f);
	bUseControllerRotationYaw = false;
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->RotationRate = FRotator(0.f, 540.f, 0.f);
	GetCharacterMovement()->MaxWalkSpeed = 450.f;

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(GetRootComponent());
	CameraBoom->TargetArmLength = 400.f;
	CameraBoom->SocketOffset = FVector(0.f, 0.f, 65.f);
	CameraBoom->bUsePawnControlRotation = true;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(CameraBoom);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	PlaceholderBody = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PlaceholderBody"));
	PlaceholderBody->SetupAttachment(GetRootComponent());
	PlaceholderBody->SetStaticMesh(Cube.Object);
	PlaceholderBody->SetRelativeScale3D(FVector(0.55f, 0.4f, 1.1f));
	PlaceholderBody->SetRelativeLocation(FVector(0.f, 0.f, -25.f));
	PlaceholderBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PlaceholderHead = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PlaceholderHead"));
	PlaceholderHead->SetupAttachment(GetRootComponent());
	PlaceholderHead->SetStaticMesh(Sphere.Object);
	PlaceholderHead->SetRelativeScale3D(FVector(0.42f));
	PlaceholderHead->SetRelativeLocation(FVector(0.f, 0.f, 50.f));
	PlaceholderHead->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AProximaPlaytestCharacter::BeginPlay()
{
	Super::BeginPlay();
	const TCHAR* MeshPath = TEXT("/Game/PrototypeCharacters/SK_Player.SK_Player");
	const TCHAR* WalkPath = TEXT("/Game/PrototypeCharacters/SK_Player_Anim.SK_Player_Anim");
	USkeletalMesh* Rig = LoadObject<USkeletalMesh>(nullptr, MeshPath);
	UAnimSequence* Walk = LoadObject<UAnimSequence>(nullptr, WalkPath);
	if (!Rig) UE_LOG(LogTemp, Error, TEXT("Proxima playtest: missing player mesh %s"), MeshPath);
	if (!Walk) UE_LOG(LogTemp, Error, TEXT("Proxima playtest: missing player animation %s"), WalkPath);
	GetMesh()->SetSkeletalMesh(Rig);
	GetMesh()->SetRelativeLocation(FVector(0.f, 0.f, -GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight()));
	GetMesh()->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
	if (Rig)
	{
		PlaceholderBody->SetVisibility(false);
		PlaceholderHead->SetVisibility(false);
		if (Walk)
		{
			GetMesh()->PlayAnimation(Walk, true);
			GetMesh()->bPauseAnims = true;
		}
	}
}

void AProximaPlaytestCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	GetMesh()->bPauseAnims = GetVelocity().SizeSquared2D() < 1.f || GetCharacterMovement()->IsFalling();
	const APlayerController* PC = Cast<APlayerController>(Controller);
	if (!PC) return;

	const FRotator Yaw(0.f, PC->GetControlRotation().Yaw, 0.f);
	const float Forward = (PC->IsInputKeyDown(EKeys::W) ? 1.f : 0.f) - (PC->IsInputKeyDown(EKeys::S) ? 1.f : 0.f);
	const float Right = (PC->IsInputKeyDown(EKeys::D) ? 1.f : 0.f) - (PC->IsInputKeyDown(EKeys::A) ? 1.f : 0.f);
	AddMovementInput(FRotationMatrix(Yaw).GetUnitAxis(EAxis::X), Forward);
	AddMovementInput(FRotationMatrix(Yaw).GetUnitAxis(EAxis::Y), Right);
}

void AProximaPlaytestCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	PlayerInputComponent->BindAxisKey(EKeys::MouseX, this, &AProximaPlaytestCharacter::LookYaw);
	PlayerInputComponent->BindAxisKey(EKeys::MouseY, this, &AProximaPlaytestCharacter::LookPitch);
	PlayerInputComponent->BindKey(EKeys::SpaceBar, IE_Pressed, this, &AProximaPlaytestCharacter::StartJump);
	PlayerInputComponent->BindKey(EKeys::SpaceBar, IE_Released, this, &AProximaPlaytestCharacter::EndJump);
}

void AProximaPlaytestCharacter::LookYaw(float Value) { AddControllerYawInput(Value); }
void AProximaPlaytestCharacter::LookPitch(float Value) { AddControllerPitchInput(-Value); }
void AProximaPlaytestCharacter::StartJump() { Jump(); }
void AProximaPlaytestCharacter::EndJump() { StopJumping(); }
