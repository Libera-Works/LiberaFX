#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/SoftObjectPath.h"
#include <memory>
#include <unordered_set>
#include <vector>
#include "LiberaSpawnableAsset.generated.h"

namespace liberafx { struct CoordinateBasis; }
namespace liberafx::host { class EffectPlan; class PreparedPools; }

class UAssetImportData;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UTexture2D;
class ULiberaLibraryAsset;
namespace liberafx { struct SpawnablePackage; }

UENUM()
enum class ELiberaPackageResourceKind : uint8 { Model, Texture, Material };

// Identity is the exact key emitted into this package's engine delivery, not
// a portable Libera resource ID. Kind is part of the key.
USTRUCT()
struct FLiberaPackageResourceOverride
{
    GENERATED_BODY()

    UPROPERTY()
    FString Identity;

    UPROPERTY()
    ELiberaPackageResourceKind Kind = ELiberaPackageResourceKind::Model;

    UPROPERTY()
    TObjectPtr<UObject> Asset;
};

/** #357: where the textures and materials of an effect are. */
UENUM()
enum class ELiberaAssetPlace : uint8
{
    AsProject UMETA(DisplayName = "As the project"),
    BesideEffect UMETA(DisplayName = "Beside the effect"),
    InsideEffect UMETA(DisplayName = "Inside the effect")
};

/** #357: which asset shows a Procedural Texture of the effect that does not change (LiberaTextureAssets, in the editor module). */
USTRUCT()
struct FLiberaTextureRow
{
    GENERATED_BODY()

    /** The effect's id and the node's id. */
    UPROPERTY(VisibleAnywhere, Category = "Import Settings")
    FString Id;

    /** The texture's node: 32 lower-case hex digits. */
    UPROPERTY()
    FString NodeId;

    /** The asset that an import made. Null: it is gone. */
    UPROPERTY(VisibleAnywhere, Category = "Import Settings")
    TObjectPtr<UTexture2D> Asset;

    /** Your own texture in its place. It wins over everything, and no import touches it. */
    UPROPERTY(EditAnywhere, Category = "Import Settings")
    TObjectPtr<UTexture2D> Replacement;

    /** The user edited Asset: it stays when the effect's texture is another. */
    UPROPERTY()
    bool bUserPicture = false;

    /** The asset is gone and the user does not want to hear of it. */
    UPROPERTY()
    bool bForgotten = false;
};

UCLASS(BlueprintType)
class LIBERARUNTIMEFORUNREAL_API ULiberaSpawnableAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintPure, Category = "Libera Runtime")
    ELiberaRuntimeResult ValidatePackage() const;

    ELiberaRuntimeResult SetPackageBytes(TConstArrayView<uint8> bytes);
    // #192: true the first time for this text, until the package is another one: the log has a fault of the effect once, not once
    // for each component that plays it. Game thread.
    bool TellOnce(const FString& text);
    static ELiberaRuntimeResult ValidatePackageBuffer(TConstArrayView<uint8> bytes);
    TConstArrayView<uint8> GetPackageBytes() const { return PackageBytes; }
    TConstArrayView<FLiberaPackageResourceOverride> GetResourceOverrides() const { return ResourceOverrides; }
    UObject* FindResourceOverride(const FString& identity, ELiberaPackageResourceKind kind) const;
    /** #217: an override of any kind replaces the engine asset named identity. */
    bool HasResourceOverride(const FString& identity) const;

    /** The project's asset that the package names by this path: the import keeps it, so the cook takes it along and it may move. Null: none. */
    UObject* FindNamedResource(const FString& identity) const;

    /** #217 (dependency-graph.md §7): checks the hard dependencies of the package's dependency table without loading
        anything: every engine resource it names must exist in this project (or be replaced by a resource override),
        and a resource the package names only by its display name has no Unreal asset (the effect was not exported
        for Unreal). Embedded effects are inside the package. Fills Problems with one line each; returns their count.
        The same lines are logged as warnings when the asset loads or gets new bytes. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    int32 CheckDependencies(TArray<FString>& Problems) const;
    virtual void PostLoad() override;
#if WITH_EDITOR
    virtual void PreEditChange(FProperty* propertyAboutToChange) override;
    virtual void PreEditUndo() override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent& event) override;
    virtual void GetAssetRegistryTags(FAssetRegistryTagsContext context) const override;
    /** An import calls it: loads what the package names and keeps it (FindNamedResource). */
    void KeepNamedResources();
    /** The cook takes along what the package names, also of an effect whose import did not keep it. */
    virtual void OnCookEvent(UE::Cook::ECookEvent event, UE::Cook::FCookEventContext& context) override;
#endif

    /** #215/#244: the library bound to each soft Point Set library slot of the package (entry i = slot i; imported .lfxpts
        assets). Any library with the slot's output name and point kind fits, so another shape can be swapped in; one
        that does not fit is refused with the reason. Importing the effect's .lfxbundle fills this. The component loads
        the bound assets with the streamable manager before it plays. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera Runtime")
    TArray<TSoftObjectPtr<ULiberaLibraryAsset>> SoftLibraries;

    /** #244: the package's soft library slots (what each reads: library name and id, output name). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    int32 GetSoftLibrarySlots(TArray<FString>& Slots) const;
    /** #244: binds Library to soft library slot Slot (null unbinds). False, with Error saying why, when it does not fit. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime")
    bool SetSoftLibrary(int32 Slot, ULiberaLibraryAsset* Library, FString& Error);

    /** #357: where this effect has its textures and materials. */
    UPROPERTY(EditAnywhere, Category = "Import Settings")
    ELiberaAssetPlace TexturesAndMaterials = ELiberaAssetPlace::AsProject;

    /** #357: the assets that show the effect's textures. An import fills it. */
    UPROPERTY(EditAnywhere, EditFixedSize, Category = "Import Settings")
    TArray<FLiberaTextureRow> TextureAssets;

    /** #357: the asset that shows the texture of this node (32 lower-case hex digits), or null: the effect bakes it. content is
        what the texture is made of now (TextureContent): an asset that was made from something else is not used. */
    UTexture2D* FindTextureAsset(const FString& nodeId, const FString& content) const;
    /** A short text for a texture's identity (liberafx::draw::ProceduralResource::identity). */
    static FString TextureContent(const uint8* identity, uint64 byteCount);

#if WITH_EDITORONLY_DATA
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Import Settings")
    TObjectPtr<UAssetImportData> AssetImportData;

    UPROPERTY(EditAnywhere, Category = "LIBERA FX Source", meta = (FilePathFilter = "lfxproj"))
    FFilePath SourceProjectPath;
#endif

    // #589: a thread of the game reads now what the first Play will ask for, and the asset holds it. A game does it when it has loaded the asset (PostLoad).
    // Game thread.
    void ReadAtLoad();

    // #394: the asset holds what its last play read from the package, so that the next one does not read it again; bound: the package
    // with its soft Point Set libraries, null without them. The pools that Prewarm prepared of them go with them. Game thread.
    void HoldPlans(std::shared_ptr<const liberafx::host::EffectPlan> own, std::shared_ptr<const liberafx::host::EffectPlan> bound);
    // What Core has read of the package that the next Play plays, without its soft libraries: read and held now when no play did. Null: it is broken.
    std::shared_ptr<const liberafx::host::EffectPlan> PlayedPlan() const;

    // What the plays of the effect share and had to build (models, pictures, materials) belongs to the asset: it is there for the next
    // play also when none is left, and goes with the asset or with its package. Nothing that is a component's own may come here.
    // basis: what it was built for; the asset keeps that of the last play. Game thread.
    void Keep(const liberafx::CoordinateBasis& basis, std::shared_ptr<const void> made);
    void Keep(const liberafx::CoordinateBasis& basis, UMaterialInstanceDynamic& made);
    virtual void BeginDestroy() override;

private:
    void KeepFor(const liberafx::CoordinateBasis& basis);
    void LetGo();
    std::shared_ptr<const void> AtLoad; // ReadAtLoad, until a play holds the plan
    mutable std::shared_ptr<const liberafx::host::EffectPlan> OwnPlan; // PlayedPlan
    std::shared_ptr<const liberafx::host::EffectPlan> BoundPlan;
    std::shared_ptr<liberafx::host::PreparedPools> OwnPools, BoundPools;
    std::weak_ptr<const liberafx::host::EffectPlan> KeptOf; // whose plays Kept is of: PlayedPlan may change OwnPlan alone
    std::unordered_set<std::shared_ptr<const void>> Kept;
    TArray<double, TInlineAllocator<4>> KeptBasis;
    UPROPERTY(Transient, DuplicateTransient)
    TSet<TObjectPtr<UMaterialInstanceDynamic>> KeptMaterials;
    // Transient invalidation token for an already-playing LFSA16 owner.
    uint64 PackageRevision = 1;
    TSet<FString> Told;
    UPROPERTY()
    TArray<uint8> PackageBytes;

    // Hard references keep editor-selected assets in the cook and follow UE renames.
    UPROPERTY()
    TArray<FLiberaPackageResourceOverride> ResourceOverrides;
    // By the path that the package has.
    UPROPERTY()
    TMap<FString, TObjectPtr<UObject>> NamedResources;
    friend struct FLiberaPackageResources; // LiberaUncooked: sets an override
};
