#include "LiberaEffectActor.h"

#include "LiberaEffectComponent.h"
#include "Components/SceneComponent.h"

ALiberaEffectActor::ALiberaEffectActor()
{
    PrimaryActorTick.bCanEverTick = false;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    EffectComponent = CreateDefaultSubobject<ULiberaEffectComponent>(TEXT("LiberaEffect"));
    // #209: the effect sits on the actor's root (its own transform is the owner).
    EffectComponent->SetupAttachment(RootComponent);
}
