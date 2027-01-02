// Draw definitions of a template (#139): Core describes the scope's render configuration
// (liberafx::draw::describeRender); this file turns the descriptions into engine draws.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "MaterialDomain.h"

UTexture2D* FLiberaSpawnableRenderState::FImpl::MakeWhiteTexture()
{
    if (WhiteTexel.IsValid()) return WhiteTexel.Get();
    // #265: every effect shares one white texel (each keeps it alive), so their default sprite materials have the same
    // parameter values and their draws batch.
    static TWeakObjectPtr<UTexture2D> shared;
    if (shared.IsValid())
    {
        WhiteTexel.Reset(shared.Get());
        return WhiteTexel.Get();
    }
    auto* texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
    if (!texture || !texture->GetPlatformData() || texture->GetPlatformData()->Mips.IsEmpty())
        return nullptr;
    auto& mip = texture->GetPlatformData()->Mips[0];
    auto* pixel = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
    if (!pixel)
    {
        mip.BulkData.Unlock();
        return nullptr;
    }
    *pixel = FColor::White;
    mip.BulkData.Unlock();
    texture->UpdateResource();
    WhiteTexel.Reset(texture);
    shared = texture;
    return texture;
}

namespace
{
// A renderer input as the engine draws read it: lanes, graph source and (when set) its material parameter.
FInput DescribedInput(const liberafx::draw::Input& input)
{
    auto out = FInput{};
    out.Id = Text(input.id);
    out.Width = static_cast<int32>(input.width);
    out.Component = static_cast<int32>(input.sourceComponent);
    for (auto lane = 0; lane < 4; ++lane) out.Defaults[lane] = input.defaults[lane];
    if (input.source) out.Source = Guid(*input.source);
    if (input.parameter)
    {
        const auto& parameter = *input.parameter;
        out.bMaterial = true;
        out.Slot = parameter.slot;
        out.Kind = parameter.vector ? TEXT("vector") : TEXT("scalar");
        out.Parameter = FMaterialParameterInfo(FName(*Text(parameter.name)),
            static_cast<EMaterialParameterAssociation>(parameter.association), parameter.index);
    }
    return out;
}

FMaterialParameterInfo DescribedTextureParameter(const liberafx::draw::Texture& texture)
{
    return FMaterialParameterInfo(FName(*Text(texture.name)), static_cast<EMaterialParameterAssociation>(texture.association),
        texture.index);
}
}

bool FLiberaSpawnableRenderState::FImpl::ReadDraws(const liberafx::host::EffectPlan& plan, std::size_t scope, FDefinition& definition)
{
    namespace draw = liberafx::draw;
    if (scope == 0) Owner.PlayView = LiberaDrawPlacement::RenderView(FString{}, Owner.Effect().RenderView);
    const auto& package = plan.package();
    if ((scope ? package.templates[scope - 1].renderConfiguration : package.rootRenderConfiguration).empty()) return true;
    auto shared = std::shared_ptr<const draw::RenderDescription>{}; // #394: read once for all plays of the effect
    auto describeError = draw::DescribeError{};
    if (plan.render(scope, FeatureLevel, shared, &describeError) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid render configuration: ") + Text(describeError.message));
    const auto& description = *shared;
    // The GPU bindings of the render configuration (Draw / Emitter Matrix rows, spawn rates, bursts) arrive with the
    // GPU payload (ReadGpu).
    auto missing = FString{};
    LiberaProcedural::Prepare(description, package, definition.Procedural, missing);
    if (!missing.IsEmpty()) return Fail(missing);
    if (Owner.Package) LiberaProcedural::UseAssets(definition.Procedural, *Owner.Package);
    if (!LiberaProcedural::UseProjectTextures(definition.Procedural,
            [this](const FString& path) { return Resolve<UTexture>(path, ELiberaPackageResourceKind::Texture); }, missing))
        return Fail(TEXT("Missing Texture binding: ") + missing);
    definition.SortGroups = TArray<int32>(description.sortGroups.data(), static_cast<int32>(description.sortGroups.size()));
    definition.RenderView = LiberaDrawPlacement::RenderView(Text(description.renderView), Owner.Effect().RenderView);
    definition.RenderViewToken = LiberaRenderViews::Token(definition.RenderView);
    definition.Lod = LiberaLodViews::Register(&Owner.Effect(), Owner.EffectCoordinateBasis().unitsPerMetre, description.levels);
    auto gpu = std::shared_ptr<const liberafx::gpu_payload::ScopePayload>{}; // what is wrong with it, ReadGpu says
    const auto gpuParticles = plan.gpu(scope, FeatureLevel, gpu, nullptr) == liberafx::Result::Ok && gpu && !gpu->programs.empty();
    using EKind = ELiberaPackageResourceKind;
    for (const auto& item : description.draws)
    {
        if (!item.unmerged.empty()) Unmerged.AddUnique(Text(item.unmerged)); // #300
        if (item.kind == draw::Kind::DebugText || item.kind == draw::Kind::DebugModel)
        {
            definition.DebugDraws.push_back(item);
            continue;
        }
        // #302 a project's own renderer: nothing registers one in Unreal yet, so its draw is left out, counted and named.
        if (item.kind == draw::Kind::Project && item.project)
        {
            MissingRenderers.AddUnique(Text(item.project->name));
            ++definition.MissingRenderers;
            continue;
        }
        if (item.kind == draw::Kind::RadialBlur) continue; // #556: SpawnableHost::radialBlurPoints gives its places
        if (item.kind == draw::Kind::Ribbon)
        {
            // #112/#132: under a Render Texture target the ribbon's primitive draws into the slot (its placement).
            auto targetSlot = FName{};
            if (!ReadRenderTarget(item.target, targetSlot)) return false;
            auto plane = FRibbonDraw{};
            auto error = FString{};
            if (!FLiberaRibbonRenderer::Prepare(item, plane.Definition, error)) return Fail(error);
            if (!ReadPlacement(item.target, item.bounds, definition, plane.Definition.placement)) return false;
            plane.ViewDependent = item.viewDependent; // #285
            // #341, #647: a Procedural Material, which a ribbon without a material has too, runs in the strip's pixels with its blend and sides.
            if (plane.Definition.hostMaterialPath.IsEmpty())
            {
                const auto surface = LiberaProcedural::Surface(definition.Procedural, plane.Definition.proceduralMaterial);
                plane.Material.Reset(LiberaProceduralMaterial::Resolve(surface.Blend, surface.bDoubleSided, error, true, surface.bFog));
                if (!plane.Material.IsValid()) return Fail(error);
            }
            else
            {
                plane.Material.Reset(Resolve<UMaterialInterface>(plane.Definition.hostMaterialPath, EKind::Material));
                if (!plane.Material.IsValid()) return Fail(TEXT("Missing Material binding: ") + plane.Definition.hostMaterialPath);
                for (const auto& input : plane.Definition.materialInputs)
                    if (!Takes(plane.Material.Get(), FMaterialParameterInfo(input.ParameterName), input.bScalar ? TEXT("scalar") : TEXT("vector"))) return false;
            }
            for (const auto& hostTex : plane.Definition.hostTextures)
            {
                if (!Takes(plane.Material.Get(), FMaterialParameterInfo(hostTex.Key), TEXT("texture"))) return false;
                auto* resolvedTex = Resolve<UTexture>(hostTex.Value, EKind::Texture);
                if (!resolvedTex)
                {
                    return Fail(TEXT("Missing Ribbon host material texture: ") + hostTex.Value);
                }
                plane.HostTextures.Emplace(hostTex.Key, TStrongObjectPtr<UTexture>(resolvedTex));
            }
            definition.Ribbons.Add(MoveTemp(plane));
            continue;
        }
        // CPU particle renderers. #112: the renderer's Target. Sprites with Procedural or default materials draw into
        // the slot as quads; models, metaballs and Engine Material sprites draw their primitive's meshes into it (#132).
        auto particles = FCpuParticleDraw{};
        if (!ReadRenderTarget(item.target, particles.TargetSlot, &particles.TargetBlend) ||
            !ReadPlacement(item.target, item.bounds, definition, particles.Placement))
            return false;
        particles.Placement.bCastShadows = item.castShadows;
        const auto ok = item.kind == draw::Kind::Metaball ? ReadCpuMetaball(item, definition, particles)
            : item.kind == draw::Kind::Decal ? ReadCpuDecal(item, particles)
            : item.kind == draw::Kind::Light ? ReadCpuLight(item, particles)
            : item.kind == draw::Kind::Model ? ReadCpuModel(item, definition, particles)
            : item.kind == draw::Kind::Sprite ? ReadCpuSprite(item, definition, particles)
            : Fail(FString::Printf(TEXT("Unknown renderer kind %u."), static_cast<uint32>(item.kind))); // #302: never another kind
        if (!ok) return false;
        particles.ViewDependent = item.viewDependent;
        particles.bMayShareBatch = draw::mayShareBatch(description, static_cast<std::size_t>(&item - description.draws.data()), gpuParticles);
        definition.CpuParticles.Add(MoveTemp(particles));
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::Takes(UMaterialInterface* material, const FMaterialParameterInfo& parameter, const FString& kind)
{
    const auto has = ParametersOf(material, kind);
    if (has.Contains(parameter)) return true;
    const auto names = FString::JoinBy(has, TEXT(", "), [](const FMaterialParameterInfo& item) { return item.Name.ToString(); });
    return Fail(FString::Printf(TEXT("The material %s has no %s parameter '%s' that the effect sets. It has: %s."), *GetPathNameSafe(material), *kind,
        *parameter.Name.ToString(), names.IsEmpty() ? TEXT("none") : *names));
}

// A model a renderer draws (a CPU Model Renderer's model after the Material pin merge, or a GPU Model Renderer's).
bool FLiberaSpawnableRenderState::FImpl::ReadModel(const liberafx::draw::Model& model, const FGuid& id, FDraw& draw)
{
    using EKind = ELiberaPackageResourceKind;
    draw.Id = id;
    const auto asset = Text(model.assetPath);
    draw.Mesh.Reset(Resolve<UStaticMesh>(asset, EKind::Model, true));
    if (!draw.Mesh.IsValid() || draw.Mesh->GetStaticMaterials().Num() < 1)
        return Fail(TEXT("Missing StaticMesh binding: ") + asset);
    for (const auto& slot : draw.Mesh->GetStaticMaterials()) draw.Materials.Emplace(slot.MaterialInterface.Get());
    return ReadModelMaterials(model, draw);
}

bool FLiberaSpawnableRenderState::FImpl::ReadModelMaterials(const liberafx::draw::Model& model, FDraw& draw)
{
    using EKind = ELiberaPackageResourceKind;
    auto slots = TSet<int32>{};
    for (const auto& material : model.materials)
    {
        const auto identity = Text(material.path);
        if (!draw.Materials.IsValidIndex(material.slot) || slots.Contains(material.slot))
            return Fail(TEXT("Invalid material slot or identity."));
        slots.Add(material.slot);
        draw.Materials[material.slot].Reset(Resolve<UMaterialInterface>(identity, EKind::Material));
        if (!draw.Materials[material.slot].IsValid()) return Fail(TEXT("Missing Material binding: ") + identity);
    }
    for (auto slot = 0; draw.Mesh.IsValid() && slot < draw.Materials.Num(); ++slot)
    {
        if (draw.Materials[slot].IsValid()) continue;
        draw.Materials[slot].Reset(UMaterial::GetDefaultMaterial(MD_Surface)); // #647: never a reason to refuse the effect
        PlainSlots.Emplace(model.assetPath, uint32(slot));
    }
    for (const auto& material : draw.Materials)
        if (!material.IsValid()) return Fail(TEXT("A Procedural Model has no material in its slot."));
    auto inputIds = TSet<FString>{};
    for (const auto& source : model.inputs)
    {
        auto input = DescribedInput(source);
        if (inputIds.Contains(input.Id)) return Fail(TEXT("Invalid render input shape."));
        inputIds.Add(input.Id);
        if (!Finite(input.Defaults)) return Fail(TEXT("Non-finite render defaults."));
        if (input.bMaterial)
        {
            if (!draw.Materials.IsValidIndex(input.Slot)) return Fail(TEXT("Invalid material slot or identity."));
            if (!Takes(draw.Materials[input.Slot].Get(), input.Parameter, input.Kind)) return false;
        }
        else if (input.Id != TEXT("position") && input.Id != TEXT("rotation") &&
            input.Id != TEXT("scale") && input.Id != TEXT("tint") && input.Id != TEXT("frame") &&
            input.Id != TEXT("columns") && input.Id != TEXT("rows") &&
            input.Id != TEXT("fps") && input.Id != TEXT("playing"))
            return Fail(TEXT("Unsupported render input: ") + input.Id);
        if (input.Id == TEXT("tint") && (input.Source.IsValid() || input.Defaults != FVector4(1, 1, 1, 1)) &&
            !HasParameter(draw.Materials[0].Get(), FMaterialParameterInfo(TEXT("Tint")), TEXT("vector")) &&
            !HasParameter(draw.Materials[0].Get(), FMaterialParameterInfo(TEXT("Color")), TEXT("vector")))
            return Fail(TEXT("Tint requires a material exposing Tint or Color."));
        draw.Values.Add(input.Id, input.Defaults);
        draw.Inputs.Add(MoveTemp(input));
    }
    for (auto slot = 0; slot < draw.Materials.Num(); ++slot)
        for (const auto name : {TEXT("Tint"), TEXT("Color")})
            if (HasParameter(draw.Materials[slot].Get(), FMaterialParameterInfo(name), TEXT("vector")) &&
                !draw.Inputs.ContainsByPredicate([&](const auto& input)
                    { return input.bMaterial && input.Slot == slot && input.Parameter.Name == FName(name); }))
                draw.TintTargets.Emplace(slot, FName(name));
    for (const auto& source : model.textures)
    {
        auto texture = FDraw::FTexture{source.slot, DescribedTextureParameter(source), {}};
        if (!draw.Materials.IsValidIndex(texture.Slot)) return Fail(TEXT("Invalid material slot or identity."));
        if (!Takes(draw.Materials[texture.Slot].Get(), texture.Parameter, TEXT("texture"))) return false;
        if (source.path.empty()) continue;
        const auto path = Text(source.path);
        texture.Texture.Reset(Resolve<UTexture>(path, EKind::Texture));
        if (!texture.Texture.IsValid()) return Fail(TEXT("Missing Texture binding: ") + path);
        draw.Textures.Add(MoveTemp(texture));
    }
    return true;
}

// The Engine Material of a sprite or a metaball (slot 0), its textures and its parameter inputs (defaults and, for
// metaballs, graph sources).
bool FLiberaSpawnableRenderState::FImpl::ReadEngineMaterial(const std::vector<liberafx::draw::MaterialSlot>& materials,
    const std::vector<liberafx::draw::Texture>& textures, const std::vector<liberafx::draw::Input>& inputs, bool sprite,
    FDraw& material)
{
    using EKind = ELiberaPackageResourceKind;
    const auto* what = sprite ? TEXT("sprite") : TEXT("metaball");
    if (materials.size() != 1)
        return Fail(FString::Printf(TEXT("A %s Engine Material needs exactly one material slot."), what));
    if (materials[0].slot != 0) return Fail(FString::Printf(TEXT("Invalid %s Engine Material slot."), what));
    const auto identity = Text(materials[0].path);
    auto* resolved = Resolve<UMaterialInterface>(identity, EKind::Material);
    if (!resolved) return Fail(FString::Printf(TEXT("Missing %s Material binding: "), what) + identity);
    material.Materials.Reset();
    material.Materials.Emplace(resolved);
    // #285: sprites are instances; the editor sets the instanced-static-mesh usage, otherwise the sprite is not drawn.
    if (sprite) CheckInstancedUsage(material, TEXT("sprite"));
    for (const auto& source : textures)
    {
        auto texture = FDraw::FTexture{source.slot, DescribedTextureParameter(source), {}};
        if (texture.Slot != 0) return Fail(FString::Printf(TEXT("Invalid %s Engine Material slot."), what));
        if (!Takes(resolved, texture.Parameter, TEXT("texture"))) return false;
        if (source.path.empty()) continue;
        const auto path = Text(source.path);
        texture.Texture.Reset(Resolve<UTexture>(path, EKind::Texture));
        if (!texture.Texture.IsValid()) return Fail(TEXT("Missing Texture binding: ") + path);
        material.Textures.Add(MoveTemp(texture));
    }
    for (const auto& source : inputs)
    {
        auto input = DescribedInput(source);
        if (!input.bMaterial || input.Slot != 0) return Fail(FString::Printf(TEXT("Invalid %s material input."), what));
        if (!Finite(input.Defaults)) return Fail(TEXT("Non-finite render defaults."));
        if (!Takes(resolved, input.Parameter, input.Kind)) return false;
        material.Inputs.Add(MoveTemp(input));
    }
    return true;
}
