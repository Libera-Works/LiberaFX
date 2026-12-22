#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "UObject/SoftObjectPtr.h"
#include "LiberaMadeTexture.generated.h"

class ULiberaSpawnableAsset;

/** #357 (docs/design/material-export.md, section 9): what LIBERA FX knows of a texture asset that an import made for an effect.
    It stays with the asset wherever the user moves it. */
UCLASS(MinimalAPI)
class ULiberaMadeTexture : public UAssetUserData
{
    GENERATED_BODY()

public:
    /** The effect's id and the node's id. */
    UPROPERTY()
    FString Id;

    /** The effect's texture that it was made from (LiberaProcedural::Content). */
    UPROPERTY()
    FString Content;

#if WITH_EDITORONLY_DATA
    /** Hash of the picture as it was written: another hash means that the user edited it. */
    UPROPERTY()
    FString Written;

    /** The effect that made it: only its import writes it. Editor only, so that a cook of the texture does not take the effect. */
    UPROPERTY()
    TSoftObjectPtr<ULiberaSpawnableAsset> Owner;
#endif
};
