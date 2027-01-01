#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"

class FPrimitiveSceneProxy;
class ULiberaClipSubsystem;
class ULiberaSpawnableAsset;
class ULiberaEffectComponent;
class ULiberaTimedEffectNotifyState;
class UMaterial;
class UMaterialInterface;
class USkeletalMesh;
class USkeletalMeshComponent;
class UStaticMesh;
class UTexture;
struct FLiberaPackageResourceOverride;
struct FLiberaPointSetMeshBake;
struct FLiberaPointSetTextureBake;
struct FPrimitiveSceneProxyDesc;
namespace liberafx::draw { struct MaterialParameters; }

/** What holds a primitive back until its shaders are compiled. Render thread and its tasks. */
class ILiberaMaterialWait
{
public:
    virtual ~ILiberaMaterialWait() = default;
    virtual bool IsOver(ERHIFeatureLevel::Type level) const = 0;
};

/** Renews a primitive's draw commands when a material of it is compiled, as long as this object lives. Game thread. */
class ILiberaMaterialRefresh
{
public:
    virtual ~ILiberaMaterialRefresh() = default;
};

/** The effects of an animation whose time the user moves by hand, in the animation editor. Game thread. */
class ILiberaClipPreview
{
public:
    virtual ~ILiberaClipPreview() = default;
    /** Every frame, before the clips look at their ends. */
    virtual void Show() = 0;
    /** The effect that shows this range now, which goes on by itself from here. */
    virtual ULiberaEffectComponent* Take(const ULiberaTimedEffectNotifyState& state, const USkeletalMeshComponent* mesh) = 0;
    /** Whether the range began while the time was moved by hand, so that the engine does not begin it again. */
    virtual bool Shows(const ULiberaTimedEffectNotifyState& state, const USkeletalMeshComponent* mesh) const = 0;
};

/** What the runtime asks of a project that is not cooked: assets are made and read there, and shaders are compiled. The module LiberaUncooked
    fills it. A game has none, and every call of it is gone from there. Game thread. */
class LIBERARUNTIMEFORUNREAL_API ILiberaEditorServices
{
public:
    virtual ~ILiberaEditorServices() = default;
#if WITH_EDITOR
    static ILiberaEditorServices* Get();
    static void Set(ILiberaEditorServices* services);
#else
    static constexpr ILiberaEditorServices* Get() { return nullptr; }
#endif

    // Makes and saves the asset of the plugin's Content that has this package name. Null: error says why.
    virtual UObject* MakeShippedAsset(const FString& packageName, FString& error) = 0;

    // Materials whose shaders the editor compiles (#493, #505, #518, #308).
    virtual void PrepareMaster(UMaterial& material) = 0;
    virtual bool IsCompiling(const UMaterialInterface* material) = 0;
    /** Whether ReportCompiling has anything to find or to tell. Cheap: to look at the materials of an effect is not. */
    virtual bool IsAnyCompiling() = 0;
    /** Logs what is new in materials, and what is ready now. Gives the number that still compile. */
    virtual int32 ReportCompiling(const TArray<UMaterialInterface*>& materials, const UObject& effect) = 0;
    /** One of LIBERA's masters that would be seen in the engine's grey now. */
    virtual bool IsHeldBack(const UMaterialInterface* material, ERHIFeatureLevel::Type level) = 0;
    /** Whether a view can get this material of the post process. The first call asks for all of its shaders. */
    virtual bool IsScreenReady(UMaterialInterface& material, ERHIFeatureLevel::Type level) = 0;
    /** Before the proxy is added to the scene; its owner keeps the materials. Null: nothing to wait for. */
    virtual TUniquePtr<ILiberaMaterialWait> WaitFor(TConstArrayView<UMaterialInterface*> materials) = 0;
    /** Once the primitive is added. The object goes before the primitive does. */
    virtual TUniquePtr<ILiberaMaterialRefresh> RefreshWhenCompiled(FPrimitiveSceneProxy& proxy, const FPrimitiveSceneProxyDesc& desc) = 0;
    virtual void RedrawViewports() = 0;

    // Materials of the user.
    /** #285: sets "Used with Instanced Static Meshes" where the editor allows it. */
    virtual void SetUsedWithInstances(const UMaterialInterface* material) = 0;
    /** #300: a package's parameters against the project's shader files. Empty, or the reason to refuse it. */
    virtual FString CheckParameters(const liberafx::draw::MaterialParameters& parameters) = 0;

    // Point Sets of engine meshes and textures (#103, #102). False: the asset has no editor data.
    virtual bool ReadPointSetMesh(UStaticMesh& mesh, FLiberaPointSetMeshBake& out) = 0;
    virtual bool ReadPointSetMesh(USkeletalMesh& mesh, FLiberaPointSetMeshBake& out) = 0;
    virtual bool ReadPointSetTexture(UTexture& texture, FLiberaPointSetTextureBake& out) = 0;
    /** The component is saved with it, so that a cooked build reads the same. */
    virtual void KeepBake(ULiberaEffectComponent& owner, const FLiberaPointSetMeshBake& fresh) = 0;
    virtual void KeepBake(ULiberaEffectComponent& owner, const FLiberaPointSetTextureBake& fresh) = 0;

    // Effect assets (LiberaPackageResources.h).
    virtual bool GetPackageResourceKeys(const ULiberaSpawnableAsset& asset, TArray<FLiberaPackageResourceOverride>& keys, FString& error) = 0;
    virtual TArray<FString> CheckInstancedMaterials(const ULiberaSpawnableAsset& asset, bool setFlag) = 0;

    // The editor's own views.
    /** The camera of the level editor for a world that it shows. False: there is none. */
    virtual bool ReadCamera(const UWorld* world, FVector& location, FQuat& rotation, FVector4d& projection) = 0;
    virtual bool IsMovedByHand(const USkeletalMeshComponent* mesh) = 0;
    /** Null: the world is not the animation editor's. */
    virtual TUniquePtr<ILiberaClipPreview> MakeClipPreview(ULiberaClipSubsystem& clips) = 0;
};
