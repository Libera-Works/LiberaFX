#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"

class UMaterialInterface;
class ULiberaSpawnableAsset;

// #391 (docs/design/target-renderers.md §6 and §14): what an imported effect needs and a renderer of the project does not have.
namespace LiberaRendererCheck
{
struct FSettings
{
    bool Forward = false;        // the project draws with Forward Shading
    bool DBuffer = true;         // DBuffer Decals: the only decals that Forward Shading draws
    bool MobileDeferred = false; // the mobile renderer has a GBuffer
    static FSettings OfProject();
};

// The scene textures of the GBuffer that the material reads through Scene Texture nodes, its functions' ones too, by the names that
// Unreal shows. Shader code in a Custom node is not looked into.
LIBERARUNTIMEFORUNREALEDITOR_API TArray<FString> GBufferTextures(const UMaterialInterface& material);
// One sentence for each problem. The renderers are the project's own and those that the effect was checked for in the editor.
LIBERARUNTIMEFORUNREALEDITOR_API TArray<FString> Problems(TConstArrayView<uint8> package, const FSettings& settings);
// Problems of the project as warnings, after an import.
void Report(const ULiberaSpawnableAsset& asset);
}
