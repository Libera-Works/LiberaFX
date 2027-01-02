// FLiberaSpawnableRenderState::FImpl (private): render definitions and instances of a Spawnable
// package. Methods: LiberaSpawnableRenderState.cpp (public API, scopes, failure),
// LiberaSpawnableRenderDraws.cpp, LiberaSpawnableRenderGpu*.cpp, LiberaSpawnableRenderSpawn.cpp,
// LiberaSpawnableRenderUpdate.cpp.
#pragma once
#include "Transport/LiberaHandoffTimings.h"
#include "Misc/ScopeExit.h"
#include "LiberaSpawnableRenderState.h"
#include "LiberaScopedGpuKey.h"
#include "liberafx/engine/Gpu/LbGpuFrame.h"
#include "LiberaGpuScopeRetirement.h"
#include "LiberaLivePreviewParts.h"
#include "LiberaRibbonRenderer.h"
#include "LiberaCpuSpriteBatches.h"
#include "LiberaKeptData.h"
#include "LiberaProceduralScope.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralGpu.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaMaterialValues.h"
#include "LiberaDrawPlacement.h"
#include "LiberaInstanceParameters.h"
#include "LiberaSpriteMaterials.h"
#include "LiberaSharedMaterials.h"
#include "LiberaEditorServices.h"
#include "LiberaLodViews.h"
#include "LiberaDrawViews.h"
#include "LiberaRenderTargetRegistry.h"
#include "Render/LiberaRenderViewTokens.h"
#include "liberafx/engine/Host/LbEffectMemory.h"
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include "liberafx/engine/Renderer/LbDrawVisibility.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbDecalBox.h"
#include "Materials/Material.h"

#include "LiberaEffectComponent.h"
#include "Components/LiberaHostAccess.h"
#include "LiberaSpawnableAsset.h"
#include "Gpu/LiberaGpuEffect.h"
#include "LiberaGpuEffectRuntime.h"
#include "Gpu/LiberaGpuCpuSprites.h"
#include "LiberaGpuMetaballSurface.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "TextureResource.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProperties.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "Misc/PackageName.h"
#include "RHI.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/Package.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbKeptLists.h"
#include "liberafx/engine/Host/LbSceneBindings.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <algorithm>
#include "liberafx/engine/Renderer/LbRenderMath.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "Render/LiberaCameraProjection.h"
#include "Render/LiberaDecalPool.h"
#include "Transport/LiberaQualityContext.h"
#include "LiberaLightCard.h"
#include "liberafx/engine/Renderer/LbDrawnPlaces.h"
#include "LiberaProjectDraws.h"
#include "liberafx/engine/Renderer/LbLights.h"
#include "liberafx/engine/Renderer/LbMetaballMemory.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"

// #109: Scalability / Quality Tier in a CPU Render Graph follow the live tier. Called on the game thread next to
// setContext/setView; a tier that is not Known (or a failed read) reaches the graph as High.
// Container and instance: the drawn scope (an invalid container is the effect).
inline liberafx::Result SetLiberaRenderGraphQuality(liberafx::RenderGraphEvaluator& evaluator,
    const FLiberaEffectPlay& owner, const FGuid& container, int64 instance)
{
    if (evaluator.program().readsTime()) // #368, #562: the scope's clocks; nothing is asked for any other graph
    {
        const auto result = evaluator.setClock(owner.HostScopeClock(container, instance));
        if (result != liberafx::Result::Ok) return result;
    }
    auto snapshot = liberafx::HostQualitySnapshot{};
    ReadLiberaQualitySnapshot(GFrameCounter, snapshot, owner.Effect().PreviewQualityTier);
    snapshot.finish = owner.HostFinishState(); // #290 Finish State
    return evaluator.setQuality(snapshot);
}

#include "LiberaInstancedUsage.h"
#include "LiberaMaterialLodFade.h"

// #285 stage 2 (LiberaSpawnableRenderCpuModelsGpu.cpp): shared by the CPU sprite and model GPU chains.
namespace LiberaCpuGpuFrames
{
// The basis: effect space to host (no translation), row-major, as convertCoordinates gives it.
bool EffectToHostLanes(const liberafx::CoordinateBasis& basis, double lanes[16]);
}

namespace LiberaSpawnableRender { struct FPreparedCpuSprite; }

namespace LiberaCpuParticleRendering
{
struct FBatch
{
    TMap<uint32,TUniquePtr<FBatch>> Frames;
    uint64 Picture = 0; // #515: ScopePause::picture that it was built from, or 0
    TStrongObjectPtr<UMaterialInstanceDynamic> Material;
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> Primitive;
    TArray<FTransform> Transforms;
    // CPU sprites: one quad instance matrix per particle part (parts may shear).
    TArray<FMatrix> Matrices;
    TArray<float> SpriteChannels; // the instances' custom data after the colour (models: only #300 parameters)
    TArray<FLinearColor> Colors;
    TArray<LiberaParticleMaterialValues> ParticleValues;
    TArray<float> ExtraValues;
    uint32 ExtraCount = 0;
    TStrongObjectPtr<UTexture2D> ExtraTexture;
    TStrongObjectPtr<UTexture2D> ParticleValuesTexture;
    // #112: a sprite renderer under a Render Texture target submits its quads to the world's slot instead of a
    // primitive (null when the world has no render targets: such renderers draw nothing).
    TUniquePtr<FLiberaRenderTargetHandle> RenderTarget;
    // A CPU Model Renderer's slot materials (instances where it sets parameters or textures).
    TArray<TStrongObjectPtr<UMaterialInterface>> ModelMaterials;
    // #625: what the CPU knows of a model that the GPU places: whether one of the first was mirrored when it looked, and for which
    // sign of the Draw Matrix that was (0: not yet).
    bool bMirrored = false;
    int32 MirrorSign = 0;
    // #573: this draw in the tables of its own primitive, and the places of models that the CPU writes.
    liberafx::PlaceMember Places;
    liberafx::DrawnPlaces ModelPlaces;
    TStrongObjectPtr<UStaticMesh> ModelMesh; // the model drawn: the definition's, or the scope's Procedural Model
    std::shared_ptr<liberafx::RenderGraphEvaluator> ModelEvaluator;
    // CPU Metaball Renderer: dynamic Marching Cubes mesh. The upload arrays and their fence come before the
    // primitive so they are destroyed after it: the primitive's destructor removes it and waits for the
    // render thread, which may still be reading these arrays.
    FRenderCommandFence MetaballFence;
    FLiberaCpuMetaballSurface::FVertices MetaballVertices;
    liberafx::metaball::SurfaceMemory MetaballMemory; // #492: what the primitive's surface was built from
    bool bMetaballSurface = false;                    // it has triangles
    TStrongObjectPtr<UMaterialInterface> MetaballMaterial;
    TUniquePtr<FLiberaNativeRibbonPrimitive> MetaballPrimitive;
    // #171 CPU Decal Renderer: one engine decal per particle (LiberaSpawnableRenderCpuDecals.cpp).
    TUniquePtr<FLiberaDecalPool> Decals;
    FLiberaLightCard Light; // #150 CPU Light Renderer (LiberaSpawnableRenderCpuLights.cpp)
    TUniquePtr<FLiberaProjectDrawOwner> Project; // #302 (LiberaSpawnableRenderProject.cpp)
    // #151 fix 2b: a CPU sprite drawn through the GPU sprite chain writes this compute primitive (capacity instances;
    // the CPU path's Primitive is hidden meanwhile, and the other way round).
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> GpuSpritePrimitive;
    int32 GpuSpriteCapacity = 0;
    // #265: this draw's place in its world's draw batch (LiberaCpuSpriteBatches.h); while set, the batch draws it and
    // GpuSpritePrimitive is empty.
    TSharedPtr<FLiberaCpuSpriteBatchMember> BatchMember;
    // #388: what this draw gives to the render thread, used again when that has read it.
    TLiberaKeptData<FLiberaGpuCpuSpriteFrame> KeptFrames;
    TLiberaKeptData<FLiberaCpuSpriteBatchMember::FMaterialData> KeptValues;
    // #285 stage 2: a CPU Model Renderer's route (LiberaSpawnableRenderCpuModelsGpu.cpp): instanced-gpu, instanced-cpu or
    // not-drawn (a material lacks the instanced-static-mesh usage); ModelFrame is the last frame the GPU chain drew
    // (inspection reads its instances back).
    FString ModelRoute;
    TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> ModelFrame;
    TSharedPtr<LiberaSpawnableRender::FPreparedCpuSprite> ModelPacked; // #388: its particles, with the memory they had in the last frame
    // #256: this draw took the GPU sprite path at its last update, so the shared effect world prepares its particles.
    bool bGpuSpritePrepared = false;
    // #256: the material and particle values texture the material parameters were last set to (set again only on change).
    const UMaterialInstanceDynamic* BoundValuesMaterial = nullptr;
    const UTexture2D* BoundValuesTexture = nullptr;
    // #394: what the Procedural Material last gave Material (FLiberaProceduralScope::BindMaterial).
    TOptional<FLiberaProceduralMaterialBinding> BoundProcedural;
    // #249 (quality-lod.md §8.2.8): while views see different LOD Fades, the render data of variants 1.. (variant 0 is
    // this batch), each drawn only in its views; released once the views agree again.
    TArray<TUniquePtr<FBatch>> FadeVariants;
    // #285: FadeVariants are one set per view (LiberaDrawViews), not per LOD Fade group.
    bool bPerView = false;
};
// #256: the GPU sprite path's particle values texture from bytes already laid out (prepared on any thread: rows of
// kLbParticleMaterialWidth texels, zero past the particles). The material parameters are set only when the texture or
// material changed. Game thread.
inline bool UploadParticleValueBytes(FBatch& batch, int32 rows, const TSharedRef<FLiberaCpuSpriteBatchMember::FMaterialData, ESPMode::ThreadSafe>& data)
{
    using namespace liberafx::procedural;
    const auto byteCount = static_cast<SIZE_T>(kLbParticleMaterialWidth) * rows * 16;
    if (rows <= 0 || static_cast<SIZE_T>(data->Bytes.Num()) < byteCount) return true;
    if (!batch.ParticleValuesTexture.IsValid() || batch.ParticleValuesTexture->GetSizeY() != rows)
    {
        auto* texture = UTexture2D::CreateTransient(kLbParticleMaterialWidth, rows, PF_A32B32G32R32F);
        if (!texture) return false;
        texture->SRGB = false; texture->Filter = TF_Nearest; texture->AddressX = texture->AddressY = TA_Clamp;
        auto& mip = texture->GetPlatformData()->Mips[0]; auto* pixels = mip.BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memcpy(pixels, data->Bytes.GetData(), byteCount);
        mip.BulkData.Unlock(); texture->UpdateResource(); batch.ParticleValuesTexture.Reset(texture);
    }
    else
    {
        data->Region = FUpdateTextureRegion2D(0, 0, 0, 0, kLbParticleMaterialWidth, rows);
        batch.ParticleValuesTexture->UpdateTextureRegions(0, 1, &data->Region, kLbParticleMaterialWidth * 16, 16, data->Bytes.GetData(),
            [data](uint8*, const FUpdateTextureRegion2D*) {}); // holds the data until the render thread has read them
    }
    if (batch.BoundValuesMaterial != batch.Material.Get() || batch.BoundValuesTexture != batch.ParticleValuesTexture.Get())
    {
        batch.Material->SetTextureParameterValue(TEXT("ParticleValues"), batch.ParticleValuesTexture.Get());
        batch.Material->SetScalarParameterValue(TEXT("ParticleExtraCount"), 0);
        batch.Material->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), 1);
        batch.BoundValuesMaterial = batch.Material.Get();
        batch.BoundValuesTexture = batch.ParticleValuesTexture.Get();
    }
    return true;
}
template<class Batch, class Visit> void ForEach(Batch& batch, Visit visit)
{
    visit(batch);
    for (auto& pair : batch.Frames) visit(*pair.Value);
}

// The draw's own render data and its copies for other views or LOD Fade groups.
template<class Batch, class Visit> void ForEachCopy(Batch& batch, Visit visit)
{
    visit(batch);
    for (auto& copy : batch.FadeVariants)
        if (copy) visit(*copy);
}

}

namespace LiberaSpawnableRender {
inline auto Text(const std::string& text) -> FString
{
    if (text.empty()) return {};
    auto converted = FUTF8ToTCHAR(text.data(), static_cast<int32>(text.size()));
    return FString(converted.Length(), converted.Get());
}

inline auto Guid(const std::array<std::uint8_t, 16>& bytes) -> FGuid
{
    auto words = std::array<uint32, 4>{};
    for (auto index = 0; index < 4; ++index)
        for (auto lane = 0; lane < 4; ++lane)
            words[index] = (words[index] << 8) | bytes[index * 4 + lane];
    return FGuid(words[0], words[1], words[2], words[3]);
}

struct FFluidProgram
{
    FGuid NodeId;
    std::shared_ptr<const liberafx::gpu_payload::Fluid2D> From; // of the package
    TStrongObjectPtr<UTexture2D> Texture; // of a Flow Map
};

// Fluid 3D (docs/design/fluid-3d.md): one fluid3DPrograms entry.
struct FFluid3DProgram
{
    FGuid NodeId;
    std::shared_ptr<const liberafx::gpu_payload::Fluid3D> From; // of the package
};

inline bool Finite(const FVector4& value)
{
    for (auto index = 0; index < 4; ++index)
        if (!FMath::IsFinite(value[index]) || FMath::Abs(value[index]) > MAX_flt) return false;
    return true;
}

inline TArray<FMaterialParameterInfo> ParametersOf(UMaterialInterface* material, const FString& kind)
{
    auto infos = TArray<FMaterialParameterInfo>{};
    auto ids = TArray<FGuid>{};
    if (kind == TEXT("scalar")) material->GetAllScalarParameterInfo(infos, ids);
    else if (kind == TEXT("vector")) material->GetAllVectorParameterInfo(infos, ids);
    else if (kind == TEXT("texture")) material->GetAllTextureParameterInfo(infos, ids);
    return infos;
}

inline bool HasParameter(UMaterialInterface* material, const FMaterialParameterInfo& info, const FString& kind)
{
    return ParametersOf(material, kind).Contains(info);
}

struct FInput
{
    FString Id, Kind;
    FGuid Source;
    int32 Width = 0, Component = 0, Slot = 0;
    FVector4 Defaults{0, 0, 0, 0};
    FMaterialParameterInfo Parameter;
    bool bMaterial = false;
};

struct FDraw
{
    FGuid Id;
    TStrongObjectPtr<UStaticMesh> Mesh;
    TArray<TStrongObjectPtr<UMaterialInterface>> Materials;
    struct FTexture { int32 Slot; FMaterialParameterInfo Parameter; TStrongObjectPtr<UTexture> Texture; };
    TArray<FTexture> Textures;
    TArray<FInput> Inputs;
    // Draws are evaluated synchronously on the game thread; reuse definition
    // scratch across every instance rather than building a map in each tick.
    TMap<FString, FVector4> Values;
    TArray<TPair<int32, FName>> TintTargets;
    // #130 / #133: the entry's draw order and bounds.
    FLiberaDrawPlacement Placement;
    // #285: why this draw is not drawn (a material lacks the instanced-static-mesh usage); empty = drawn.
    FString NotDrawn;
};

// #168 the draw order of count evaluated particles (effect-space outputs, before the host conversion): order[rank] is
// the particle index drawn rank-th. None gives 0..count-1. #226: settings carry the method (Exact, Cells, Buckets).
inline bool LiberaParticleDrawOrder(const liberafx::ParticleSortSettings& settings, const double* view,
    const TArray<double>& outputs, int32 stride, int32 positionOffset, const TArray<liberafx::RenderParticle>& particles,
    int32 count, TArray<float>& keys, TArray<uint32>& order)
{
    // The room that the sort works in lies behind the order, in the draw's own array.
    const auto words = static_cast<int32>(liberafx::particleSortWorkWords(settings, static_cast<std::size_t>(count)));
    order.SetNumUninitialized(count + words + 1, EAllowShrinking::No);
    keys.SetNumUninitialized(count);
    const auto sorted = count == 0 || liberafx::sortParticles(settings, view, outputs.GetData(), static_cast<std::size_t>(stride),
        static_cast<std::size_t>(positionOffset), particles.GetData(), static_cast<std::size_t>(count), keys.GetData(),
        order.GetData() + count, order.GetData()) == liberafx::Result::Ok;
    order.SetNum(count, EAllowShrinking::No);
    return sorted;
}

// #285: whether a draw's render data differs per view beyond its LOD Fade (which has its own groups, LiberaLodViews).
inline bool NeedsViews(uint32 viewDependent)
{
    using namespace liberafx::draw;
    return (viewDependent & (kLbViewDependentViewRows | kLbViewDependentProjection | kLbViewDependentSort |
        kLbViewDependentRibbonFacing)) != 0;
}

struct FCpuParticleDraw
{
    TArray<uint32> MaterialCustomSlots;
    bool HasSpriteAnimation = false;
    liberafx::ParticleSpriteAnimation SpriteAnimation;
    // Sprites through materials: crossfade flipbook frames; an Engine Material's slot, textures and inputs.
    bool bFrameBlend = false;
    FDraw SpriteMaterial;
    TArray<FGuid> DrawRows;
    FGuid Id;       // the renderer's card: visibility, generated textures
    FGuid SystemId; // whose particles it draws (the particle count and reads); other renderers may share it
    float DrawScale = 1;
    // #168 Sprite / Model: the per-particle draw order (liberafx/engine/Particles/LbParticleSort.h).
    liberafx::ParticleSortMode SortMode = liberafx::ParticleSortMode::None;
    liberafx::ParticleSortMethod SortMethod = liberafx::ParticleSortMethod::Exact; // #226
    uint32 SortResolution = 0;
    TStrongObjectPtr<UStaticMesh> Mesh;
    TStrongObjectPtr<UMaterialInterface> Material;
    FString ProceduralMaterial;
    bool bCustomMaterial = false;
    // #300: the material parameters every instance holds (sprites and models; also in FGpuModel::Sprite of a GPU model).
    liberafx::draw::MaterialParameters Parameters;
    // Scene identity of the slot-0 custom material; empty otherwise.
    // #112: the render target slot of a renderer under a Render Texture target; None for the Framebuffer.
    FName TargetSlot;
    // #129: the renderer's slot blend override (ELiberaRenderTargetBlend), -1 for the slot's blend.
    int8 TargetBlend = -1;
    // #130 / #133: the renderer's draw order and bounds.
    FLiberaDrawPlacement Placement;
    bool bMayShareBatch = false; // #265: Core's answer (draw::mayShareBatch)
    // #285: draw::ViewDependence bits; NeedsViews below says whether each view needs its own render data.
    uint32 ViewDependent = 0;
    // Compiled Render Graph (mandatory for every CPU renderer).
    std::shared_ptr<const liberafx::RenderGraphProgram> RenderGraph;
    // #151 fix 2b: a CPU sprite whose Render Graph the compiler lowered to a GPU program (draw.gpuRenderGraph) draws
    // through the GPU sprite chain (Libera.CpuSprites.Gpu 0 forces the CPU path); null when it did not lower.
    TOptional<liberafx::draw::CpuSpriteGpuProgram> GpuProgram;
    TSharedPtr<FLiberaGpuCpuSprites, ESPMode::ThreadSafe> GpuSprites;
    // A CPU Model Renderer draws ModelDraw's mesh and materials at each particle; its Render Graph
    // output offsets of position, xAxis, yAxis, zAxis, scale and color.
    bool bModel = false;
    FDraw ModelDraw;
    // A Procedural Model (the instance's procedural scope has its mesh) instead of ModelDraw's mesh, with ProceduralMaterial
    // or white; with an Engine Material (#380), that is ModelDraw's one material.
    FString ProceduralModel;
    bool HasModelMaterials() const { return !ModelDraw.Materials.IsEmpty(); }
    int32 ModelSlots[6]{};
    // A CPU Metaball Renderer surfaces particles as a fused Marching Cubes mesh.
    bool bMetaball = false;
    float MetaballIsoLevel = 0.5f;
    float MetaballVoxelSize = 0.1f;
    int32 MetaballMaxGridResolution = 48;
    int32 MetaballSlots[5]{}; // the last: where a shape starts, -1 for balls
    // #171 a CPU Decal Renderer: engine decals placed by its Render Graph (position, xAxis, yAxis, zAxis, size,
    // color); Material holds its Engine Material (the engine's default decal material when none).
    bool bDecal = false;
    int32 DecalSlots[6]{};
    // #150 a CPU Light Renderer: Core makes the list of lights from this description.
    TSharedPtr<const liberafx::draw::Draw> Light;
    // #302 a renderer of the project; Material and SpriteMaterial hold its Engine Material.
    TSharedPtr<const liberafx::draw::Draw> Project;
};

struct FRibbonDraw
{
    FLiberaRibbonDefinition Definition;
    TStrongObjectPtr<UMaterialInterface> Material;
    TArray<TPair<FName, TStrongObjectPtr<UTexture>>> HostTextures;
    uint32 ViewDependent = 0; // #285: draw::ViewDependence bits
};

struct FGeneratedDrawTexture
{
    FGuid NodeId, ProducerNodeId;
    FMaterialParameterInfo Parameter;
    int32 Slot = 0;
    liberafx::gpu_payload::GeneratedOutput Output = liberafx::gpu_payload::GeneratedOutput::Color;
};

struct FDefinition
{
    TSharedPtr<FLiberaProceduralDefinition> Procedural;
    // Preview-only debug draws of the render configuration (Core's descriptions, configured per instance).
    std::vector<liberafx::draw::Draw> DebugDraws;
    TArray<FCpuParticleDraw> CpuParticles;
    TArray<FRibbonDraw> Ribbons;
    bool bGpuParts = false; // GPU particles or a fluid, also where they do not run (#390)
    TArray<TSharedPtr<const FLiberaGpuEffect>> Gpu;
    TArray<FGuid> GpuNodeIds;
    // #413: the Ribbon renderers of each GPU program (index into Gpu; Program::topologyDraws order), for the boxes that an
    // editor's preview measures.
    struct FGpuStrip
    {
        FString Node;
        bool bDrawn = false;
        FLiberaDrawPlacement Placement;
    };
    TArray<TArray<FGpuStrip>> GpuStrips;
    TArray<FFluidProgram> FluidPrograms;
    TArray<FFluid3DProgram> Fluid3DPrograms;
    TArray<FGeneratedDrawTexture> GeneratedDrawTextures;
    // #130: the Global Order of each Sort Group of this scope ("sortGroups"; empty = one group, Global Order 0).
    TArray<int32> SortGroups;
    // #128: the Render View this scope draws into ("renderView", Game by default) and its view token.
    FName RenderView = FName(TEXT("Game"));
    FPrimitiveComponentId RenderViewToken;
    // #146/#185: the scope's quality / LOD entries and their per-view tokens (null when nothing is limited).
    TSharedPtr<LiberaLodViews::FScope> Lod;
    std::shared_ptr<const liberafx::gpu_payload::ScopePayload> GpuPayload; // of the package: Gpu, FluidPrograms and Fluid3DPrograms are its lists
    TMap<FGuid, TArray<FGuid>> GpuDrawTransforms; // of the fluids
    TMap<FGuid, TMap<FString, FString>> GpuProceduralMaterials;
    // GPU Model Renderer steps: the model each draws, by GPU program (index into Gpu) and flow ID.
    // A GPU Model or Sprite Renderer step: an engine model, or the sprite quad with its material
    // (Sprite.Material, Sprite.SpriteMaterial, Sprite.ProceduralMaterial), drawn by engine instancing.
    struct FGpuModel
    {
        int32 GpuIndex = INDEX_NONE;
        FString FlowId;
        FDraw Draw;
        bool bSprite = false;
        // A GPU Metaball Renderer: Sprite holds its Material pin (Engine Material or Procedural Material).
        bool bMetaball = false;
        // #175 a GPU Decal Renderer: Sprite holds its Engine Material (none: the engine's default decal material).
        bool bDecal = false;
        // #150 a GPU Light Renderer.
        bool bLight = false;
        liberafx::draw::LightSettings Light;
        // #181, #341: a GPU Ribbon Renderer with a material (Sprite holds it): topologyDraws[TopologyIndex] of the program
        // drawn as a surface, like a metaball's. bRibbonRepeat: its U mapping is one of the Tile ones.
        bool bRibbonSurface = false;
        bool bRibbonRepeat = false;
        int32 TopologyIndex = INDEX_NONE;
        // #181: a GPU Model Renderer's Procedural Model (the scope's resource id; Draw is then unused): its mesh is
        // instanced with Sprite's material (its Procedural Material, or white).
        FString ProceduralModel;
        FCpuParticleDraw Sprite;
        // #130 / #133: the renderer binding's draw order and bounds.
        FLiberaDrawPlacement Placement;
        uint32 ViewDependent = 0; // #285: draw::ViewDependence bits
        // #340: the float4 of attribute words each instance of a sprite holds, from WordChannel on: only what its Procedural
        // Material reads. They begin at the particle's first named row (#225), FirstWord words into the particle.
        int32 WordChannel = 0, WordVectors = 0, FirstWord = 0;
        // What the material takes for the place of the particle's word 0: it finds an attribute by its word in the particle.
        int32 WordZeroChannel() const { return WordChannel - FirstWord; }
        int32 SpriteFloats() const // custom data after the colour
        {
            const auto floats = LiberaInstanceParameters::ExtraFloats(Sprite.Parameters, LiberaSpriteMaterials::kLbSystemChannels);
            return WordVectors > 0 ? WordChannel - 4 + WordVectors * 4 : floats;
        }
    };
    TArray<FGpuModel> GpuModels;
};

// #256 (LiberaSpawnableRenderCpuSprites.cpp): a CPU sprite draw's particles read from the host and packed for the GPU
// sprite chain, written on any thread (CpuSpritePreparer touches no engine object).
struct FPreparedCpuSprite
{
    uint64 Preparation = 0; // #394: the render state's when these are complete, else 0
    int32 Count = 0;
    float LocalTime = 0; // of the effect, in every particle's material values (#300)
    TArray<uint32> Particles;
    TArray<LiberaParticleMaterialValues> Materials;
    TArray<float> Extras;
    // Procedural materials without extra custom data: the particle values texture's bytes (MaterialRows rows).
    TArray<uint8> MaterialBytes;
    int32 MaterialRows = 0;
    bool bValues = false; // #394: it has the material values its Procedural Material reads (NeedsParticleValues)
    bool bBounds = false; // Positions and Reach are this frame's (else the game thread computes them)
    liberafx::CpuSpriteGpuBox Positions;
    double Reach = -1;
    bool Finish(const liberafx::CpuSpritePrepareDraw& draw); // takes its results; false when it was not prepared
    // #388: the arrays keep their memory from frame to frame. What the render thread gets is swapped with what it gave back.
    void StartArrays(SIZE_T particleBytes); // empty, with their memory (limits-and-costs.md, "Lists that stay from frame to frame")
    liberafx::KeptLists Kept;
    int32 GivingTurns = 0;
    void GiveMaterials(FLiberaCpuSpriteBatchMember::FMaterialData& data);
};

struct FInstance
{
    TUniquePtr<FLiberaProceduralScope> Procedural;
    TUniquePtr<ILiberaDebugDraw> Debug;
    FGuid Container;
    int64 Id = 0;
    double Started = 0;
    FDefinition* Definition = nullptr;
    // #262 (instance-matrix.md): this instance's LOD scope (its own tokens; null when the levels limit nothing) and,
    // for a Spawnable instance, its anchor (Instance Matrix position, refreshed every update; null for the root).
    TSharedPtr<LiberaLodViews::FScope> Lod;
    TSharedPtr<FLiberaInstanceAnchor> Anchor;
    TArray<LiberaCpuParticleRendering::FBatch> CpuDraws;
    TArray<FPreparedCpuSprite> Prepared; // #394: of the draws in CpuDraws, by their index
    TArray<TUniquePtr<FLiberaRibbonRenderer>> Ribbons;
    FLiberaRibbonHistoryScope RibbonHistory;
    TArray<TUniquePtr<FLiberaGpuEffectRuntime>> Gpu;
    TArray<FGuid> GpuRuntimeNodeIds;
    TArray<bool> GpuRuntimeIsFluid;
    // One engine-instanced primitive per Definition->GpuModels entry, written from the GPU each frame.
    TArray<TUniquePtr<FLiberaNativeInstancedMeshPrimitive>> GpuModels;
    TArray<TArray<TStrongObjectPtr<UMaterialInterface>>> GpuModelMaterials;
    // The dynamic material of each GPU sprite entry (null for models): procedural bindings update it.
    TArray<TStrongObjectPtr<UMaterialInstanceDynamic>> GpuSpriteMaterials;
    // GPU Metaball Renderers, by Definition->GpuModels entry (null for models and sprites): the surface the
    // compute writes and the primitive that draws it (declared last: removed from the scene first).
    TArray<TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>> GpuMetaballSurfaces;
    // #112: GPU sprites under a Render Texture target, by Definition->GpuModels entry (null otherwise).
    TArray<TUniquePtr<FLiberaRenderTargetHandle>> GpuRenderTargets;
    // #181: the Procedural Model mesh each GPU Model entry instances (null otherwise): rebuilt meshes recreate the primitive.
    TArray<TWeakObjectPtr<UStaticMesh>> GpuProceduralMeshes;
    TArray<TUniquePtr<FLiberaNativeRibbonPrimitive>> GpuMetaballs;
    // #249 (quality-lod.md §8.2.8): while views see different LOD Fades, each GPU model / sprite / metaball / ribbon
    // surface entry's primitives of groups 1.. (group 0 is the entry's own), each drawn in its group's views only.
    struct FGpuFadeVariant
    {
        TUniquePtr<FLiberaNativeInstancedMeshPrimitive> Model;
        TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> Surface;
        TUniquePtr<FLiberaNativeRibbonPrimitive> SurfacePrimitive; // after Surface: removed from the scene first
    };
    TMap<int32, TArray<FGpuFadeVariant>> GpuFadeVariants;
    TMap<int32, uint64> GpuPictures; // #515: ScopePause::picture that an entry was written for, or 0
    uint64 ProceduralPicture = 0;    // the same of its procedural resources
    TSet<int32> GpuPerView; // #285: the entries whose variants are one per view (LiberaDrawViews)
    // #175 GPU Decal Renderers, by Definition->GpuModels entry: the decals placed from the read-back rows.
    TMap<int32, TUniquePtr<FLiberaDecalPool>> GpuDecals;
    TMap<int32, TUniquePtr<FLiberaLightCard>> GpuLights; // #150 GPU Light Renderers, by the same index
    TMap<int32, int32> GpuDecalCounts; // how many of each pool show the newest rows
    ~FInstance()
    {
        // All engine lights leave the scene before the first one waits for the render thread.
        for (auto& batch : CpuDraws)
            if (batch.Light.Engine) batch.Light.Engine->Remove();
        for (auto& lights : GpuLights)
            if (lights.Value && lights.Value->Engine) lights.Value->Engine->Remove();
        for (auto& runtime : Gpu) runtime->Stop(); // all, before the first one goes
    }
};
// #146/#185: the scope's quality / LOD tokens as the GPU runtime takes them (by entry); #262 each instance its own.
inline TArray<uint32> LodTokenValues(const TSharedPtr<LiberaLodViews::FScope>& lod)
{
    auto values = TArray<uint32>{};
    if (lod)
        for (const auto& token : lod->Tokens) values.Add(token.PrimIDValue);
    return values;
}
// #262: a renderer's placement as one instance draws it: the instance's LOD tokens and anchor (the definition's
// placement carries the template's, which no primitive uses).
inline FLiberaDrawPlacement InstancePlacement(const FLiberaDrawPlacement& placement, const FInstance& instance)
{
    auto result = placement;
    result.Anchor = instance.Anchor;
    result.LodToken = LiberaLodViews::Token(instance.Lod, placement.LodEntry);
    // A LOD Fade group's copy already carries the instance's own variant token (FadeToken(instance.Lod, ...)).
    const auto templateFade = LiberaLodViews::FadeToken(instance.Definition ? instance.Definition->Lod : nullptr,
        placement.LodEntry, 0);
    if (placement.FadeToken.PrimIDValue == templateFade.PrimIDValue)
        result.FadeToken = LiberaLodViews::FadeToken(instance.Lod, placement.LodEntry, 0);
    result.Views = LiberaDrawViews::Filter(); // #285: the view being built
    return result;
}

// The runtime of a definition's particle program (GpuIndex counts those; the instance's runtimes put fluids first).
FLiberaGpuEffectRuntime* GpuModelRuntime(const FInstance& instance, int32 gpuIndex);
TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe> MakeGpuSurface(const FDefinition::FGpuModel& model,
    const FLiberaGpuEffectRuntime& runtime, ERHIFeatureLevel::Type featureLevel);
}
using namespace LiberaSpawnableRender;

struct FLiberaSpawnableRenderState::FImpl
{
    FLiberaEffectPlay& Owner;
    TMap<FGuid, TUniquePtr<FDefinition>> Definitions;
    TArray<TUniquePtr<FInstance>> Instances;
    // Non-owning index of the runtimes pinned by Instances. One registry for
    // this effect's existing Host; never another Host per system or renderer.
    TMap<FLiberaScopedGpuKey, FLiberaGpuEffectRuntime*> GpuScopes;
    // What the GPU systems do in a frame: made by Core in StageUpdate, run by the render thread (FLiberaGpuEffectRuntime::SubmitFrame), which
    // may hold a frame longer than this object lives.
    std::shared_ptr<liberafx::gpu::GpuFrames> GpuFrames = std::make_shared<liberafx::gpu::GpuFrames>();
    bool bGpuAdmissionClosed = false;
    uint64 GpuHostGeneration = 0; // Runtime boundary only, never a saved UUID.
    ELiberaRuntimeResult Failure = ELiberaRuntimeResult::InvalidValueType;
    explicit FImpl(FLiberaEffectPlay& owner) : Owner(owner) {}
    bool TakeProceduralMemory(FInstance& instance); // of the one sum of the effect, which its host has
    FString EffectName() const; // for such a text
    // #300: only a project that is not cooked can say that a package's parameters do not fit.
    static FString WrongParameters(const liberafx::draw::MaterialParameters& parameters)
    {
        auto* editor = ILiberaEditorServices::Get();
        return editor ? editor->CheckParameters(parameters) : FString{};
    }
    bool Fail(const FString& message, ELiberaRuntimeResult result = ELiberaRuntimeResult::InvalidValueType);
    bool Takes(UMaterialInterface* material, const FMaterialParameterInfo& parameter, const FString& kind); // #647: else it fails and names the parameter
    // #285 (LiberaSpawnableRenderCpuModelsGpu.cpp, drawing.md): a draw on an instanced primitive (sprite, model) whose
    // material lacks "Used with Instanced Static Meshes" is not drawn: draw.NotDrawn gets the material and the fix, warned
    // once and listed in NotDrawn (statistics). The flag is read, never set. True when every material allows it.
    bool CheckInstancedUsage(FDraw& draw, const TCHAR* what);
    TArray<FString> NotDrawn;
    TArray<FString> Unmerged; // #300: Core's draw::Draw::unmerged of every scope (statistics)
    TArray<TPair<std::string, uint32>> PlainSlots; // #647: the slots of models without a material

    bool ValidateGpuScope(const FInstance& instance, bool registered = true);

    bool RegisterGpuScope(const FInstance& instance);

    void RetireScope(FGuid container, int64 instance);

    bool ReconcileGpuScopes();

    template<class T> T* Resolve(const FString& identity, ELiberaPackageResourceKind kind,
        bool bAllowPackageOverride = true)
    {
        for (const auto& binding : Owner.AssetBindings)
            if (binding.Identity == identity) return Cast<T>(binding.Asset);
        if (bAllowPackageOverride && Owner.Package)
            if (auto* asset = Owner.Package->FindResourceOverride(identity, kind))
                return Cast<T>(asset);
        if (Owner.Package)
            if (auto* asset = Cast<T>(Owner.Package->FindNamedResource(identity))) return asset;
        if (!FPackageName::IsValidObjectPath(identity)) return nullptr;
        return LoadObject<T>(nullptr, *identity);
    }

    TStrongObjectPtr<UTexture2D> WhiteTexel;
    // One white texel (shared): the texture of a built-in sprite or decal, which draws its quad or box in the colour.
    UTexture2D* MakeWhiteTexture();

    // #391: LIBERA FX's Feature Level of the renderer in use for the package; what is off at it is not made. 0: none.
    uint32 FeatureLevel = 0;
    std::vector<std::array<std::uint8_t, 16>> Off; // GPU particles and fluids that are off at it

    // #139: a scope's render configuration arrives as Core's draw descriptions (liberafx::draw::describeRender); the
    // readers below only resolve engine assets, check material parameters and pick engine materials.
    bool ReadDraws(const liberafx::host::EffectPlan& plan, std::size_t scope, FDefinition& definition); // scope: as EffectPlan
    // A model a renderer draws: its StaticMesh, slot materials, parameter inputs and textures.
    bool ReadModel(const liberafx::draw::Model& model, const FGuid& id, FDraw& draw);
    // Its materials, inputs and textures without the mesh asset (#380): draw.Materials has one entry for each slot, with the
    // mesh's own material or, for a Procedural Model, none.
    bool ReadModelMaterials(const liberafx::draw::Model& model, FDraw& draw);
    // The Engine Material of a sprite (instanced-mesh usage, built-in default fallback) or a metaball: slot 0, its
    // textures and parameter inputs.
    bool ReadEngineMaterial(const std::vector<liberafx::draw::MaterialSlot>& materials,
        const std::vector<liberafx::draw::Texture>& textures, const std::vector<liberafx::draw::Input>& inputs,
        bool sprite, FDraw& material);

    // #139: a scope's GPU work arrives as Core's GPU payload (liberafx::gpu_payload::readGpuPayload over the scope's
    // GPU containers, program manifest and render configuration); this only creates the engine assets and draws.
    // What this renderer cannot run, for one warning.
    bool bGpuParticlesLeftOut = false, bFluidsLeftOut = false;
    bool ReadGpu(const liberafx::host::EffectPlan& plan, std::size_t scope, FDefinition& definition, FGuid container);
    // A GPU renderer binding as its engine draw (sprite quad, model or metaball surface) of program gpuIndex.
    bool ReadGpuRenderer(const liberafx::gpu_payload::Renderer& renderer, uint32 particleLayout, int32 gpuIndex, FDefinition& definition);

    bool ReadGpuDrawTransform(const FDefinition& definition, FGuid nodeId,
        FGuid container, int64 instance,
        FMatrix44f& matrix, bool& connected);
    // Core makes the steps of this runtime from now on. index: of its program or fluid in GpuPayload.
    bool JoinHost(const FInstance& instance, FLiberaGpuEffectRuntime& runtime, uint32 index);
    // #262 (instance-matrix.md): where the Instance Matrix has a Spawnable instance, in host world.
    void ReadAnchor(FInstance& instance) const;
    FLiberaHostAccess Host(const FInstance& instance) const { return Owner.AccessHost(instance.Container, instance.Id); }
    // #515: whether a Paused pin can hold the instance, and what stands still.
    liberafx::ScopePause ReadPause(const FInstance& instance) const
    {
        const auto host = Host(instance);
        return host ? host->scopePause(host.Scope) : liberafx::ScopePause{};
    }
    // The four rows of a Draw Matrix into the columns of matrix. False: a row is no finite FloatX4.
    bool ReadDrawRows(const FInstance& instance, const TArray<FGuid>& rows, FMatrix& matrix) const;
    // The particles [0, count) of a CPU system for a Render Graph; custom takes customStride numbers for each.
    bool ReadParticles(const FInstance& instance, const FGuid& system, int32 count, liberafx::RenderParticle* particles, double* custom,
        int32 customStride) const;
    // #231 (quality-lod.md §8.1): a GPU Particle that is set to Stop and off at the host's quality tier is skipped and cleared.
    bool IsGpuSystemStopped(const FInstance& instance, const FGuid& node) const;
    bool Spawn(FGuid container, int64 id, double time, uint64 seed);

    bool ReadCpuModel(const liberafx::draw::Draw& description, const FDefinition& definition, FCpuParticleDraw& draw);
    bool ReadProceduralModelMaster(const FDefinition& definition, FCpuParticleDraw& draw);
    void ConfigureCpuModelOnGpu(const liberafx::draw::Draw& description, FCpuParticleDraw& draw);
    bool UpdateCpuProceduralModel(const FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch);
    bool UpdateProceduralModelMaterial(const FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch, int32 slots);
    bool SpawnCpuModel(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    bool MakeModelMaterials(const FDraw& draw, TArray<TStrongObjectPtr<UMaterialInterface>>& materials);
    // CPU Sprite Renderer: quad instances drawn with its material (LiberaSpawnableRenderCpuSprites.cpp).
    bool ReadCpuSprite(const liberafx::draw::Draw& description, const FDefinition& definition, FCpuParticleDraw& draw);
    // The material a sprite quad draws with (CPU and GPU sprites); procedural: the Procedural Material id or empty.
    bool ReadSpriteMaterialChoice(const FString& material, const FString& procedural,
        const std::vector<liberafx::draw::MaterialSlot>& materials, const std::vector<liberafx::draw::Texture>& textures,
        const std::vector<liberafx::draw::Input>& inputs, const FDefinition& definition, FCpuParticleDraw& draw);
    // particleValues: what ParticleValuesEnabled is from the start. isChangedLater: the caller sets more on it, so no other draw may have it.
    UMaterialInstanceDynamic* MakeSpriteMaterial(const FCpuParticleDraw& system, TOptional<float> particleValues = {}, bool isChangedLater = false);
    // LiberaSharedMaterials::Share; the effect's asset keeps the material for its next play. Not one that may be of a component's own assets.
    UMaterialInstanceDynamic* ShareMaterial(const LiberaSharedMaterials::FValues& values);
    static void AddMaterialValues(const FDraw& draw, int32 slot, LiberaSharedMaterials::FValues& values);
    // #300: nothing sets this renderer's material after it is made (no pixel program, no animated parameter), so every
    // effect of the template draws with one instance (LiberaSharedMaterials).
    static bool HasConstantMaterial(const FCpuParticleDraw& system)
    {
        return system.ProceduralMaterial.IsEmpty() && !system.SpriteMaterial.Inputs.ContainsByPredicate(
            [](const auto& input) { return input.bMaterial && input.Source.IsValid(); });
    }
    // #394: whether this draw's Procedural Material reads its particle values texture. The slot pass always has it.
    bool NeedsParticleValues(const FInstance& instance, const FCpuParticleDraw& system) const;
    bool SpawnCpuSprite(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    // One CPU particle draw's batch (materials, evaluator, generated textures); #249 also for a LOD Fade variant.
    bool SpawnCpuBatch(FInstance& instance, const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    bool UpdateCpuSprite(FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch, int32 count);
    bool UpdateCpuSpriteOnGpu(FInstance& instance, const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch,
        int32 count, const double context[16], const double view[16], const double projection[4], bool visible);
    // #285 stage 2 (LiberaSpawnableRenderCpuModelsGpu.cpp): a CPU Model Renderer through the GPU chain, as instances.
    // #265: whether a CPU sprite or model joins the draw batches of its world, and handing it over
    // (LiberaSpawnableRenderDrawBatch.cpp; the caller sets mesh, materials and values of the member).
    bool JoinsDrawBatch(const FCpuParticleDraw& system) const;
    void SubmitToDrawBatch(const FCpuParticleDraw& system, const TSharedRef<FLiberaCpuSpriteBatchMember>& member,
        const TSharedRef<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>& frame, const FLiberaDrawPlacement& placement,
        bool visible, double reachEstimate) const;
    bool UpdateCpuModelOnGpu(FInstance& instance, const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch,
        int32 count, const double context[16], const double view[16], const double projection[4], bool visible);
    // Whether a model draw takes the GPU chain (a GPU form, not a Procedural Model, Libera.CpuModels.Gpu on).
    bool CpuModelOnGpu(const FCpuParticleDraw& system);
    // #394: the preparation that FInstance::Prepared must be of; 0 is none. A new number drops what was prepared before.
    uint64 Preparation = 1;
    // #285: the packed particles of the CPU draw being built per view: read once, used by each of its views.
    TOptional<FPreparedCpuSprite> PerViewPacked;
    TUniquePtr<liberafx::CpuSpritePreparer> Preparer; // of the draws that are packed alone
    bool DescribeCpuSprite(const liberafx::SpawnableHost& host, const FInstance& instance, const FCpuParticleDraw& system,
        const LiberaCpuParticleRendering::FBatch& batch, int32 count, const double* context, float localTime, FPreparedCpuSprite& out,
        liberafx::CpuSpritePrepareDraw& draw, FString& error) const;
    bool PackCpuSprite(liberafx::SpawnableHost& host, const FInstance& instance, const FCpuParticleDraw& system,
        const LiberaCpuParticleRendering::FBatch& batch, int32 count, const double* context, float localTime, FPreparedCpuSprite& out,
        FString& error);
    void CollectCpuSprites(const liberafx::SpawnableHost& host, FLiberaPrepareDraws& draws);
    // #285 (LiberaSpawnableRenderCpuModelsGpu.cpp): a GPU chain frame from packed particles (moved out of it): the view,
    // draw context, basis and origin, the position box with the mesh box, projection, Draw scale, quality and LOD Fade.
    bool MakeCpuGpuFrame(const FInstance& instance, const FCpuParticleDraw& system, int32 count, FPreparedCpuSprite& packed,
        const double context[16], const double view[16], const double projection[4], FLiberaGpuCpuSpriteFrame& frame) const;
    // #573: which particles the draw's count live ones are (SpawnableHost::cpuParticlePlaces). False and empty: no material of the draw has a
    // velocity, or no view asks for it.
    bool ReadPlaces(const FInstance& instance, const FCpuParticleDraw& system, const LiberaCpuParticleRendering::FBatch& batch, int32 count,
        TArray<liberafx::CpuParticlePlace>& places) const;
    // The camera sprites face: the effect's camera override, the player camera, or the editor viewport.
    // The camera that draws this effect: location, rotation and its host projection (#124, Unreal units).
    // #128: the camera of a scope's Render View (LiberaReadRenderCamera).
    bool ReadRenderCamera(FVector& location, FQuat& rotation, FVector4d& projection, FName view = FName(TEXT("Game"))) const;
    // The camera as the Render Graph reads it: the effect-space view (columns Right, Up, Forward, Position) and
    // projection; identity and the default projection without a camera. False when the conversion fails.
    bool ReadRenderGraphView(double view[16], double projection[4], FName renderView = FName(TEXT("Game"))) const;
    bool SpawnGpuModels(FInstance& instance);
    // #181: (re)creates the instanced primitive of a GPU Model entry drawing a Procedural Model with mesh.
    // #249: the primitive of one more group of views for a GPU model entry (its mesh, materials and placement with the
    // group's FadeToken).
    // #285 (quality-lod.md §8.2.9): whether a draw's material reads LOD Fade, and the value its primitives hold for the
    // group of views being built.
    bool MaterialReadsLodFade(const FInstance& instance, int32 entry, const FCpuParticleDraw& system, const FDraw& model) const;
    void SetMaterialLodFade(const FInstance& instance, int32 entry, LiberaCpuParticleRendering::FBatch& drawn) const;
    bool CreateGpuFadeVariant(FInstance& instance, int32 index, int32 variant, FInstance::FGpuFadeVariant& out);
    bool CreateGpuProceduralModel(FInstance& instance, int32 index, UStaticMesh* mesh);
    bool ReadGpuTopologyMaterial(const liberafx::gpu_payload::TopologyDraw& draw, int32 gpuIndex, int32 topologyIndex,
        FDefinition& definition);
    void WriteGpuModels();
    // #413 (LiberaSpawnableRenderDrawBoxes.cpp): where a renderer's draws are, seen from its Bounds; false when nothing measures.
    bool DrawBoxPlace(const FInstance& instance, const FLiberaDrawPlacement& placement, int32 gpuIndex, const FString& renderer,
        FLiberaGpuDrawBoxPlace& out) const;
    bool ModelBoxPlace(const FInstance& instance, int32 index, FLiberaGpuDrawBoxPlace& out) const;
    void PlaceStripBoxes(const FInstance& instance);
    // A model's Material pin inputs wired to graph values: this instance's source values, every frame.
    // #574: a wired material input's value in the scope (ribbon_adapter::readInputValue, the rule of every renderer) into its material.
    bool ApplyMaterialInput(const FInstance& instance, const FInput& input, UMaterialInstanceDynamic& material, const TCHAR* what);
    bool UpdateModelMaterialInputs(const FInstance& instance, const FDraw& draw,
        const TArray<TStrongObjectPtr<UMaterialInterface>>& materials);
    bool UpdateCpuModel(FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch, int32 count);
    // CPU Metaball Renderer (LiberaSpawnableRenderCpuMetaballs.cpp).
    bool ReadCpuMetaball(const liberafx::draw::Draw& description, const FDefinition& definition, FCpuParticleDraw& draw);
    bool ReadMetaballProcedural(const FDefinition& definition, FCpuParticleDraw& draw);
    bool SpawnCpuMetaball(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    UMaterialInstanceDynamic* MakeMetaballMaterial(const FCpuParticleDraw& system);
    bool UpdateCpuMetaball(FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch, int32 count);
    // #499: the surface built last in the scope being updated, for the next renderer with the same balls.
    liberafx::metaball::SurfaceMemory LastMetaballFrom;
    liberafx::metaball::Mesh LastMetaball;
    // #171 CPU Decal Renderer (LiberaSpawnableRenderCpuDecals.cpp).
    bool ReadCpuDecal(const liberafx::draw::Draw& description, FCpuParticleDraw& draw);
    bool SpawnCpuDecal(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    bool UpdateCpuDecal(FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch, int32 count);
    // #150 CPU Light Renderer (LiberaSpawnableRenderCpuLights.cpp).
    bool ReadCpuLight(const liberafx::draw::Draw& description, FCpuParticleDraw& draw);
    bool SpawnCpuLight(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    bool UpdateCpuLight(FInstance& instance, const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    // #302 a project's own renderer (LiberaSpawnableRenderProject.cpp).
    bool ReadCpuProject(const liberafx::draw::Draw& description, FCpuParticleDraw& draw);
    bool SpawnCpuProject(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    bool UpdateCpuProject(FInstance& instance, const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    static int32 MissingDraws(const FDefinition& definition, TArray<const liberafx::draw::ProjectRenderer*>* each = nullptr);
    // For a draw that is made once for every view (lights, a project's renderer): a Render Graph that reads the camera follows one, as a
    // decal's. What Read gives points into this object.
    struct FHostView
    {
        std::array<double, 16> Matrix{};
        std::array<double, 4> Projection{};
        liberafx::draw::RendererFrameView Read(const FImpl& state, const FInstance& instance, const FCpuParticleDraw& system);
    };
    static liberafx::SpawnableScope ScopeOf(const FInstance& instance);
    // The same for GPU particles, by index of Definition->GpuModels.
    bool SpawnGpuLights(FInstance& instance, int32 index, const FDefinition::FGpuModel& model);
    bool UpdateGpuLights(FInstance& instance, int32 index, FLiberaGpuEffectRuntime& runtime, bool visible, const FMatrix& inverseView,
        const FVector& origin, const FVector4d& projection);
    // The decal material of a decal card (CPU or GPU): an instance of its Engine Material, or of the engine's default.
    UMaterialInstanceDynamic* MakeDecalMaterial(const FCpuParticleDraw& system);
    // One decal box (effect space, row-major 4x4: columns the axes times the size in metres, then the centre) as decal
    // `index` of pool; false when the transform is not finite. A box without depth or width hides the decal.
    bool PlaceDecal(FLiberaDecalPool& pool, int32 index, const liberafx::decal::Box& box, UMaterialInterface* material);
    // #175 a GPU Decal Renderer: the newest read-back rows of the entry's step as decals, then this frame's request.
    void UpdateGpuDecals(FInstance& instance, int32 index, FLiberaGpuEffectRuntime& runtime, bool visible,
        const FMatrix& inverseView, const FVector& origin, const FVector4d& projection);
    TArray<float> ReadbackRows; // of the GPU decals or engine lights that are placed just now; kept for the next

    // #112 render targets (LiberaSpawnableRenderTargets.cpp): the renderer's Target slot (None = Framebuffer; a slot
    // the project does not define fails the load), the world's handle for a slot, and the per-frame submissions of CPU and
    // GPU sprites.
    bool ReadRenderTarget(const liberafx::draw::Target& target, FName& slot, int8* blend = nullptr);
    // #130 / #133: a renderer's draw order and bounds, in the scope's Render View.
    bool ReadPlacement(const liberafx::draw::Target& target, const std::optional<liberafx::draw::Bounds>& bounds,
        const FDefinition& definition, FLiberaDrawPlacement& placement);
    TUniquePtr<FLiberaRenderTargetHandle> MakeRenderTargetHandle(FName slot, int8 blend, const FLiberaDrawPlacement& placement) const;
    void SubmitCpuSpriteTarget(FInstance& instance, const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch,
        const FVector& origin, bool visible);
    // A CPU sprite's Procedural Material binding for its slot draw (its program, particle values and extra texture).
    void SubmitCpuSpriteTargetMaterial(FInstance& instance, const FCpuParticleDraw& system,
        const LiberaCpuParticleRendering::FBatch& batch, FLiberaRenderTargetMaterial& material);
    void SubmitGpuSpriteTarget(FInstance& instance, int32 index, bool visible);

    // #135 visibility skip (docs/design/sort-order.md §4): one tracker per component, one key per renderer card.
    // VisibilityPreviousTime is the world time of the previous frame (what the renderer stamps on drawn primitives), VisibilitySeenTime
    // the time a primitive in view carries at least: earlier while the render thread is behind (#570).
    liberafx::visibility::DrawVisibilityTracker Visibility;
    // #399: children of GPU Event Points that had no room, over all GPU systems since playback began.
    TSharedPtr<std::atomic<uint64>, ESPMode::ThreadSafe> EventSpawnDrops = MakeShared<std::atomic<uint64>, ESPMode::ThreadSafe>(uint64(0));
    double VisibilityPreviousTime = -1, VisibilityTime = -1, VisibilitySeenTime = -1;
    void BeginVisibilityFrame();
    static uint64 VisibilityKey(const FInstance& instance, const FGuid& renderer, uint32 kind);
    // lodEntry: the card's quality/LOD entry (#236; kLbNoLevels = every tier and distance).
    bool ShouldBuildDraw(const FInstance& instance, const FGuid& renderer, uint32 kind, float lastRenderTimeOnScreen,
        bool alwaysSeen, int32 lodEntry);
    static float LastRenderTime(const LiberaCpuParticleRendering::FBatch& batch);
    // #233 (quality-lod.md §8.3): the shared world's budget hides this effect: it simulates and draws nothing, like a
    // hidden actor.
    bool BudgetHidden() const;
    bool Shown() const { return !BudgetHidden() && !Owner.IsHidden(); }
    void FillVisibility(const FInstance& instance, const FGuid& renderer, uint32 kind, FLiberaNativePrimitiveSortInfo& info) const;
    bool StageUpdate(double time);
    bool MakeGpuFrame(liberafx::SpawnableHost& host); // after every source has its place
    void IssueGpuFrame(bool onlySteps);

    bool Update(double time, bool onlySteps)
    {
        {
            const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Stage);
            ON_SCOPE_EXIT { ++Preparation; }; // #256: what the update did not take is stale
            if (!StageUpdate(time)) return false;
        }
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::Issue);
        IssueGpuFrame(onlySteps);
        return true;
    }
};
