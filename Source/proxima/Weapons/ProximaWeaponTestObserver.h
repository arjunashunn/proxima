#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ProximaWeaponTestObserver.generated.h"

UCLASS(Transient, NotBlueprintable)
class UProximaWeaponTestObserver : public UObject
{
    GENERATED_BODY()

public:
    FGuid LastRequest;
    FName LastResult;

    UFUNCTION()
    void HandleActionResolved(FGuid RequestId, FName Result)
    {
        LastRequest = RequestId;
        LastResult = Result;
    }
};
