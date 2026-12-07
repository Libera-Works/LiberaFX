#pragma once

#include "ActorFactories/ActorFactory.h"
#include "LiberaEffectActorFactory.generated.h"

UCLASS()
class ULiberaEffectActorFactory : public UActorFactory
{
    GENERATED_BODY()

public:
    ULiberaEffectActorFactory();
    virtual bool CanCreateActorFrom(const FAssetData& assetData, FText& error) override;
    virtual UObject* GetAssetFromActorInstance(AActor* actor) override;

protected:
    virtual void PostSpawnActor(UObject* asset, AActor* actor) override;
};
