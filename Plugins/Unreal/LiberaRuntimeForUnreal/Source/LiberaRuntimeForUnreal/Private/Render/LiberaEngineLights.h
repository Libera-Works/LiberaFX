#pragma once

// #150 the engine lights of one CPU Light Renderer in one scope instance (docs/design/light-renderer.md section 5): one primitive without
// a picture, whose proxy hands the renderer a list of simple lights: no shadows, no component per light, no part in baked light. The
// renderer asks only the primitives that a view sees, so its bounds hold the whole reach of all lights.

#include "CoreMinimal.h"
#include "SceneTypes.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "RenderCommandFence.h"
#include "UObject/StrongObjectPtr.h"
#include "Render/LiberaReturnedLists.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <vector>

class FLiberaEngineLightsProxy;
struct FLiberaEngineLightList;
class FSceneInterface;
class ULiberaSpawnableComponent;

class FLiberaEngineLights final
{
public:
    explicit FLiberaEngineLights(ULiberaSpawnableComponent& owner);
    ~FLiberaEngineLights();
    FLiberaEngineLights(const FLiberaEngineLights&) = delete;
    FLiberaEngineLights& operator=(const FLiberaEngineLights&) = delete;

    /** Game thread. An empty list: no lights, and the renderer is not asked for any. */
    void Show(const std::vector<liberafx::draw::Light>& lights);
    /** Out of the scene, for good. The destructor waits until the scene is done with it, so whoever ends several calls this for all of them first. */
    void Remove();
    int32 Num() const { return Count; }

private:
    bool Create(const FBox& bounds);

    TWeakObjectPtr<ULiberaSpawnableComponent> Owner;
    TStrongObjectPtr<UObject> OwnerObject;
    FPrimitiveSceneDesc SceneDesc;
    FPrimitiveSceneInfoData SceneData;
    FCustomPrimitiveData CustomPrimitiveData;
    FSceneInterface* Scene = nullptr;
    FLiberaEngineLightsProxy* Proxy = nullptr; // the scene's
    FRenderCommandFence RemovalFence;
    bool bRemoved = false;
    int32 Count = 0;
    TSharedRef<TLiberaReturnedLists<FLiberaEngineLightList>, ESPMode::ThreadSafe> Lists;
};
