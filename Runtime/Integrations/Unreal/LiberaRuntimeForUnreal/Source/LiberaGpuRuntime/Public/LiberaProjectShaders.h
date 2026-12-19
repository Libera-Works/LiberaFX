// #300 (docs/design/shared-materials.md, section 5): the project's own shader files, <Project>/LiberaFx/Shaders/<owner>.ush
// (written by LiberaFxConverter parameters), included as /LiberaProject/<owner>.ush.
#pragma once

#include "CoreMinimal.h"

/// The folder on disk (it may not exist).
LIBERAGPURUNTIME_API FString LiberaProjectShaderDirectory();

/// Maps /LiberaProject to the folder once it exists (the engine asserts on a missing one). Called at start-up and when the
/// material parameter list finds a file, so a folder made while the editor runs is used too. Game thread, else does nothing.
/// Returns whether the mapping is there.
LIBERAGPURUNTIME_API bool LiberaMapProjectShaders();
