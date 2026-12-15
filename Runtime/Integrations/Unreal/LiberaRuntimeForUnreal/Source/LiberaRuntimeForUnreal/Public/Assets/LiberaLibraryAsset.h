#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LiberaRuntimeTypes.h"
#include <array>
#include <cstdint>
#include "LiberaLibraryAsset.generated.h"

class UAssetImportData;

/**
 * #215 (docs/design/shared-libraries.md §5.3): a soft Point Set library (an imported .lfxlib file). Effects that read it
 * softly name it in their spawnable asset's SoftLibraries; the component loads it with the streamable manager and plays
 * once it is loaded. While loaded, the asset registers its content with LIBERA FX (unregistered when it is destroyed).
 */
UCLASS(BlueprintType)
class LIBERARUNTIMEFORUNREAL_API ULiberaLibraryAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    static constexpr int32 MaximumLibraryBytes = 64 * 1024 * 1024 + 2048;

    /** Validates and stores a .lfxlib file, and registers it in place of the previous content. */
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
    bool IsRegistered() const { return bRegistered; }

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
