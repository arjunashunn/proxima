#include "ProximaPlaytest/ProximaPlaytestNpc.h"

#include "Camera/PlayerCameraManager.h"
#include "Animation/AnimSequence.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/ConstructorHelpers.h"

AProximaPlaytestNpc::AProximaPlaytestNpc()
{
	PrimaryActorTick.bCanEverTick = true;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	PlaceholderBody = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PlaceholderBody"));
	PlaceholderBody->SetupAttachment(Root);
	PlaceholderBody->SetStaticMesh(Cube.Object);
	PlaceholderBody->SetRelativeLocation(FVector(0.f, 0.f, 55.f));
	PlaceholderBody->SetRelativeScale3D(FVector(0.55f, 0.4f, 1.1f));
	PlaceholderBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PlaceholderHead = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PlaceholderHead"));
	PlaceholderHead->SetupAttachment(Root);
	PlaceholderHead->SetStaticMesh(Sphere.Object);
	PlaceholderHead->SetRelativeLocation(FVector(0.f, 0.f, 138.f));
	PlaceholderHead->SetRelativeScale3D(FVector(0.42f));
	PlaceholderHead->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CharacterVisual = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("CharacterVisual"));
	CharacterVisual->SetupAttachment(Root);
	CharacterVisual->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
	CharacterVisual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	Label->SetupAttachment(Root);
	Label->SetRelativeLocation(FVector(0.f, 0.f, 200.f));
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetWorldSize(38.f);
	Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AProximaPlaytestNpc::BeginPlay()
{
	Super::BeginPlay();
	if (CharacterVisual->GetSkeletalMeshAsset())
	{
		PlaceholderBody->SetVisibility(false);
		PlaceholderHead->SetVisibility(false);
	}
}

void AProximaPlaytestNpc::SetRoute(const TArray<FVector>& InRoute, bool bEnemy)
{
	Route = InRoute;
	NextPoint = Route.Num() > 1 ? 1 : 0;
	Label->SetText(FText::FromString(bEnemy ? TEXT("ENEMY") : TEXT("CIVILIAN")));
	Label->SetTextRenderColor(bEnemy ? FColor::Red : FColor::Cyan);
	const TCHAR* MeshPath = bEnemy
		? TEXT("/Game/PrototypeCharacters/SK_Enemy.SK_Enemy")
		: TEXT("/Game/PrototypeCharacters/SK_Civilian.SK_Civilian");
	const TCHAR* WalkPath = bEnemy
		? TEXT("/Game/PrototypeCharacters/SK_Enemy_Anim.SK_Enemy_Anim")
		: TEXT("/Game/PrototypeCharacters/SK_Civilian_Anim.SK_Civilian_Anim");
	USkeletalMesh* Rig = LoadObject<USkeletalMesh>(nullptr, MeshPath);
	UAnimSequence* Walk = LoadObject<UAnimSequence>(nullptr, WalkPath);
	if (!Rig) UE_LOG(LogTemp, Error, TEXT("Proxima playtest: missing NPC mesh %s"), MeshPath);
	if (!Walk) UE_LOG(LogTemp, Error, TEXT("Proxima playtest: missing NPC animation %s"), WalkPath);
	CharacterVisual->SetSkeletalMesh(Rig);
	CharacterVisual->SetRelativeLocation(FVector::ZeroVector);
	CharacterVisual->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
	PlaceholderBody->SetVisibility(!Rig);
	PlaceholderHead->SetVisibility(!Rig);
	if (Rig && Walk) CharacterVisual->PlayAnimation(Walk, true);
}

void AProximaPlaytestNpc::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Route.Num() >= 2)
	{
		const FVector Offset = Route[NextPoint] - GetActorLocation();
		const float Distance = Offset.Size2D();
		if (Distance <= 140.f * DeltaSeconds)
		{
			SetActorLocation(Route[NextPoint]);
			NextPoint = (NextPoint + 1) % Route.Num();
		}
		else
		{
			const FVector Direction = Offset.GetSafeNormal2D();
			SetActorLocation(GetActorLocation() + Direction * (140.f * DeltaSeconds));
			SetActorRotation(Direction.Rotation());
		}
	}
	if (const APlayerCameraManager* View = UGameplayStatics::GetPlayerCameraManager(this, 0))
	{
		Label->SetWorldRotation((View->GetCameraLocation() - Label->GetComponentLocation()).Rotation());
	}
}
