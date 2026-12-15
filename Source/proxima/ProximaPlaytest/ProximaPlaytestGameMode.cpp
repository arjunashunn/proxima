#include "ProximaPlaytest/ProximaPlaytestGameMode.h"

#include "ProximaPlaytest/ProximaPlaytestCharacter.h"
#include "ProximaPlaytest/ProximaPlaytestNpc.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerStart.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
void AddBlock(UWorld* World, UStaticMesh* Cube, const FVector& Position, const FVector& Scale)
{
	AActor* Block = World->SpawnActor<AActor>();
	if (!Block)
	{
		UE_LOG(LogTemp, Error, TEXT("Proxima playtest: failed to spawn block at %s."), *Position.ToString());
		return;
	}
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Block);
	Block->AddInstanceComponent(Mesh);
	Block->SetRootComponent(Mesh);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetStaticMesh(Cube);
	Mesh->SetCollisionProfileName(TEXT("BlockAll"));
	Mesh->RegisterComponent();
	Block->SetActorLocation(Position);
	Block->SetActorScale3D(Scale);
}

void AddWalker(UWorld* World, TSubclassOf<AProximaPlaytestNpc> Class, const FVector& Center, bool bEnemy)
{
	const TArray<FVector> Route = {
		Center + FVector(-250.f, -250.f, 0.f),
		Center + FVector(250.f, -250.f, 0.f),
		Center + FVector(250.f, 250.f, 0.f),
		Center + FVector(-250.f, 250.f, 0.f)
	};
	if (AProximaPlaytestNpc* Npc = World->SpawnActor<AProximaPlaytestNpc>(Class, Route[0], FRotator::ZeroRotator))
	{
		Npc->SetRoute(Route, bEnemy);
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("Proxima playtest: failed to spawn walker at %s."), *Route[0].ToString());
	}
}
}

AProximaPlaytestGameMode::AProximaPlaytestGameMode()
{
	DefaultPawnClass = AProximaPlaytestCharacter::StaticClass();
	CivilianClass = AProximaPlaytestNpc::StaticClass();
	EnemyClass = AProximaPlaytestNpc::StaticClass();
}

void AProximaPlaytestGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	UWorld* World = GetWorld();
	const bool bAllowed =
#if !UE_BUILD_DEVELOPMENT
		false;
#else
		World && World->WorldType == EWorldType::Game &&
		World->GetOutermost()->GetName() == TEXT("/Engine/Maps/Entry") &&
		GetNetMode() == NM_Standalone && !IsRunningDedicatedServer() &&
		!UGameplayStatics::HasOption(Options, TEXT("listen")) &&
		FParse::Param(FCommandLine::Get(), TEXT("ProximaPlaytest"));
#endif
	if (!bAllowed)
	{
		ErrorMessage = TEXT("Proxima playtest requires a Development standalone Entry map and -ProximaPlaytest.");
		UE_LOG(LogTemp, Error, TEXT("%s"), *ErrorMessage);
		DefaultPawnClass = nullptr;
		bStartPlayersAsSpectators = true;
		return;
	}

	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube)
	{
		ErrorMessage = TEXT("Proxima playtest: engine cube mesh is unavailable.");
		UE_LOG(LogTemp, Error, TEXT("%s"), *ErrorMessage);
		DefaultPawnClass = nullptr;
		bStartPlayersAsSpectators = true;
		return;
	}
	AddBlock(World, Cube, FVector(0.f, 0.f, -50.f), FVector(40.f, 40.f, 1.f));
	AddBlock(World, Cube, FVector(0.f, -2000.f, 150.f), FVector(40.f, 0.5f, 3.f));
	AddBlock(World, Cube, FVector(0.f, 2000.f, 150.f), FVector(40.f, 0.5f, 3.f));
	AddBlock(World, Cube, FVector(-2000.f, 0.f, 150.f), FVector(0.5f, 40.f, 3.f));
	AddBlock(World, Cube, FVector(2000.f, 0.f, 150.f), FVector(0.5f, 40.f, 3.f));
	AddBlock(World, Cube, FVector(200.f, 0.f, 100.f), FVector(2.f, 2.f, 2.f));
	AddBlock(World, Cube, FVector(1400.f, -1000.f, 150.f), FVector(2.f, 4.f, 3.f));
	AddBlock(World, Cube, FVector(1400.f, 1000.f, 100.f), FVector(4.f, 2.f, 2.f));
	AddBlock(World, Cube, FVector(-1000.f, 1400.f, 75.f), FVector(5.f, 2.f, 1.5f));

	if (!World->SpawnActor<APlayerStart>(APlayerStart::StaticClass(), FVector(-1200.f, 0.f, 100.f), FRotator::ZeroRotator))
	{
		UE_LOG(LogTemp, Error, TEXT("Proxima playtest: failed to spawn the player start."));
	}
	if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>())
	{
		Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
		CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent())->SetForwardShadingPriority(1);
		Sun->SetActorRotation(FRotator(-50.f, -35.f, 0.f));
		Sun->GetLightComponent()->SetIntensity(5.f);
	}
	if (ADirectionalLight* Fill = World->SpawnActor<ADirectionalLight>())
	{
		Fill->GetLightComponent()->SetMobility(EComponentMobility::Movable);
		Fill->SetActorRotation(FRotator(-35.f, 145.f, 0.f));
		Fill->GetLightComponent()->SetIntensity(1.f);
		Fill->GetLightComponent()->SetCastShadows(false);
	}
	if (ASkyLight* Sky = World->SpawnActor<ASkyLight>())
	{
		Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
		Sky->GetLightComponent()->SetIntensity(1.f);
		Sky->GetLightComponent()->RecaptureSky();
	}

	AddWalker(World, CivilianClass, FVector(-300.f, -650.f, 0.f), false);
	AddWalker(World, CivilianClass, FVector(650.f, -650.f, 0.f), false);
	AddWalker(World, EnemyClass, FVector(-300.f, 650.f, 0.f), true);
	AddWalker(World, EnemyClass, FVector(650.f, 650.f, 0.f), true);
}
