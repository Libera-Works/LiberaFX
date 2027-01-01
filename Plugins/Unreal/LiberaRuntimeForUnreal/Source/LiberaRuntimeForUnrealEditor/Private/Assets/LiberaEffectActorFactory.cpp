#include "LiberaEffectActorFactory.h"

#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "AssetRegistry/AssetData.h"

ULiberaEffectActorFactory::ULiberaEffectActorFactory()
{
    DisplayName = NSLOCTEXT("LiberaRuntimeForUnreal", "EffectActor", "Libera Effect");
    NewActorClass = ALiberaEffectActor::StaticClass();
    bShowInEditorQuickMenu = false;
    bUseSurfaceOrientation = false;
}

bool ULiberaEffectActorFactory::CanCreateActorFrom(const FAssetData& assetData, FText& error)
{
    if (assetData.IsValid() && assetData.IsInstanceOf(ULiberaSpawnableAsset::StaticClass())) return true;
    error = NSLOCTEXT("LiberaRuntimeForUnreal", "InvalidEffectActorAsset",
        "Select a LIBERA FX .lfxp package.");
    return false;
}

void ULiberaEffectActorFactory::PostSpawnActor(UObject* asset, AActor* actor)
{
    Super::PostSpawnActor(asset, actor);
    auto effectActor = CastChecked<ALiberaEffectActor>(actor);
    auto component = effectActor->EffectComponent;
    component->Modify();
    component->Package = Cast<ULiberaSpawnableAsset>(asset);
    if (actor->HasActorBegunPlay() && component->bAutoPlay) component->Play();
}

UObject* ULiberaEffectActorFactory::GetAssetFromActorInstance(AActor* actor)
{
    auto effectActor = Cast<ALiberaEffectActor>(actor);
    if (!effectActor || !effectActor->EffectComponent) return nullptr;
    return effectActor->EffectComponent->Package.Get();
}
