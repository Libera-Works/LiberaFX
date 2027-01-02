#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LiberaRuntimeTypes.h"
#include <array>
#include <cstdint>
#include "LiberaLibraryAsset.generated.h"

class UAssetImportData;

/**
 * #215/#244 (docs/design/shared-libraries.md §5.3): a soft Point Set library (an imported .lfxpts file: one Point Set
 * Output of a library). An effect that reads a library softly has one slot per such output; its spawnable asset binds a
 * library asset to each slot in SoftLibraries (an imported .lfxbundle binds them itself). Any library with the slot's
 * output name and point kind fits, so a studio can swap in another shape. The component loads the bound assets with the
 * streamable manager and plays once they are loaded. While loaded, the asset registers its content with LIBERA FX
 * (unregistered when it is destroyed).
 */
UCLASS(BlueprintType)
class LIBERARUNTIMEFORUNREAL_API ULiberaLibraryAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    static constexpr int32 MaximumLibraryBytes = 64 * 1024 * 1024 + 2048;

    /** Validates and stores a .lfxpts file, and registers it in place of the previous content. */
    ELiberaRuntimeResult SetLibraryBytes(TConstArrayView<uint8> bytes);
    static ELiberaRuntimeResult ValidateLibraryBuffer(TConstArrayView<uint8> bytes);
    TConstArrayView<uint8> GetLibraryBytes() const { return LibraryBytes; }
    /** The library asset id (the effect's dependency table names it). */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "LIBERA FX Library")
    FGuid LibraryId;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "LIBERA FX Library")
    FString LibraryName;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "LIBERA FX Library")
    int64 LibraryRevision = 0;
    /** The Point Set Output the file holds; a slot of the same output name (and point kind) accepts it. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "LIBERA FX Library")
    FString LibraryOutput;
    /** 1: points (a model, mesh or frozen set), 2: a curve. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "LIBERA FX Library")
    uint8 PointKind = 0;
    bool IsRegistered() const { return bRegistered; }
    const std::array<std::uint8_t, 16>& ContentKey() const { return Key; } // while it is registered

    virtual void PostLoad() override;
    virtual void BeginDestroy() override;
#if WITH_EDITOR
    virtual void GetAssetRegistryTags(FAssetRegistryTagsContext context) const override;
#endif

#if WITH_EDITORONLY_DATA
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Import Settings")
    TObjectPtr<UAssetImportData> AssetImportData;
#endif

private:
    void Register();
    void Unregister();
    UPROPERTY()
    TArray<uint8> LibraryBytes;
    std::array<std::uint8_t, 16> Key{};
    bool bRegistered = false;
};
