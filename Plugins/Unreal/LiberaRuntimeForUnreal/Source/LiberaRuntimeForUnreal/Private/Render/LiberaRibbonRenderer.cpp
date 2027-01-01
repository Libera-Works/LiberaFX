#include "LiberaRibbonRenderer.h"
#include <array>
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaMaterialLodFade.h"
#include "LiberaSpawnableComponent.h"
#include "Components/SceneComponent.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Renderer/LbRibbonHostUpdate.h"
#include "Transport/LiberaQualityContext.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

FLiberaRibbonRenderer::FLiberaRibbonRenderer(const FLiberaRibbonDefinition& definition)
    : definition_(definition), geometry_(definition.native)
{
    geometry_.setSurfaceNormals(true); // #501: any material of the engine may read them
}

namespace
{
FString RibbonText(const std::string& text)
{
    const auto converted = FUTF8ToTCHAR(text.data(), static_cast<int32>(text.size()));
    return FString(converted.Length(), converted.Get());
}

FGuid RibbonGuid(const liberafx::draw::Id& id)
{
    auto word = [&id](int first) {
        return (static_cast<uint32>(id[first]) << 24) | (static_cast<uint32>(id[first + 1]) << 16) |
            (static_cast<uint32>(id[first + 2]) << 8) | static_cast<uint32>(id[first + 3]);
    };
    return FGuid(word(0), word(4), word(8), word(12));
}

FString RibbonId(const liberafx::draw::Id& id)
{
    return RibbonGuid(id).ToString(EGuidFormats::DigitsWithHyphens).ToLower();
}
}

// #139: Core described the Ribbon renderer (liberafx::draw::describeRender, ribbon_adapter::validate); this keeps what
// Unreal binds: the texture or host material, its textures and the material parameter inputs.
bool FLiberaRibbonRenderer::Prepare(const liberafx::draw::Draw& node, FLiberaRibbonDefinition& output, FString& error)
{
    check(IsInGameThread());
    auto definition = FLiberaRibbonDefinition{};
    const auto fail = [&error]() { error = TEXT("Invalid Ribbon draw descriptor."); return false; };
    if (node.kind != liberafx::draw::Kind::Ribbon || !node.ribbon) return fail();
    definition.native = *node.ribbon;
    definition.assetPath = RibbonText(node.material);
    definition.nodeId = RibbonGuid(node.nodeId);
    if (definition.assetPath.TrimStartAndEnd().IsEmpty()) return fail();
    if (!node.materials.empty())
    {
        definition.hostMaterialPath = RibbonText(node.materials[0].path);
        if (node.materials[0].slot != 0 || definition.hostMaterialPath.TrimStartAndEnd().IsEmpty()) return fail();
    }
    for (const auto& texture : node.textures)
    {
        const auto name = RibbonText(texture.name);
        if (texture.slot != 0 || name.TrimStartAndEnd().IsEmpty()) return fail();
        if (!texture.path.empty()) definition.hostTextures.Emplace(FName(*name), RibbonText(texture.path));
    }
    if (node.proceduralTexture) definition.proceduralTexture = RibbonId(*node.proceduralTexture);
    if (node.proceduralMaterial) definition.proceduralMaterial = RibbonId(*node.proceduralMaterial);
    // Inputs without a material parameter drive the geometry (already in native.inputs); these set the material.
    for (const auto& input : node.inputs)
    {
        if (!input.parameter) continue;
        const auto name = RibbonText(input.parameter->name);
        if (input.parameter->slot != 0 || name.TrimStartAndEnd().IsEmpty() || (input.width != 1 && input.width != 4))
            return fail();
        auto native = liberafx::ribbon_adapter::Input{};
        native.id = input.id;
        native.width = input.width;
        native.component = input.sourceComponent;
        native.defaults = input.defaults;
        native.connected = input.source.has_value();
        if (input.source) native.source = *input.source;
        definition.materialInputs.Add(FLiberaRibbonMaterialInput{FName(*name), input.width == 1, MoveTemp(native)});
    }
    output = MoveTemp(definition);
    return true;
}

bool FLiberaRibbonRenderer::Create(ULiberaSpawnableComponent& owner,
    const FLiberaRibbonDefinition& definition, UTexture* texture, UMaterialInterface* material,
    const FTransform& worldTransform,
    FName textureParameter, TUniquePtr<FLiberaRibbonRenderer>& output, FString& error)
{
    check(IsInGameThread());
    auto parameters = TArray<FMaterialParameterInfo>{};
    auto ids = TArray<FGuid>{};
    if (material)
    {
        material->GetAllTextureParameterInfo(parameters, ids);
    }
    const auto hasParameter = parameters.ContainsByPredicate([textureParameter](const FMaterialParameterInfo& item) {
        return item.Name == textureParameter && item.Association == GlobalParameter && item.Index == INDEX_NONE;
    });
    const bool hasOwnMaterial = !definition.hostMaterialPath.IsEmpty() || !definition.proceduralMaterial.IsEmpty();
    if (!material || !liberafx::ribbon_adapter::validate(definition.native) ||
        (!hasOwnMaterial && (!texture || textureParameter.IsNone() || !hasParameter)))
    {
        error = TEXT("Ribbon requires a compatible material and texture binding.");
        return false;
    }
    auto renderer = TUniquePtr<FLiberaRibbonRenderer>(new FLiberaRibbonRenderer(definition));
    auto* dynamic = UMaterialInstanceDynamic::Create(material, GetTransientPackage());
    if (!dynamic)
    {
        error = TEXT("Could not create Ribbon material.");
        return false;
    }
    if (texture && hasParameter)
    {
        dynamic->SetTextureParameterValue(textureParameter, texture);
    }
    if (!definition.proceduralMaterial.IsEmpty())
    {
        const auto mode = definition.native.options.uvMode;
        dynamic->SetScalarParameterValue(TEXT("RibbonRepeat"),
            liberafx::ribbon::tiled(mode) ? 1.0f : 0.0f);
        dynamic->SetScalarParameterValue(TEXT("RibbonValueTexels"),
            renderer->Valued() ? float(sizeof(LiberaParticleMaterialValues) / sizeof(FVector4f)) : 0.0f);
    }
    renderer->materialInstance_.Reset(dynamic);
    renderer->values_.Material = dynamic;
    // #88: the host's topology backend; ComputeOnly runs a CPU particle topology on the GPU topology kernels.
    const auto backend = owner.GetTopologyBackendInUse() == ELiberaTopologyBackend::ComputeOnly
        ? liberafx::TopologyBackend::ComputeOnly : liberafx::TopologyBackend::Parent;
    if (liberafx::ribbon_adapter::wantsTopologyCompute(backend, definition.native) && FLiberaGpuTopologyCompute::IsAvailable())
    {
        renderer->topologyCompute_ = MakeUnique<FLiberaGpuTopologyCompute>();
        auto* compute = renderer->topologyCompute_.Get();
        renderer->geometry_.setTopologyCompute([compute](const LiberaTopologyComputeFrame& frame,
            LiberaTopologyComputeReadback& readback) { return compute->Run(frame, readback); });
    }
    renderer->primitive_ = MakeUnique<FLiberaNativeRibbonPrimitive>();
    renderer->primitive_->Placement = definition.placement;
    if (!renderer->primitive_->Create(owner, dynamic, worldTransform))
    {
        error = TEXT("Could not register the Ribbon native scene primitive.");
        return false;
    }
    output = MoveTemp(renderer);
    return true;
}

FLiberaRibbonRenderer::~FLiberaRibbonRenderer()
{
    check(IsInGameThread());
}

void FLiberaRibbonRenderer::SetOwnerPresentation(const FTransform& worldTransform, bool visible)
{
    check(IsInGameThread());
    if (primitive_.IsValid())
    {
        primitive_->SetTransform(worldTransform);
        primitive_->SetVisible(visible);
    }
    visible_ = visible;
    for (auto& variant : variants_)
    {
        variant->Primitive->SetTransform(worldTransform);
        variant->Primitive->SetVisible(visible);
    }
}

bool FLiberaRibbonRenderer::ReadsLodFade() const
{
    return LiberaMaterialLodFade::Reads(materialInstance_.Get());
}

float FLiberaRibbonRenderer::LastDrawnTime() const
{
    auto last = primitive_.IsValid() ? primitive_->GetLastDrawnTime() : -1000.0f;
    for (const auto& variant : variants_)
        if (variant && variant->Primitive) last = FMath::Max(last, variant->Primitive->GetLastDrawnTime());
    return last;
}

bool FLiberaRibbonRenderer::UpdateGroups(ULiberaSpawnableComponent& owner, const FTransform& worldTransform, int32 groups,
    bool perView, TFunctionRef<bool(int32, FLiberaRibbonGroup&)> groupOf, FString& error)
{
    check(IsInGameThread());
    if (keepLast_) return true;
    const auto wanted = FMath::Max(groups - 1, 0);
    const auto drop = [this](int32 keep)
    {
        while (variants_.Num() > keep)
        {
            auto variant = variants_.Pop();
            variant->Primitive.Reset();
            for (auto& buffer : variant->Buffers) buffer.Fence.Wait(); // the render thread may still hold the swapped arrays
        }
    };
    drop(perView == perView_ ? wanted : 0);
    perView_ = perView;
    {
        auto own = FLiberaRibbonGroup{};
        if (!groupOf(0, own)) return false;
        primitive_->SetViews(own.Views);
        primitive_->SetLodFade(own.Fade);
    }
    for (auto index = 0; index < wanted; ++index)
    {
        auto group = FLiberaRibbonGroup{};
        if (!groupOf(index + 1, group)) return false;
        if (!variants_.IsValidIndex(index))
        {
            auto variant = MakeUnique<FVariant>();
            variant->Primitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
            variant->Primitive->Placement = definition_.placement;
            variant->Primitive->Placement.Views = group.Views;
            if (!perView) variant->Primitive->Placement.FadeToken = group.FadeToken;
            if (!variant->Primitive->Create(owner, materialInstance_.Get(), worldTransform))
            {
                error = TEXT("Could not register a Ribbon primitive for a further view.");
                return false;
            }
            variant->Primitive->SetVisible(visible_);
            variants_.Add(MoveTemp(variant));
        }
        auto& variant = *variants_[index];
        variant.Primitive->SetViews(group.Views);
        variant.Primitive->SetLodFade(group.Fade);
        if (perView)
        {
            auto camera = liberafx::ribbon_adapter::Camera{};
            if (!NativeCamera(owner, worldTransform, group.Camera, camera, error)) return false;
            if (geometry_.buildView(camera, variant.Mesh) != LIBERA_OK) variant.Mesh.counts = {};
        }
        const auto strip = perView ? liberafx::ribbon_adapter::stripOf(variant.Mesh) : liberafx::ribbon_adapter::stripOf(geometry_);
        if (!Upload(*variant.Primitive, variant.Buffers, variant.Next, strip, worldTransform, error,
                perView && Valued() ? values_.Add(*strip.material) : 0))
            return false;
    }
    if (Valued() && !LiberaCpuParticleRendering::UploadMaterialValues(values_))
    {
        error = TEXT("Could not store the Ribbon's particle values.");
        return false;
    }
    return true;
}

int32 FLiberaRibbonRenderer::FValues::Add(const liberafx::ribbon_adapter::MaterialRows& rows)
{
    const auto first = ParticleValues.Num();
    ExtraCount = rows.values.empty() && first ? ExtraCount : rows.extraCount; // the same for every view
    ParticleValues.Append(rows.values.data(), static_cast<int32>(rows.values.size()));
    ExtraValues.Append(rows.extra.data(), static_cast<int32>(rows.extra.size()));
    return first;
}

void FLiberaRibbonRenderer::SetTexture(UTexture* texture, FName textureParameter)
{
    check(IsInGameThread());
    if (materialInstance_.IsValid() && texture && !textureParameter.IsNone())
    {
        materialInstance_->SetTextureParameterValue(textureParameter, texture);
    }
}

uint64 FLiberaRibbonRenderer::GetSubmittedBytes() const
{
    return primitive_.IsValid() ? primitive_->SubmittedBytes : 0;
}

bool FLiberaRibbonRenderer::GetSortInfo(FLiberaNativePrimitiveSortInfo& info) const
{
    return primitive_.IsValid() && primitive_->GetSortInfo(info);
}

bool FLiberaRibbonRenderer::NativeCamera(const ULiberaSpawnableComponent& owner, const FTransform& worldTransform,
    const FLiberaRibbonCamera& view, liberafx::ribbon_adapter::Camera& out, FString& error) const
{
    auto space = liberafx::ribbon_adapter::HostSpace{};
    const FMatrix matrix = worldTransform.ToMatrixWithScale();
    for (auto lane = 0; lane < 3; ++lane)
    {
        for (auto axis = 0; axis < 3; ++axis) space.axes[axis][lane] = matrix.M[axis][lane];
        space.origin[lane] = matrix.M[3][lane];
    }
    const auto result = liberafx::ribbon_adapter::cameraFromHost(view, space, owner.EffectCoordinateBasis(),
        definition_.native.options.facing == 1, out);
    error = UTF8_TO_TCHAR(liberafx::ribbon_adapter::cameraErrorText(result));
    return result == liberafx::ribbon_adapter::CameraError::None;
}

bool FLiberaRibbonRenderer::Update(const ULiberaSpawnableComponent& owner, const liberafx::SpawnableHost& host,
    const liberafx::SpawnableScope& scope, double time, const FTransform& worldTransform, const FLiberaRibbonCamera& view,
    FLiberaRibbonHistoryScope& history, FString& error)
{
    check(IsInGameThread());
    if (!primitive_.IsValid() || !materialInstance_.IsValid())
    {
        error = TEXT("Ribbon has no native primitive.");
        return false;
    }
    auto camera = liberafx::ribbon_adapter::Camera{};
    if (!NativeCamera(owner, worldTransform, view, camera, error)) return false;
    // #109: Scalability in the ribbon's Render Graph follows the live tier (High when it is not Known).
    auto quality = liberafx::HostQualitySnapshot{};
    ReadLiberaQualitySnapshot(GFrameCounter, quality);
    quality.finish = Finish; // #290
    const auto result = liberafx::ribbon_adapter::updateFromHost(geometry_, definition_.native, history, host, scope, quality, time, camera);
    // #88: say once when a ComputeOnly topology runs on the CPU, and why.
    if (const auto fallback = geometry_.takeFallback(); fallback != LIBERA_TOPOLOGY_FALLBACK_NONE)
        UE_LOG(LogTemp, Warning, TEXT("Libera Ribbon renderer %s: ComputeOnly topology runs on the CPU (reason %u: %s)."),
            *definition_.nodeId.ToString(), fallback, UTF8_TO_TCHAR(libera_topology_fallback_name(fallback)));
    if (result != LIBERA_OK)
    {
        error = FString::Printf(TEXT("Ribbon native evaluation failed: %d."), result);
        return false;
    }
    if (keepLast_) return true;
    hasStrip_ = geometry_.counts().indices != 0;
    if (!definition_.materialInputs.IsEmpty())
    {
        const auto read = liberafx::ribbon_adapter::hostRead(host, scope);
        for (const auto& input : definition_.materialInputs)
        {
            auto values = std::array<double, 4>{};
            if (liberafx::ribbon_adapter::readInput(input.Native, read, values) != LIBERA_OK)
            {
                error = TEXT("Ribbon material parameter evaluation failed.");
                return false;
            }
            if (input.bScalar) materialInstance_->SetScalarParameterValue(input.ParameterName, static_cast<float>(values[0]));
            else materialInstance_->SetVectorParameterValue(input.ParameterName, FLinearColor(static_cast<float>(values[0]),
                static_cast<float>(values[1]), static_cast<float>(values[2]), static_cast<float>(values[3])));
        }
    }
    values_.ParticleValues.Reset();
    values_.ExtraValues.Reset();
    return Upload(*primitive_, geometryUploadBuffers_, nextGeometryUploadBuffer_, liberafx::ribbon_adapter::stripOf(geometry_),
        worldTransform, error, Valued() ? values_.Add(geometry_.materialRows()) : 0);
}

bool FLiberaRibbonRenderer::Upload(FLiberaNativeRibbonPrimitive& primitive, FGeometryUploadBuffer (&buffers)[2], int32& next,
    const liberafx::ribbon_adapter::Strip& strip, const FTransform& worldTransform, FString& error, int32 firstRow)
{
    auto& upload = buffers[next];
    if (!upload.Fence.IsFenceComplete())
    {
        upload.Fence.Wait();
    }
    upload.Vertices.Reset();
    upload.Indices.Reset();
    upload.Vertices.Reserve(static_cast<int32>(strip.counts.vertices));
    upload.Indices.Reserve(static_cast<int32>(strip.counts.indices));
    const auto valued = !strip.material->rows.empty();
    auto box = liberafx::ribbon_adapter::StripBox{}; // the primitive measures its own
    const auto read = liberafx::ribbon_adapter::readStrip(strip, static_cast<uint32>(firstRow), box,
        [&upload, valued, picture = definition_.bPicture](uint32, const liberafx::ribbon_adapter::StripVertex& vertex)
        {
            const auto vector = [](const float (&v)[3]) { return FVector3f(v[0], v[1], v[2]); };
            auto& out = upload.Vertices.Emplace_GetRef(vector(vertex.position), vector(vertex.tangent), vector(vertex.normal),
                FVector2f(vertex.uv[0], picture ? 1 - vertex.uv[1] : vertex.uv[1]), // #626
                FLinearColor(vertex.clamped[0], vertex.clamped[1], vertex.clamped[2], vertex.clamped[3]).ToFColor(false));
            if (valued) out.TextureCoordinate[1] = FVector2f(vertex.segment[0], vertex.segment[1]); // else the UV again
            // #223 colours may be HDR (brighter than white). The vertex colour is 8-bit, so the exact float colour travels
            // in two float UV channels: UV2 = (r, g), UV3 = (b, a). M_LiberaRibbon reads them; the 8-bit vertex colour
            // keeps the colour clamped to [0,1] for materials that read Vertex Color (engine-integration.md).
            out.TextureCoordinate[kLbRibbonColorUV] = FVector2f(vertex.color[0], vertex.color[1]);
            out.TextureCoordinate[kLbRibbonColorUV + 1] = FVector2f(vertex.color[2], vertex.color[3]);
        });
    if (read != liberafx::ribbon_adapter::StripError::None)
    {
        error = UTF8_TO_TCHAR(liberafx::ribbon_adapter::stripErrorText(read));
        return false;
    }
    upload.Indices.Append(strip.indices, static_cast<int32>(strip.counts.indices));
    if (!primitive.SetGeometry(upload.Vertices, upload.Indices, upload.Fence, worldTransform))
    {
        error = TEXT("Ribbon scene geometry was not accepted.");
        return false;
    }
    next = (next + 1) % 2;
    return true;
}
