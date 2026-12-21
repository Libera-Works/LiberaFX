#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectActor.generated.h"

class ULiberaEffectComponent;

UCLASS()
class LIBERARUNTIMEFORUNREAL_API ALiberaEffectActor : public AActor
{
    GENERATED_BODY()

public:
    ALiberaEffectActor();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<ULiberaEffectComponent> EffectComponent;
};
