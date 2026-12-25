#include "LiberaRibbonRenderer.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaMaterialLodFade.h"
#include "LiberaSpawnableComponent.h"
#include "Components/SceneComponent.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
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
    auto* dynamic = UMaterialInstanceDynamic::Create(material, &owner);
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
            mode == LIBERA_RIBBON_UV_TILE || mode == LIBERA_RIBBON_UV_TILE_WORLD ? 1.0f : 0.0f);
        dynamic->SetScalarParameterValue(TEXT("RibbonValueTexels"),
            renderer->Valued() ? float(sizeof(LiberaParticleMaterialValues) / sizeof(FVector4f)) : 0.0f);
    }
    renderer->materialInstance_.Reset(dynamic);
    renderer->values_.Material = dynamic;
    // #88: the host's topology backend; ComputeOnly runs a CPU particle topology on the GPU topology kernels.
    if (definition.native.particles && owner.GetTopologyBackendInUse() == ELiberaTopologyBackend::ComputeOnly)
    {
        renderer->geometry_.setTopologyBackend(LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY);
        if (FLiberaGpuTopologyCompute::IsAvailable())
        {
            renderer->topologyCompute_ = MakeUnique<FLiberaGpuTopologyCompute>();
            auto* compute = renderer->topologyCompute_.Get();
            renderer->geometry_.setTopologyCompute([compute](const LiberaTopologyComputeFrame& frame,
                LiberaTopologyComputeReadback& readback) { return compute->Run(frame, readback); });
        }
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
            if (!NativeCamera(worldTransform, group.Camera, camera, error)) return false;
            if (geometry_.buildView(camera, variant.Mesh) != LIBERA_OK) variant.Mesh.counts = {};
        }
        const auto* vertices = perView ? variant.Mesh.vertices.data() : geometry_.vertices().data();
        const auto* indices = perView ? variant.Mesh.indices.data() : geometry_.indices().data();
        const auto& rows = perView ? variant.Mesh.material : geometry_.materialRows();
        if (!Upload(*variant.Primitive, variant.Buffers, variant.Next, vertices, indices,
                perView ? variant.Mesh.counts : geometry_.counts(), worldTransform, error, rows, perView && Valued() ? values_.Add(rows) : 0,
                perView ? variant.Mesh.normals : geometry_.surfaceNormals()))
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

// The camera in the ribbon's space; an orthographic camera faces strips along back (-Forward, #124).
bool FLiberaRibbonRenderer::NativeCamera(const FTransform& worldTransform, const FLiberaRibbonCamera& view,
    liberafx::ribbon_adapter::Camera& out, FString& error) const
{
    const auto scale = worldTransform.GetScale3D();
    const auto determinant = scale.X * scale.Y * scale.Z;
    if (definition_.native.options.facing == 1 &&
        (scale.ContainsNaN() || !FMath::IsFinite(determinant) || FMath::Abs(determinant) < 1e-12))
    {
        error = TEXT("Ribbon camera transform is singular.");
        return false;
    }
    const auto local = worldTransform.InverseTransformPosition(view.Location);
    const auto back = worldTransform.InverseTransformVector(-view.Forward).GetSafeNormal();
    out.position[0] = float(local.X); out.position[1] = float(local.Y); out.position[2] = float(local.Z);
    if (!back.IsNearlyZero())
    {
        out.back[0] = float(back.X); out.back[1] = float(back.Y); out.back[2] = float(back.Z);
    }
    FMemory::Memcpy(out.projection, view.Projection, sizeof(out.projection));
    return true;
}

bool FLiberaRibbonRenderer::Update(double time, const FTransform& worldTransform,
    const FLiberaRibbonCamera& view, const FLiberaRibbonRead& read,
    FLiberaRibbonHistoryScope& history, FString& error, const FLiberaRibbonParticleRead& readParticles,
    const FLiberaRibbonValueRead& readValues,
    const FLiberaRibbonBrokenRead& readBrokenLinks, const FLiberaRibbonSurfaceRead& readSurface)
{
    check(IsInGameThread());
    if (!primitive_.IsValid() || !materialInstance_.IsValid() || !read || view.Location.ContainsNaN() || view.Forward.ContainsNaN())
    {
        error = TEXT("Ribbon has no native primitive, source reader or finite camera.");
        return false;
    }
    auto camera = liberafx::ribbon_adapter::Camera{};
    if (!NativeCamera(worldTransform, view, camera, error)) return false;
    const auto reader = [&read](const liberafx::ribbon_adapter::Id& id, double* values,
        std::uint8_t& width) -> LiberaResult { return read(id.data(), values, width); };
    const auto particleReader = definition_.native.particles && readParticles
        ? liberafx::ribbon_adapter::ReadParticles([&readParticles](std::uint32_t first, LiberaCpuParticleSnapshot* output,
            std::uint32_t capacity, std::uint32_t& written) -> LiberaResult { return readParticles(first, output, capacity, written); })
        : liberafx::ribbon_adapter::ReadParticles{};
    const auto valueReader = definition_.native.valueFloats() != 0 && readValues // the material's (#341) and the Render Graph's (#494)
        ? liberafx::ribbon_adapter::ReadParticleValues([&readValues](std::uint32_t first, float* output,
            std::uint32_t capacity, std::uint32_t& written) -> LiberaResult { return readValues(first, output, capacity, written); })
        : liberafx::ribbon_adapter::ReadParticleValues{};
    const auto brokenReader = readBrokenLinks
        ? liberafx::ribbon_adapter::ReadBrokenLinks([&readBrokenLinks](std::vector<std::uint64_t>& pairs) -> LiberaResult { return readBrokenLinks(pairs); })
        : liberafx::ribbon_adapter::ReadBrokenLinks{};
    const auto surfaceReader = readSurface
        ? liberafx::ribbon_adapter::ReadSurface([&readSurface](std::shared_ptr<const liberafx::point_set::SurfaceEdges>& edges) -> LiberaResult { return readSurface(edges); })
        : liberafx::ribbon_adapter::ReadSurface{};
    // #109: Scalability in the ribbon's Render Graph follows the live tier (High when it is not Known).
    auto quality = liberafx::HostQualitySnapshot{};
    ReadLiberaQualitySnapshot(GFrameCounter, quality);
    quality.finish = Finish; // #290
    geometry_.setQuality(quality);
    const auto result = geometry_.update(definition_.native, history, reader, time, camera, particleReader, valueReader, brokenReader,
        surfaceReader);
    // #88: say once when a ComputeOnly topology runs on the CPU, and why.
    if (const auto fallback = geometry_.topologyStatus().fallback; fallback != lastTopologyFallback_)
    {
        lastTopologyFallback_ = fallback;
        if (fallback != LIBERA_TOPOLOGY_FALLBACK_NONE)
            UE_LOG(LogTemp, Warning, TEXT("Libera Ribbon renderer %s: ComputeOnly topology runs on the CPU (reason %u: %s)."),
                *definition_.nodeId.ToString(), fallback, UTF8_TO_TCHAR(libera_topology_fallback_name(fallback)));
    }
    if (result != LIBERA_OK)
    {
        error = FString::Printf(TEXT("Ribbon native evaluation failed: %d."), result);
        return false;
    }
    if (keepLast_) return true;
    hasStrip_ = geometry_.counts().indices != 0;
    for (const auto& matInput : definition_.materialInputs)
    {
        auto values = std::array<double, 4>{ matInput.Native.defaults[0], matInput.Native.defaults[1],
            matInput.Native.defaults[2], matInput.Native.defaults[3] };
        if (matInput.Native.connected)
        {
            auto readWidth = std::uint8_t{};
            const auto readResult = read(matInput.Native.source.data(), values.data(), readWidth);
            if (readResult != LIBERA_OK || matInput.Native.component + matInput.Native.width > readWidth)
            {
                error = TEXT("Ribbon material parameter evaluation failed.");
                return false;
            }
            if (matInput.Native.component != 0)
            {
                for (auto c = 0u; c < matInput.Native.width; ++c)
                {
                    values[c] = values[matInput.Native.component + c];
                }
            }
        }
        if (matInput.bScalar)
        {
            materialInstance_->SetScalarParameterValue(matInput.ParameterName, static_cast<float>(values[0]));
        }
        else
        {
            materialInstance_->SetVectorParameterValue(matInput.ParameterName,
                FLinearColor(static_cast<float>(values[0]), static_cast<float>(values[1]),
                    static_cast<float>(values[2]), static_cast<float>(values[3])));
        }
    }
    values_.ParticleValues.Reset();
    values_.ExtraValues.Reset();
    const auto& rows = geometry_.materialRows();
    return Upload(*primitive_, geometryUploadBuffers_, nextGeometryUploadBuffer_, geometry_.vertices().data(),
        geometry_.indices().data(), geometry_.counts(), worldTransform, error, rows, Valued() ? values_.Add(rows) : 0,
        geometry_.surfaceNormals());
}

bool FLiberaRibbonRenderer::Upload(FLiberaNativeRibbonPrimitive& primitive, FGeometryUploadBuffer (&buffers)[2], int32& next,
    const LiberaSpriteVertex* vertices, const uint32* indices, LiberaRibbonCounts counts, const FTransform& worldTransform,
    FString& error, const liberafx::ribbon_adapter::MaterialRows& rows, int32 firstRow, const std::vector<float>& surfaceNormals)
{
    if (surfaceNormals.size() < SIZE_T(counts.vertices) * 3)
    {
        error = TEXT("Ribbon normals do not match the strip.");
        return false;
    }
    const auto* normals = surfaceNormals.data();
    const auto valued = !rows.rows.empty() && rows.rows.size() >= SIZE_T(counts.vertices) * 2;
    auto& upload = buffers[next];
    if (!upload.Fence.IsFenceComplete())
    {
        upload.Fence.Wait();
    }
    upload.Vertices.Reset();
    upload.Indices.Reset();
    upload.Vertices.Reserve(static_cast<int32>(counts.vertices));
    upload.Indices.Reserve(static_cast<int32>(counts.indices));
    auto tangent = FVector3f::ZeroVector, normal = FVector3f::ZeroVector;
    for (auto index = 0u; index < counts.vertices; ++index)
    {
        auto vertex = vertices[index];
        if (!FMath::IsFinite(vertex.r) || !FMath::IsFinite(vertex.g) || !FMath::IsFinite(vertex.b) || !FMath::IsFinite(vertex.a))
        {
            error = TEXT("Unreal Ribbon vertex colors must be finite.");
            return false;
        }
        // #223 colours may be HDR (brighter than white). The vertex colour is 8-bit, so the exact float colour travels
        // in two float UV channels: UV2 = (r, g), UV3 = (b, a). M_LiberaRibbon reads them; the 8-bit vertex colour
        // keeps the colour clamped to [0,1] for materials that read Vertex Color (engine-integration.md).
        const auto hdr = FLinearColor(vertex.r, vertex.g, vertex.b, vertex.a);
        vertex.r = FMath::Clamp(vertex.r, 0.f, 1.f);
        vertex.g = FMath::Clamp(vertex.g, 0.f, 1.f);
        vertex.b = FMath::Clamp(vertex.b, 0.f, 1.f);
        vertex.a = FMath::Clamp(vertex.a, 0.f, 1.f);
        // Left and right of a strip have the same frame: taken at the left one (#487). The normal is Core's, as in the other engines (#501).
        if (index % 2 == 0)
        {
            const auto& right = vertices[index + 1];
            normal = FVector3f(normals[index * 3], normals[index * 3 + 1], normals[index * 3 + 2]);
            if (normal.IsNearlyZero())
            {
                normal = FVector3f(0, 0, 1);
            }
            tangent = FVector3f::CrossProduct(normal, FVector3f(right.x - vertex.x, right.y - vertex.y, right.z - vertex.z)).GetSafeNormal();
            if (tangent.IsNearlyZero())
            {
                auto across = FVector3f::ZeroVector; // a point of no width
                normal.FindBestAxisVectors(tangent, across);
            }
        }
        auto& out = upload.Vertices.Emplace_GetRef(FVector3f(vertex.x, vertex.y, vertex.z), tangent, normal,
            FVector2f(vertex.u, vertex.v), FLinearColor(vertex.r, vertex.g, vertex.b, vertex.a).ToFColor(false));
        if (valued) out.TextureCoordinate[1] = FVector2f(rows.rows[index * 2] + float(firstRow), rows.rows[index * 2 + 1]);
        out.TextureCoordinate[kLbRibbonColorUV] = FVector2f(hdr.R, hdr.G);
        out.TextureCoordinate[kLbRibbonColorUV + 1] = FVector2f(hdr.B, hdr.A);
    }
    upload.Indices.Append(indices, static_cast<int32>(counts.indices));
    if (!primitive.SetGeometry(upload.Vertices, upload.Indices, upload.Fence, worldTransform))
    {
        error = TEXT("Ribbon scene geometry was not accepted.");
        return false;
    }
    next = (next + 1) % 2;
    return true;
}

FGuid FLiberaRibbonRenderer::ParticleSystem() const
{
    return RibbonGuid(definition_.native.source);
}
