#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "LiberaTextureAssets.generated.h"

class ULiberaSpawnableAsset;

/** #357 (docs/design/material-export.md, 9.2): where the textures and materials of an imported effect are. */
UCLASS(Config = Editor, DefaultConfig, meta = (DisplayName = "LIBERA FX Import"))
class ULiberaImportSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    /** Off (the default): an import makes them as assets beside the effect. On: it keeps them inside the effect, without assets.
        It decides about those that have no asset yet: what was made stays linked. An effect can choose for itself. */
    UPROPERTY(Config, EditAnywhere, Category = "Import", meta = (DisplayName = "Keep Textures And Materials Inside The Effect"))
    bool bKeepInside = false;

    virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};

/**
 * #357: the textures of an imported effect as assets beside it. Only a Procedural Texture that does not change can be an asset;
 * the others stay inside. A reimport never makes one twice and never writes over what the user changed: the table in the effect
 * (ULiberaSpawnableAsset::TextureAssets) says which asset is which texture, and the asset itself what it was made from
 * (ULiberaMadeTexture).
 */
namespace LiberaTextureAssets
{
void Startup();
void Shutdown();
/** After an import or a change of the effect's choice: makes what is missing and brings the table up to date. */
void Update(ULiberaSpawnableAsset& effect);
/** How many assets of the effect's textures are gone (and not forgotten). */
LIBERARUNTIMEFORUNREALEDITOR_API int32 CountGone(const ULiberaSpawnableAsset& effect);
/** Makes the missing assets again, or finds them. */
LIBERARUNTIMEFORUNREALEDITOR_API void MakeAgain(ULiberaSpawnableAsset& effect);
/** Leaves the missing assets missing, without a warning at each import. */
LIBERARUNTIMEFORUNREALEDITOR_API void Forget(ULiberaSpawnableAsset& effect);
}
