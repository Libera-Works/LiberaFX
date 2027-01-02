#pragma once

#include "CoreMinimal.h"

class FLiberaEffectPlay;

// The camera an effect's scope evaluates its view-dependent parts for (host world; #128 per-view drawing). For the
// Game view: the EffectCameraOverride, else the first player controller's camera manager, else (editor worlds) the
// active level editing viewport. For another view V: the camera the effect maps to V (SetCameraView), else a camera or
// scene capture of an actor whose Libera Render Views component lists V, else the Game camera. Projection is the host projection of LiberaCameraProjection.h. False when there is no camera; projection is
// then the default.
bool LiberaReadRenderCamera(const FLiberaEffectPlay& owner, FVector& location, FQuat& rotation,
    FVector4d& projection, FName view = FName(TEXT("Game")));
// The camera of a view besides Game alone: mapped to it, else tagged with it. Null: there is none, and nothing is written.
LIBERARUNTIMEFORUNREAL_API const class USceneComponent* LiberaReadViewCamera(const FLiberaEffectPlay& owner, FName view, FVector& location, FQuat& rotation,
    FVector4d& projection);
