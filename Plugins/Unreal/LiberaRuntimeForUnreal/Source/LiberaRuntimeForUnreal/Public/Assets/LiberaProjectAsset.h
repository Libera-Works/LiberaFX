#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LiberaProjectAsset.generated.h"

class UAssetImportData;

/**
 * #589 (docs/design/slot-list-binary.md): what a game needs of the LIBERA editor's project.lfxsettings, converted when the file is
 * imported: the render target slots and the globals (Global Game I/O). A game reads no JSON for them. Name it in Project Settings > Plugins > Libera Render Targets > Project Asset; the plugin
 * cooks it and loads it when the game starts. After a change in the LIBERA editor, reimport it.
 */
UCLASS(BlueprintType)
class LIBERARUNTIMEFORUNREAL_API ULiberaProjectAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    /** The render target slots as a block of Core (ReadLiberaRenderTargetSlots). */
    TConstArrayView<uint8> GetRenderTargetSlots() const { return RenderTargetSlots; }
    void SetRenderTargetSlots(TArray<uint8> Block) { RenderTargetSlots = MoveTemp(Block); }
    /** The globals as a block of Core (ULiberaGlobals::SetList). None: the asset was imported before it held them. */
    TConstArrayView<uint8> GetGlobals() const { return Globals; }
    void SetGlobals(TArray<uint8> Block) { Globals = MoveTemp(Block); }

#if WITH_EDITORONLY_DATA
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Import Settings")
    TObjectPtr<UAssetImportData> AssetImportData;
#endif

private:
    // One block for each kind of data, with its own version (§7.2 of the design).
    UPROPERTY()
    TArray<uint8> RenderTargetSlots;
    UPROPERTY()
    TArray<uint8> Globals;
};
