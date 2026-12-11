#pragma once

#include "CoreMinimal.h"

class ULiberaSpawnableComponent;

// The camera an effect draws for (host world): its EffectCameraOverride, else the first player controller's camera
// manager, else (editor worlds) the active level editing viewport. Projection is the host projection of
// LiberaCameraProjection.h. False when there is no camera; projection is then the default.
bool LiberaReadRenderCamera(const ULiberaSpawnableComponent& owner, FVector& location, FQuat& rotation,
    FVector4d& projection);
