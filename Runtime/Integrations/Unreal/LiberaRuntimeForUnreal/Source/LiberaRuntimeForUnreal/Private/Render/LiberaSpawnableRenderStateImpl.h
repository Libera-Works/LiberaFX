// FLiberaSpawnableRenderState::FImpl (private): render definitions and instances of a Spawnable
// package. Methods: LiberaSpawnableRenderState.cpp (public API, scopes, failure),
// LiberaSpawnableRenderDraws.cpp, LiberaSpawnableRenderGpu.cpp, LiberaSpawnableRenderSpawn.cpp,
// LiberaSpawnableRenderUpdate.cpp.
#pragma once
#include "LiberaSpawnableRenderState.h"
#include "LiberaScopedGpuKey.h"
#include "LiberaMixedGpuScene.h"
#include "LiberaGpuScopeRetirement.h"
#include "LiberaGpuFrameBoundary.h"
#include "LiberaParticleSpriteData.h"
#include "LiberaDebugDrawScope.h"
#include "LiberaRibbonRenderer.h"
#include "LiberaProceduralScope.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralGpu.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaDrawPlacement.h"
#include "LiberaRenderTargetRegistry.h"
#include "Render/LiberaRenderViewTokens.h"
#include "liberafx/LbDrawVisibility.h"
#include "liberafx/LbDrawDescription.h"
#include "Misc/Base64.h"
#include "Materials/Material.h"

#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuMetaballSurface.h"
#include "LiberaFluid2DJson.h"
#include "LiberaFluid3DJson.h"
#include "liberafx/gpu/LbFluid2D.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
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
#if WITH_EDITOR
#include "LevelEditorViewport.h"
#endif
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/Package.h"
#include "liberafx/LbSceneBindings.h"
#include "LiberaSpriteCompositionRender.h"
#include "liberafx/LbSpawnablePackage.h"
#include <algorithm>
#include "liberafx/LbRenderMath.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbRenderGraph.h"
#include "Render/LiberaCameraProjection.h"
#include "Transport/LiberaQualityContext.h"
#include "liberafx/LbMetaballMesher.h"
#include "liberafx/procedural/LbParticleMaterial.h"

// #109: Scalability / Quality Tier in a CPU Render Graph follow the live tier. Called on the game thread next to
// setContext/setView; a tier that is not Known (or a failed read) reaches the graph as High.
inline liberafx::Result SetLiberaRenderGraphQuality(liberafx::RenderGraphEvaluator& evaluator)
{
    auto snapshot = liberafx::HostQualitySnapshot{};
    ReadLiberaQualitySnapshot(GFrameCounter, snapshot);
    return evaluator.setQuality(snapshot);
}

namespace LiberaCpuParticleRendering
{
struct FBatch
{
    TMap<uint32,TUniquePtr<FBatch>> Frames;
    TStrongObjectPtr<UMaterialInstanceDynamic> Material;
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> Primitive;
    TArray<FTransform> Transforms;
    // CPU sprites: one quad instance matrix per particle part (parts may shear).
    TArray<FMatrix> Matrices;
    TArray<float> SpriteChannels;
    TArray<FLinearColor> Colors;
    TArray<LiberaParticleMaterialValues> ParticleValues;
    TArray<float> ExtraValues;
    TArray<float> ExtraReadBatch;
    uint32 ExtraCount = 0;
    TStrongObjectPtr<UTexture2D> ExtraTexture;
    TStrongObjectPtr<UTexture2D> ParticleValuesTexture;
    // #112: a sprite renderer under a Render Texture target submits its quads to the world's slot instead of a
    // primitive (null when the world has no render targets: such renderers draw nothing).
    TUniquePtr<FLiberaRenderTargetHandle> RenderTarget;
    // A CPU Model Renderer's slot materials (instances where it sets parameters or textures).
    TArray<TStrongObjectPtr<UMaterialInterface>> ModelMaterials;
    std::shared_ptr<liberafx::RenderGraphEvaluator> ModelEvaluator;
    // CPU Metaball Renderer: dynamic Marching Cubes mesh. The upload arrays and their fence come before the
    // primitive so they are destroyed after it: the primitive's destructor removes it and waits for the
    // render thread, which may still be swapping these arrays into the proxy.
    FRenderCommandFence MetaballFence;
    TArray<FDynamicMeshVertex> MetaballVertices;
    TArray<uint32> MetaballIndices;
    TStrongObjectPtr<UMaterialInterface> MetaballMaterial;
    TUniquePtr<FLiberaNativeRibbonPrimitive> MetaballPrimitive;
};
inline bool UploadMaterialValues(FBatch& batch)
{
    using namespace liberafx::procedural;
    const auto rows = static_cast<int32>(particleMaterialRows(batch.ParticleValues.Num()));
    if (rows == 0)
    {
        return true;
    }
    const auto byteCount = kLbParticleMaterialWidth * rows * 16;
    if (!batch.ParticleValuesTexture.IsValid() || batch.ParticleValuesTexture->GetSizeY() != rows)
    {
        auto* texture = UTexture2D::CreateTransient(kLbParticleMaterialWidth, rows, PF_A32B32G32R32F);
        if (!texture)
        {
            return false;
        }
        texture->SRGB = false; texture->Filter = TF_Nearest; texture->AddressX = texture->AddressY = TA_Clamp;
        auto& mip = texture->GetPlatformData()->Mips[0]; auto* pixels = mip.BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memzero(pixels, byteCount); FMemory::Memcpy(pixels, batch.ParticleValues.GetData(), batch.ParticleValues.Num() * sizeof(LiberaParticleMaterialValues));
        mip.BulkData.Unlock(); texture->UpdateResource(); batch.ParticleValuesTexture.Reset(texture);
    }
    else
    {
        auto* bytes = new uint8[byteCount]{};
        FMemory::Memcpy(bytes, batch.ParticleValues.GetData(), batch.ParticleValues.Num() * sizeof(LiberaParticleMaterialValues));
        auto* region = new FUpdateTextureRegion2D(0, 0, 0, 0, kLbParticleMaterialWidth, rows);
        batch.ParticleValuesTexture->UpdateTextureRegions(0, 1, region, kLbParticleMaterialWidth * 16, 16, bytes,
            [](uint8* data, const FUpdateTextureRegion2D* regions) { delete[] data; delete regions; });
    }
    batch.Material->SetTextureParameterValue(TEXT("ParticleValues"), batch.ParticleValuesTexture.Get());
    batch.Material->SetScalarParameterValue(TEXT("ParticleExtraCount"), batch.ExtraCount);
    if (batch.ExtraCount)
    {
        const auto layout = particleCustomTextureLayout(batch.ParticleValues.Num(), batch.ExtraCount, GMaxTextureDimensions);
        if (!layout || layout.width * layout.height * 16 > MAX_int32 || layout.floats != static_cast<SIZE_T>(batch.ExtraValues.Num())) return false;
        const auto extraBytes = layout.width * layout.height * 16;
        if (!batch.ExtraTexture.IsValid() || batch.ExtraTexture->GetSizeX() != layout.width || batch.ExtraTexture->GetSizeY() != layout.height)
        {
            auto* texture = UTexture2D::CreateTransient(layout.width, layout.height, PF_A32B32G32R32F);
            if (!texture) return false;
            texture->SRGB = false; texture->Filter = TF_Nearest; texture->AddressX = texture->AddressY = TA_Clamp;
            auto& mip = texture->GetPlatformData()->Mips[0]; auto* pixels = mip.BulkData.Lock(LOCK_READ_WRITE);
            FMemory::Memzero(pixels, extraBytes); FMemory::Memcpy(pixels, batch.ExtraValues.GetData(), layout.floats * sizeof(float));
            mip.BulkData.Unlock(); texture->UpdateResource(); batch.ExtraTexture.Reset(texture);
        }
        else
        {
            auto* pixels = new uint8[extraBytes]{};
            FMemory::Memcpy(pixels, batch.ExtraValues.GetData(), layout.floats * sizeof(float));
            auto* region = new FUpdateTextureRegion2D(0, 0, 0, 0, layout.width, layout.height);
            batch.ExtraTexture->UpdateTextureRegions(0, 1, region, layout.width * 16, 16, pixels,
                [](uint8* data, const FUpdateTextureRegion2D* regions) { delete[] data; delete regions; });
        }
        batch.Material->SetTextureParameterValue(TEXT("ParticleExtraValues"), batch.ExtraTexture.Get());
        batch.Material->SetScalarParameterValue(TEXT("ParticleExtraWidth"), layout.width);
    }
    return true;
}
template<class Batch, class Visit> void ForEach(Batch& batch, Visit visit)
{
    visit(batch);
    for (auto& pair : batch.Frames) visit(*pair.Value);
}

}

namespace LiberaOpaqueBatching
{
inline auto HasSafePositiveInstanceTransform(const FTransform& worldTransform,
    const FTransform& primitiveTransform) -> bool
{
    const auto worldMatrix = worldTransform.ToMatrixWithScale();
    const auto relativeTransform = worldTransform.GetRelativeTransform(primitiveTransform);
    const auto relativeMatrix = relativeTransform.ToMatrixWithScale();
    const auto worldDeterminant = worldMatrix.Determinant();
    const auto relativeDeterminant = relativeMatrix.Determinant();
    return !worldMatrix.ContainsNaN() && !relativeMatrix.ContainsNaN() &&
        liberafx::hasSafePositiveDeterminant(worldDeterminant, relativeDeterminant);
}
}

namespace LiberaSpawnableRender {
inline auto Text(const std::vector<std::uint8_t>& bytes) -> FString
{
    if (bytes.empty()) return {};
    auto converted = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.data()), bytes.size());
    return FString(converted.Length(), converted.Get());
}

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

inline bool Integer(const TSharedPtr<FJsonObject>& object, const TCHAR* name, int32& value)
{
    auto number = double{};
    if (!object->TryGetNumberField(name, number) || !FMath::IsFinite(number) ||
        number < MIN_int32 || number > MAX_int32 || FMath::FloorToDouble(number) != number) return false;
    value = static_cast<int32>(number);
    return true;
}

inline bool ReadFluid2DFloat(const TSharedPtr<FJsonObject>& object, const TCHAR* name, float& value)
{
    auto number = double{};
    if (!object->TryGetNumberField(name, number) || !FMath::IsFinite(number) ||
        number < -double(MAX_flt) || number > double(MAX_flt)) return false;
    value = static_cast<float>(number);
    return FMath::IsFinite(value);
}

inline bool ReadFluid2DUint(const TSharedPtr<FJsonObject>& object, const TCHAR* name,
    uint32 minimum, uint32 maximum, uint32& value)
{
    auto number = double{};
    if (!object->TryGetNumberField(name, number) || !FMath::IsFinite(number) ||
        number < minimum || number > maximum || FMath::FloorToDouble(number) != number) return false;
    value = static_cast<uint32>(number);
    return true;
}

inline bool ReadFluid2DSettings(const TSharedPtr<FJsonObject>& object,
    liberafx::gpu::Fluid2DSettings& settings, const TArray<int32>* worldFieldIndices = nullptr)
{
    using namespace liberafx::gpu;
    if (!LiberaReadFluidModelProperties(object, settings, worldFieldIndices))
    {
        return false;
    }

    settings.vorticity = 0;
    return ReadFluid2DUint(object, TEXT("version"), 1, 1, settings.version) &&
        ReadFluid2DUint(object, TEXT("width"), 8, 1024, settings.width) &&
        ReadFluid2DUint(object, TEXT("height"), 8, 1024, settings.height) &&
        ReadFluid2DFloat(object, TEXT("domainWidth"), settings.domainWidth) &&
        ReadFluid2DFloat(object, TEXT("domainHeight"), settings.domainHeight) &&
        ReadFluid2DUint(object, TEXT("pressureIterations"), 1, 128, settings.pressureIterations) &&
        ReadFluid2DFloat(object, TEXT("maximumStep"), settings.maximumStep) &&
        ReadFluid2DUint(object, TEXT("maximumSubsteps"), 1, 64, settings.maximumSubsteps) &&
        ReadFluid2DFloat(object, TEXT("velocityDissipation"), settings.velocityDissipation) &&
        ReadFluid2DFloat(object, TEXT("densityDissipation"), settings.densityDissipation) &&
        object->TryGetBoolField(TEXT("sourceEnabled"), settings.sourceEnabled) &&
        ReadFluid2DFloat(object, TEXT("sourceX"), settings.sourceX) &&
        ReadFluid2DFloat(object, TEXT("sourceY"), settings.sourceY) &&
        ReadFluid2DFloat(object, TEXT("sourceRadius"), settings.sourceRadius) &&
        ReadFluid2DFloat(object, TEXT("sourceDensity"), settings.sourceDensity) &&
        ReadFluid2DFloat(object, TEXT("sourceVelocityX"), settings.sourceVelocityX) &&
        ReadFluid2DFloat(object, TEXT("sourceVelocityY"), settings.sourceVelocityY) &&
        ReadFluid2DFloat(object, TEXT("buoyancy"), settings.buoyancy) &&
        ReadFluid2DFloat(object, TEXT("colorR"), settings.colorR) &&
        ReadFluid2DFloat(object, TEXT("colorG"), settings.colorG) &&
        ReadFluid2DFloat(object, TEXT("colorB"), settings.colorB) &&
        ReadFluid2DFloat(object, TEXT("colorA"), settings.colorA) &&
        (!object->HasField(TEXT("vorticity")) || ReadFluid2DFloat(object, TEXT("vorticity"), settings.vorticity)) &&
        validFluid2DSettings(settings);
}

struct FFluidProgram
{
    FGuid NodeId;
    liberafx::gpu::Fluid2DSettings Settings;
    float SizeScale = 100;
    bool bAutomaticPlane = true;
    FLiberaGpuFluidField FluidField;
};

// Fluid 3D (docs/design/fluid-3d.md): one fluid3DPrograms entry.
struct FFluid3DProgram
{
    FGuid NodeId;
    liberafx::gpu::Fluid3DSettings Settings;
    FLiberaGpuFieldSource FieldSource;
    FLiberaGpuFluidField FluidField;
};

inline bool ReadFluid3DProgram(const TSharedPtr<FJsonObject>& object, FFluid3DProgram& program, FString& error)
{
    FString id;
    const TSharedPtr<FJsonObject>* settings = nullptr;
    TArray<int32> indices;
    if (!object || !object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, program.NodeId) ||
        !program.NodeId.IsValid() || !object->TryGetObjectField(TEXT("settings"), settings) ||
        !LiberaReadFluid3DWorldFieldIndices(object, indices) ||
        !LiberaReadFluid3DSettings(*settings, indices.IsEmpty() ? nullptr : &indices, program.Settings))
    {
        error = TEXT("Invalid Fluid3D program settings or World force lowering.");
        return false;
    }
    return LiberaReadGpuFieldSource(object, program.FieldSource, error) &&
        LiberaReadGpuFluidField(object, program.Settings.width, program.Settings.height, program.Settings.depth, program.FluidField, error);
}

inline bool ReadFluidProgram(const TSharedPtr<FJsonObject>& object, FFluidProgram& program)
{
    if (!object.IsValid() || object->Values.Num() != 3 + (object->HasField(TEXT("automaticPlane")) ? 1 : 0) +
        (object->HasField(TEXT("worldFieldIndices")) ? 1 : 0) + (object->HasField(TEXT("fieldGrid")) ? 1 : 0)) return false;
    TArray<int32> indices;
    if (!LiberaReadFluidWorldFieldIndices(object, indices)) return false;
    if (object->HasField(TEXT("automaticPlane")) && !object->TryGetBoolField(TEXT("automaticPlane"), program.bAutomaticPlane)) return false;
    FString nodeId;
    FGuid parsedNodeId;
    const TSharedPtr<FJsonObject>* settings = nullptr;
    const TSharedPtr<FJsonObject>* renderer = nullptr;
    FString material;
    auto sizeScale = double{};
    if (!object->TryGetStringField(TEXT("nodeId"), nodeId) || !FGuid::Parse(nodeId, parsedNodeId) ||
        !parsedNodeId.IsValid() || !object->TryGetObjectField(TEXT("settings"), settings) ||
        !object->TryGetObjectField(TEXT("renderer"), renderer) || !renderer->IsValid() ||
        !renderer->Get()->TryGetStringField(TEXT("material"), material) ||
        !LiberaFluidMaterialMatches(*settings, material) ||
        !renderer->Get()->TryGetNumberField(TEXT("sizeScale"), sizeScale) ||
        !FMath::IsFinite(sizeScale) || sizeScale <= 0 || sizeScale > 10000 ||
        float(sizeScale) <= 0 || !ReadFluid2DSettings(*settings, program.Settings, &indices))
        return false;
    program.NodeId = parsedNodeId;
    program.SizeScale = static_cast<float>(sizeScale);
    auto error = FString{};
    return LiberaReadGpuFluidField(object, program.Settings.width, program.Settings.height, 1, program.FluidField, error);
}

inline bool Finite(const FVector4& value)
{
    for (auto index = 0; index < 4; ++index)
        if (!FMath::IsFinite(value[index]) || FMath::Abs(value[index]) > MAX_flt) return false;
    return true;
}

inline bool HasParameter(UMaterialInterface* material, const FMaterialParameterInfo& info, const FString& kind)
{
    auto infos = TArray<FMaterialParameterInfo>{};
    auto ids = TArray<FGuid>{};
    if (kind == TEXT("scalar")) material->GetAllScalarParameterInfo(infos, ids);
    else if (kind == TEXT("vector")) material->GetAllVectorParameterInfo(infos, ids);
    else if (kind == TEXT("texture")) material->GetAllTextureParameterInfo(infos, ids);
    return infos.Contains(info);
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
    bool bBillboard = false, bOpaqueBatchCandidate = false;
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
};

struct FCpuParticleDraw
{
    TArray<uint32> MaterialCustomSlots;
    bool HasSpriteAnimation = false;
    liberafx::ParticleSpriteAnimation SpriteAnimation;
    // Sprites through materials: crossfade flipbook frames; the built-in default sprite material
    // (soft dot unless a texture is bound); an Engine Material's slot, textures and inputs.
    bool bFrameBlend = false;
    bool bDefaultSprite = false;
    FDraw SpriteMaterial;
    TArray<FGuid> DrawRows;
    FGuid Id;
    float DrawScale = 1;
    bool bAdditive = false;
    TStrongObjectPtr<UStaticMesh> Mesh;
    TStrongObjectPtr<UMaterialInterface> Material;
    FString ProceduralMaterial;
    bool bCustomMaterial = false;
    // Scene identity of the slot-0 custom material; empty otherwise.
    FString MaterialIdentity;
    // #112: the render target slot of a renderer under a Render Texture target; None for the Framebuffer.
    FName TargetSlot;
    // #129: the renderer's slot blend override (ELiberaRenderTargetBlend), -1 for the slot's blend.
    int8 TargetBlend = -1;
    // #130 / #133: the renderer's draw order and bounds.
    FLiberaDrawPlacement Placement;
    // Compiled Render Graph (mandatory for every CPU renderer).
    std::shared_ptr<const liberafx::RenderGraphProgram> RenderGraph;
    // A CPU Model Renderer draws ModelDraw's mesh and materials at each particle; its Render Graph
    // output offsets of position, xAxis, yAxis, zAxis, scale and color.
    bool bModel = false;
    FDraw ModelDraw;
    // A Procedural Model drawn by the instance's procedural scope instead of ModelDraw's mesh.
    FString ProceduralModel;
    int32 ModelSlots[6]{};
    // A CPU Metaball Renderer surfaces particles as a fused Marching Cubes mesh.
    bool bMetaball = false;
    float MetaballIsoLevel = 0.5f;
    float MetaballVoxelSize = 0.1f;
    int32 MetaballMaxGridResolution = 48;
    int32 MetaballSlots[4]{};
};

struct FRibbonDraw
{
    FLiberaRibbonDefinition Definition;
    TStrongObjectPtr<UTexture> Texture;
    TStrongObjectPtr<UMaterialInterface> Material;
    TArray<TPair<FName, TStrongObjectPtr<UTexture>>> HostTextures;
};

struct FDrawBatch
{
    FString Key;
    TArray<int32> DrawIndices;
    TArray<FTransform> Transforms;
    TArray<FLinearColor> CustomData;
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> Primitive;
};

struct FGeneratedDrawTexture
{
    FGuid NodeId, ProducerNodeId;
    FMaterialParameterInfo Parameter;
    int32 Slot = 0;
    FString OutputId;
    bool bMainTexture = false;
};

// A fluid of an ancestor scope that this scope's GPU programs read (Local Field).
// Container is the Spawnable Group that owns it; invalid = the effect root.
struct FAncestorProducer
{
    FGuid NodeId;
    FGuid Container;
    bool bVolume = false;
};

struct FDefinition
{
    TSharedPtr<FLiberaProceduralDefinition> Procedural;
    FGuid ParentContainer; // invalid = the effect root (or this is the root)
    TArray<FAncestorProducer> AncestorProducers;
    // Preview-only debug draws of the render configuration (Core's descriptions, configured per instance).
    std::vector<liberafx::draw::Draw> DebugDraws;
    TArray<FDraw> Draws;
    TArray<FCpuParticleDraw> CpuParticles;
    TArray<FRibbonDraw> Ribbons;
    TArray<TStrongObjectPtr<ULiberaGpuEffectAsset>> Gpu;
    TArray<FGuid> GpuNodeIds;
    TArray<FFluidProgram> FluidPrograms;
    TArray<FFluid3DProgram> Fluid3DPrograms;
    TArray<FGeneratedDrawTexture> GeneratedDrawTextures;
    // #130: the Global Order of each Sort Group of this scope ("sortGroups"; empty = one group, Global Order 0).
    TArray<int32> SortGroups;
    // #128: the Render View this scope draws into ("renderView", Game by default) and its view token.
    FName RenderView = FName(TEXT("Game"));
    FPrimitiveComponentId RenderViewToken;
    TMap<FGuid, TArray<FGuid>> GpuDrawTransforms;
    TMap<FGuid, TArray<FGuid>> GpuEmitterTransforms;
    // #128: the six Owner Discontinuity FloatX4 rows of a GPU Particle ("gpuDiscontinuity"), uploaded as FieldMappings rows 16-21.
    TMap<FGuid, TArray<FGuid>> GpuDiscontinuity;
    TMap<FGuid, FGuid> GpuEmitterPositions;
    TMap<FGuid, TPair<FGuid, FGuid>> GpuBurstTriggers;
    TMap<FGuid, TPair<FGuid, int32>> GpuSpawnRates;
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
        // A GPU Metaball Renderer: Sprite holds its Material pin (Engine Material, Procedural Material or none).
        bool bMetaball = false;
        FCpuParticleDraw Sprite;
        // #130 / #133: the renderer binding's draw order and bounds.
        FLiberaDrawPlacement Placement;
    };
    TArray<FGpuModel> GpuModels;
    uint64 GpuBytes = 0;
};

struct FInstance
{
    TUniquePtr<FLiberaProceduralScope> Procedural;
    TUniquePtr<FLiberaDebugDrawScope> Debug;
    FGuid Container;
    int64 Id = 0;
    int64 ParentInstance = 0; // the spawning instance of the parent template (0 = the effect root)
    double Started = 0, Previous = 0;
    double GpuEmissionSeconds = 0;
    bool bGpuEmissionOpen = true;
    FTransform PresentationRootTransform = FTransform::Identity;
    bool bHasPresentationRootTransform = false;
    FDefinition* Definition = nullptr;
    TArray<TUniquePtr<FLiberaNativeMeshPrimitive>> Draws;
    TArray<FTransform> DrawLocalTransforms;
    TArray<FDrawBatch> DrawBatches;
    TArray<TArray<TStrongObjectPtr<UMaterialInstanceDynamic>>> DrawMaterials;
    TArray<LiberaCpuParticleRendering::FBatch> CpuDraws;
    TArray<TUniquePtr<FLiberaRibbonRenderer>> Ribbons;
    FLiberaRibbonHistoryScope RibbonHistory;
    TArray<TStrongObjectPtr<ULiberaGpuEffectRuntime>> Gpu;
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
    TArray<TUniquePtr<FLiberaNativeRibbonPrimitive>> GpuMetaballs;
    TMap<FGuid, double> GpuBurstCounters;
    ~FInstance()
    {
        for (auto& runtime : Gpu)
        {
            if (runtime.IsValid())
            {
                runtime->Stop();
            }
        }
    }
};
}
using namespace LiberaSpawnableRender;

struct FLiberaSpawnableRenderState::FImpl
{
    ULiberaSpawnableComponent& Owner;
    bool PrivateSharedSpriteStaged = false;
    bool PrivateSharedSpriteEverStaged = false;
    double PrivateSharedSpriteTime = 0;
    FMatrix PrivateSharedSpriteWorld = FMatrix::Identity;
    FTransform PrivateSharedSpriteRoot;
    bool PrivateSharedSpriteVisible = false;
    TWeakObjectPtr<UWorld> PrivateSharedSpriteWorldOwner;
    TWeakObjectPtr<USceneComponent> PrivateSharedSpriteRootOwner;
    TWeakObjectPtr<UObject> PrivateSharedSpriteCamera;
    FQuat PrivateSharedSpriteView = FQuat::Identity;
    bool PrivateSharedSpriteNeedsCamera = false;
    // Last staged particle frame, kept so a paused scope can be re-presented
    // without advancing or resampling the simulation.
    TArray<liberafx::CpuParticleSnapshot> PrivateSharedSpriteParticles;
    // Fixed at prepare; the retained frame and the instance batch are
    // reserved to it so staging never reallocates.
    SIZE_T PrivateSharedSpriteCapacity = 0;
    FGuid PrivateSharedSpriteSystem;
    bool PrivateSharedSpritePiePreview = false;
    // Set only by PreparePrivateSharedCpuSprite: admits the shared Sprite's
    // own slot-0 material. LFSA16 Sprite topology stays builtin-only.
    bool PrivateSharedSprite = false;
    EBlendMode SpriteMaterialBlend = BLEND_Opaque;

    bool SharedSpriteHostAllowed(const UWorld* world) const;
    FGuid SpriteMaterialState;
    TMap<FGuid, TUniquePtr<FDefinition>> Definitions;
    TArray<TUniquePtr<FInstance>> Instances;
    // Non-owning index of the runtimes pinned by Instances. One registry for
    // this effect's existing Host; never another Host per system or renderer.
    TMap<FLiberaScopedGpuKey, ULiberaGpuEffectRuntime*> GpuScopes;
    TArray<FLiberaScopedGpuDispatch> PendingGpuDispatches;
    // W6-3: GPU Field sources registered on the native host, and those seen this frame.
    TSet<uint32> GpuFieldSources, GpuFieldSourcesSeen, GpuFieldSourcesWithPoints;
    // Fluid Field sources (field-kinds.md §7.1): registered, seen this frame, holding a read-back grid.
    TSet<uint32> FluidFieldSources, FluidFieldSourcesSeen, FluidFieldSourcesWithFlow;
    bool PublishFluidField(ULiberaGpuEffectRuntime& gpu, uint32 source, const double* fieldDraw);
    // Particle Field sources (#120): registered, seen this frame, holding a read-back grid.
    TSet<uint32> ParticleFieldSources, ParticleFieldSourcesSeen, ParticleFieldSourcesWithCells;
    bool PublishParticleFields(ULiberaGpuEffectRuntime& gpu, const uint32 (&key)[6], const double* fieldDraw);
    void RetireParticleFieldSources();
    bool bGpuAdmissionClosed = false;
    bool bGpuFrameStaged = false;
    bool bGpuBoundaryOnlyStaged = false;
    bool bMixedGpuOnly = false;
    uint64 GpuHostGeneration = 0; // Runtime boundary only, never a saved UUID.
    uint64 GpuBytes = 0;
    ELiberaRuntimeResult Failure = ELiberaRuntimeResult::InvalidValueType;
    explicit FImpl(ULiberaSpawnableComponent& owner) : Owner(owner) {}
    bool Fail(const FString& message, ELiberaRuntimeResult result = ELiberaRuntimeResult::InvalidValueType);

    bool ValidateGpuScope(const FInstance& instance, bool registered = true);

    bool RegisterGpuScope(const FInstance& instance);

    void RetireScope(FGuid container, int64 instance);

    bool ReconcileGpuScopes();

    bool ReadSharedSpriteCamera(UObject*& object, FQuat& view) const;

    bool SharedSpriteCameraCurrent() const;

    FString DrawBatchKey(const FDraw& draw) const;

    template<class T> T* Resolve(const FString& identity, ELiberaPackageResourceKind kind,
        bool bAllowPackageOverride = true)
    {
        for (const auto& binding : Owner.AssetBindings)
            if (binding.Identity == identity) return Cast<T>(binding.Asset);
        if (bAllowPackageOverride && Owner.Package)
            if (auto* asset = Owner.Package->FindResourceOverride(identity, kind))
                return Cast<T>(asset);
        if (!FPackageName::IsValidObjectPath(identity)) return nullptr;
        return LoadObject<T>(nullptr, *identity);
    }

    TStrongObjectPtr<UTexture2D> RadialGlow;
    UTexture2D* MakeWhiteTexture(bool radial = false);

    // #139: a scope's render configuration arrives as Core's draw descriptions (liberafx::draw::describeRender); the
    // readers below only resolve engine assets, check material parameters and pick engine materials.
    bool ReadDraws(const std::vector<std::uint8_t>& bytes, FDefinition& definition);
    // A model a renderer draws: its StaticMesh, slot materials, parameter inputs and textures.
    bool ReadModel(const liberafx::draw::Model& model, const FGuid& id, FDraw& draw);
    // The Engine Material of a sprite (instanced-mesh usage, built-in default fallback) or a metaball: slot 0, its
    // textures and parameter inputs.
    bool ReadEngineMaterial(const std::vector<liberafx::draw::MaterialSlot>& materials,
        const std::vector<liberafx::draw::Texture>& textures, const std::vector<liberafx::draw::Input>& inputs,
        bool sprite, FDraw& material);

    // GPU renderer bindings still arrive as GPU program JSON until the GPU payload moves to Core
    // (LiberaSpawnableRenderJsonBindings.cpp): their entries become Core's types and go through the readers above.
    bool ReadDrawNode(const TSharedPtr<FJsonObject>& object, FDraw& draw, TSet<FGuid>& ids);
    bool ReadSpriteMaterialChoice(const TSharedPtr<FJsonObject>& object, const FString& material, FCpuParticleDraw& draw);
    bool ReadMetaballMaterial(const TSharedPtr<FJsonObject>& object, FDraw& material);
    bool ReadRenderTarget(const TSharedPtr<FJsonObject>& object, FName& slot, int8* blend = nullptr);
    bool ReadPlacement(const TSharedPtr<FJsonObject>& object, const FDefinition& definition, FLiberaDrawPlacement& placement);

    bool ReadGpu(const std::vector<std::uint8_t>& snapshots, const std::vector<std::uint8_t>& bytes,
        FDefinition& definition, FGuid container);

    bool ReadGpuDrawTransform(const FDefinition& definition, FGuid nodeId,
        FGuid container, int64 instance,
        FMatrix44f& matrix, bool& connected, bool emitterBinding = false, bool effectSpace = false);
    // #128: the GPU Particle's Owner Discontinuity rows from its scope (the no-discontinuity defaults when unbound).
    bool ReadGpuEffectValues(const FDefinition& definition, FGuid nodeId, FGuid container, int64 instance,
        FLiberaGpuEffectValues& values);

    bool Spawn(FGuid container, int64 id, double time, uint64 seed, int64 parentInstance = 0);
    // Local Field: the live fluid runtime an ancestor scope of this instance owns, or null.
    ULiberaGpuEffectRuntime* FindAncestorProducer(const FInstance& instance, const FGuid& producer, bool volume) const;

    bool UpdateOpaqueDrawBatches(FInstance* instance);

    bool ReadCpuModel(const liberafx::draw::Draw& description, FCpuParticleDraw& draw);
    bool SpawnCpuModel(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    bool MakeModelMaterials(const FDraw& draw, TArray<TStrongObjectPtr<UMaterialInterface>>& materials);
    // CPU Sprite Renderer: quad instances drawn with its material (LiberaSpawnableRenderCpuSprites.cpp).
    bool ReadCpuSprite(const liberafx::draw::Draw& description, FCpuParticleDraw& draw);
    // The material a sprite quad draws with (CPU and GPU sprites); procedural: the Procedural Material id or empty.
    bool ReadSpriteMaterialChoice(const FString& material, const FString& procedural,
        const std::vector<liberafx::draw::MaterialSlot>& materials, const std::vector<liberafx::draw::Texture>& textures,
        const std::vector<liberafx::draw::Input>& inputs, FCpuParticleDraw& draw);
    UMaterialInstanceDynamic* MakeSpriteMaterial(const FCpuParticleDraw& system);
    bool SpawnCpuSprite(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    bool UpdateCpuSprite(FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch, int32 count);
    // The camera sprites face: the effect's camera override, the player camera, or the editor viewport.
    // The camera that draws this effect: location, rotation and its host projection (#124, Unreal units).
    // #128: the camera of a scope's Render View (LiberaReadRenderCamera).
    bool ReadRenderCamera(FVector& location, FQuat& rotation, FVector4d& projection, FName view = FName(TEXT("Game"))) const;
    // The camera as the Render Graph reads it: the effect-space view (columns Right, Up, Forward, Position) and
    // projection; identity and the default projection without a camera. False when the conversion fails.
    bool ReadRenderGraphView(double view[16], double projection[4], FName renderView = FName(TEXT("Game"))) const;
    bool SpawnGpuModels(FInstance& instance);
    void WriteGpuModels();
    // A model's Material pin inputs wired to graph values: this instance's source values, every frame.
    bool UpdateModelMaterialInputs(const FInstance& instance, const FDraw& draw,
        const TArray<TStrongObjectPtr<UMaterialInterface>>& materials);
    bool UpdateCpuModel(FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch, int32 count);
    // CPU Metaball Renderer (LiberaSpawnableRenderCpuMetaballs.cpp).
    bool ReadCpuMetaball(const liberafx::draw::Draw& description, FCpuParticleDraw& draw);
    bool SpawnCpuMetaball(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch);
    UMaterialInstanceDynamic* MakeMetaballMaterial(const FCpuParticleDraw& system);
    bool UpdateCpuMetaball(FInstance& instance, const FCpuParticleDraw& system,
        LiberaCpuParticleRendering::FBatch& batch, int32 count);

    // #112 render targets (LiberaSpawnableRenderTargets.cpp): the renderer's Target slot (None = Framebuffer; a slot
    // the project does not define fails the load), whether a renderer kind under a Render Texture target is skipped
    // for now (GPU Ribbon Draws; logged once), the world's handle for a slot, and the per-frame submissions of CPU and
    // GPU sprites.
    bool ReadRenderTarget(const liberafx::draw::Target& target, FName& slot, int8* blend = nullptr);
    // #130 / #133: a renderer's draw order and bounds, in the scope's Render View.
    bool ReadPlacement(const liberafx::draw::Draw& description, const FDefinition& definition, FLiberaDrawPlacement& placement);
    static bool SkipRenderTarget(FName slot, const TCHAR* renderer);
    TUniquePtr<FLiberaRenderTargetHandle> MakeRenderTargetHandle(FName slot, int8 blend = -1, int32 order = 0) const;
    void SubmitCpuSpriteTarget(FInstance& instance, const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch,
        const FVector& origin, bool visible);
    void SubmitGpuSpriteTarget(FInstance& instance, int32 index, bool visible);

    // #135 visibility skip (docs/design/sort-order.md §4): one tracker per component, one key per renderer card.
    // VisibilityPreviousTime is the world time of the previous frame (what the renderer stamps on drawn primitives).
    liberafx::visibility::DrawVisibilityTracker Visibility;
    double VisibilityPreviousTime = -1, VisibilityTime = -1;
    void BeginVisibilityFrame();
    static uint64 VisibilityKey(const FInstance& instance, const FGuid& renderer, uint32 kind);
    bool ShouldBuildDraw(const FInstance& instance, const FGuid& renderer, uint32 kind, float lastRenderTimeOnScreen,
        bool alwaysSeen);
    static float LastRenderTime(const LiberaCpuParticleRendering::FBatch& batch);
    void FillVisibility(const FInstance& instance, const FGuid& renderer, uint32 kind, FLiberaNativePrimitiveSortInfo& info) const;
    bool StageUpdate(double time, bool boundaryOnly = false);

    bool ValidatePendingGpuDispatches();

    bool IssueGpuFrame();

    bool Update(double time)
    {
        return StageUpdate(time) && IssueGpuFrame();
    }
};
