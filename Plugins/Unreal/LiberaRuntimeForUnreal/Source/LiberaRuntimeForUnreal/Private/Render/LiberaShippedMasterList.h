#pragma once

#include "UObject/Object.h"
#include "LiberaShippedMasterList.generated.h"

class UMaterialInterface;

// The default object of this class holds the shipped masters, which takes them into a cooked game. LiberaUncooked adds those that it makes.
UCLASS(MinimalAPI)
class ULiberaShippedMasterList : public UObject
{
    GENERATED_BODY()

public:
    ULiberaShippedMasterList();

    UPROPERTY()
    TArray<TObjectPtr<UMaterialInterface>> Masters;
};
