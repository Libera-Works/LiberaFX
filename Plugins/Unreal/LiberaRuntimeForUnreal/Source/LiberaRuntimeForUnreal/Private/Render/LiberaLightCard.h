#pragma once

#include "CoreMinimal.h"
#include "LiberaEngineLights.h"
#include "Render/LiberaFakeLights.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <memory>

class ULiberaSpawnableComponent;

// #574 one Light Renderer card of CPU or GPU particles in a world: Core's card, which decides between fake lights, engine lights instead of
// them and none, and what shows them here. Game thread.
struct FLiberaLightCard
{
    std::unique_ptr<liberafx::draw::LightCard> Card;
    TUniquePtr<LiberaFakeLights::FSet> Fake;
    TUniquePtr<FLiberaEngineLights> Engine;

    // What Core has to know of this world. False: the world is not drawn.
    static bool Input(const ULiberaSpawnableComponent& owner, liberafx::draw::LightCardInput& out);
    // After Core's update: the engine lights, and the set for the fake ones, which the caller fills (null: none now).
    LiberaFakeLights::FSet* Show(ULiberaSpawnableComponent& owner);
    void Hide();
};
