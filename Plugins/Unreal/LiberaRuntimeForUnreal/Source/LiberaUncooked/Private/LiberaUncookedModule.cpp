#include "Assets/LiberaPointSetSources.h"
#include "Clips/LiberaClipPreview.h"
#include "Editor.h"
#include "EditorSupportDelegates.h"
#include "HAL/IConsoleManager.h"
#include "LevelEditorViewport.h"
#include "LiberaEditorServices.h"
#include "LiberaPackageResources.h"
#include "LiberaShippedMaterials.h"
#include "Materials/LiberaCompiledMaterialRefresh.h"
#include "Materials/LiberaCompilingMaterials.h"
#include "Materials/LiberaMaterialParameterList.h"
#include "Materials/Material.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Render/LiberaCameraProjection.h"
#include "Render/LiberaInstancedUsage.h"
#include "UObject/CoreRedirects.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaInstancedUsage, Log, All);

static TAutoConsoleVariable<int32> CVarLiberaInstancedUsageEditorSet(TEXT("Libera.InstancedUsage.EditorSet"), 1,
    TEXT("#285: in the editor, set \"Used with Instanced Static Meshes\" on a material an effect draws instanced (1, ")
    TEXT("default), or never set it and leave the material undrawn as a cooked game does (0: tests of that path)."));

// Each does its work in the file that its name says.
class FLiberaEditorServices final : public ILiberaEditorServices
{
public:
    virtual UObject* MakeShippedAsset(const FString& packageName, FString& error) override { return LiberaShippedMaterials::Make(packageName, error); }

    virtual void PrepareMaster(UMaterial& material) override
    {
        // The metadata of its expressions, and the shaders of the current platform, once for each run of the editor. This uses the DDC.
        material.UpdateCachedExpressionData();
        LiberaCompilingMaterials::PrepareMaster(material);
    }
    virtual bool IsCompiling(const UMaterialInterface* material) override { return LiberaCompilingMaterials::IsCompiling(material); }
    virtual int32 ReportCompiling(const TArray<UMaterialInterface*>& materials, const UObject& effect) override
    {
        LiberaCompilingMaterials::Report(materials, effect);
        return LiberaCompilingMaterials::Update();
    }
    virtual bool IsHeldBack(const UMaterialInterface* material, ERHIFeatureLevel::Type level) override { return LiberaCompilingMaterials::IsHeldBack(material, level); }
    virtual bool IsScreenReady(UMaterialInterface& material, ERHIFeatureLevel::Type level) override { return LiberaCompilingMaterials::IsScreenReady(material, level); }
    virtual TUniquePtr<ILiberaMaterialWait> WaitFor(TConstArrayView<UMaterialInterface*> materials) override { return LiberaCompilingMaterials::FLiberaMaterialWait::Make(materials); }
    virtual TUniquePtr<ILiberaMaterialRefresh> RefreshWhenCompiled(FPrimitiveSceneProxy& proxy, const FPrimitiveSceneProxyDesc& desc) override
    {
        return MakeUnique<FLiberaCompiledMaterialRefresh>(proxy, desc);
    }
    virtual void RedrawViewports() override { FEditorSupportDelegates::RedrawAllViewports.Broadcast(); }

    virtual void SetUsedWithInstances(const UMaterialInterface* material) override
    {
        // The engine's own rule (UMaterial::SetMaterialUsage): editor only, never during a game or play-in-editor session,
        // and only when the material allows automatic usage. Checked here first so the engine never logs its own warning.
        if (!material || !GIsEditor || !IsInGameThread() || FApp::IsGame() || CVarLiberaInstancedUsageEditorSet.GetValueOnGameThread() == 0)
            return;
        if (GEditor && GEditor->IsPlayingSessionInEditor()) return;
        auto* base = const_cast<UMaterialInterface*>(material)->GetMaterial();
        if (!base || base->IsDefaultMaterial() || !base->bAutomaticallySetUsageInEditor) return;
        base->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
        if (!LiberaCpuGpuFrames::UsedWithInstances(material)) return;
        UE_LOG(LogLiberaInstancedUsage, Display, TEXT("LIBERA FX set \"Used with Instanced Static Meshes\" on %s, used by an ")
            TEXT("effect's sprite or model. Save it: a cooked game needs the flag saved."), *base->GetPathName());
    }
    virtual FString CheckParameters(const liberafx::draw::MaterialParameters& parameters) override { return LiberaMaterialParameterList::Check(parameters); }

    virtual bool ReadPointSetMesh(UStaticMesh& mesh, FLiberaPointSetMeshBake& out) override { return LiberaPointSetSources::ReadMesh(mesh, out); }
    virtual bool ReadPointSetMesh(USkeletalMesh& mesh, FLiberaPointSetMeshBake& out) override { return LiberaPointSetSources::ReadMesh(mesh, out); }
    virtual bool ReadPointSetTexture(UTexture& texture, FLiberaPointSetTextureBake& out) override { return LiberaPointSetSources::ReadTexture(texture, out); }
    virtual void KeepBake(ULiberaSpawnableComponent& owner, const FLiberaPointSetMeshBake& fresh) override { LiberaPointSetSources::Keep(owner, fresh); }
    virtual void KeepBake(ULiberaSpawnableComponent& owner, const FLiberaPointSetTextureBake& fresh) override { LiberaPointSetSources::Keep(owner, fresh); }

    virtual bool GetPackageResourceKeys(const ULiberaSpawnableAsset& asset, TArray<FLiberaPackageResourceOverride>& keys, FString& error) override
    {
        return FLiberaPackageResources::GetKeys(asset, keys, error);
    }
    virtual TArray<FString> CheckInstancedMaterials(const ULiberaSpawnableAsset& asset, bool setFlag) override
    {
        return FLiberaPackageResources::CheckInstancedMaterials(asset, setFlag);
    }

    virtual bool ReadCamera(const UWorld* world, FVector& location, FQuat& rotation, FVector4d& projection) override
    {
        if (auto* client = GCurrentLevelEditingViewportClient;
            client && (!world || world->WorldType == EWorldType::Editor || world->WorldType == EWorldType::EditorPreview))
        {
            location = client->GetViewLocation();
            rotation = client->GetViewRotation().Quaternion();
            const auto size = client->Viewport ? client->Viewport->GetSizeXY() : FIntPoint(16, 9);
            const auto aspect = size.X > 0 && size.Y > 0 ? double(size.X) / double(size.Y) : 16.0 / 9.0;
            // Orthographic editor views (Top, Front, ...) keep the default: their rotation is not the drawn one.
            if (client->IsPerspective())
                projection = LiberaHostProjection(false, client->ViewFOV, 0, aspect, GNearClippingPlane);
            return true;
        }
        return false;
    }
    virtual bool IsMovedByHand(const USkeletalMeshComponent* mesh) override { return FLiberaClipPreview::IsMovedByHand(mesh); }
    virtual TUniquePtr<ILiberaClipPreview> MakeClipPreview(ULiberaClipSubsystem& clips) override
    {
        const auto* world = clips.GetWorld();
        if (!world || world->WorldType != EWorldType::EditorPreview) return nullptr;
        return MakeUnique<FLiberaClipPreview>(clips);
    }
};

class FLiberaUncookedModule final : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        // Classes that were in the runtime: assets that were saved then still load.
        auto redirects = TArray<FCoreRedirect>{};
        redirects.Emplace(ECoreRedirectFlags::Type_Class, TEXT("/Script/LiberaRuntimeForUnreal.MaterialExpressionLiberaParameter"),
            TEXT("/Script/LiberaUncooked.MaterialExpressionLiberaParameter"));
        FCoreRedirects::AddRedirectList(redirects, TEXT("LiberaUncooked"));
        ILiberaEditorServices::Set(&Services);
    }
    virtual void ShutdownModule() override
    {
        ILiberaEditorServices::Set(nullptr);
    }

private:
    FLiberaEditorServices Services;
};

IMPLEMENT_MODULE(FLiberaUncookedModule, LiberaUncooked)
