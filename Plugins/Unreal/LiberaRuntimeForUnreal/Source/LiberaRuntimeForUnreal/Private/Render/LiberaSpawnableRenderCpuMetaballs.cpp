// CPU Metaball Renderer (docs/design/metaball-renderer.md): evaluates the metaball Render Graph
// (position, radius, weight, color) for the render camera, builds a fused Marching Cubes mesh with
// Core's LbMetaballMesher and uploads it to a dynamic mesh primitive (FLiberaNativeRibbonPrimitive).
// The surface draws with its Material pin: an Engine Material (textures, inputs and Fluid generated
// textures), a Procedural Material, or the built-in vertex-colour surface. A dynamic mesh uses the
// local vertex factory, so the material needs no instanced-mesh usage flag.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSharedMaterials.h"
#include "LiberaProceduralMaterial.h"
#include "Transport/LiberaTaskScheduler.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

bool FLiberaSpawnableRenderState::FImpl::ReadCpuMetaball(const liberafx::draw::Draw& description,
    const FDefinition& definition, FCpuParticleDraw& draw)
{
    // Core checked the Render Graph's outputs (position, radius, weight, color) and the surface settings.
    draw.Id = Guid(description.nodeId);
    draw.SystemId = Guid(description.systemNodeId);
    draw.RenderGraph = description.renderGraph;
    for (auto slot = 0; slot < 4; ++slot) draw.MetaballSlots[slot] = description.renderSlots[slot];
    draw.MetaballIsoLevel = static_cast<float>(description.metaball.isoLevel);
    draw.MetaballVoxelSize = static_cast<float>(description.metaball.voxelSize);
    draw.MetaballMaxGridResolution = static_cast<int32>(description.metaball.maxGridResolution);
    if (description.drawMatrix)
        for (const auto& row : *description.drawMatrix) draw.DrawRows.Add(Guid(row));
    // The Material pin: a Procedural Material, or an Engine Material with its textures and inputs.
    if (description.proceduralMaterial)
    {
        if (!description.materials.empty())
            return Fail(TEXT("A CPU metaball takes either a Procedural Material or an Engine Material."));
        draw.ProceduralMaterial = Guid(*description.proceduralMaterial).ToString(EGuidFormats::DigitsWithHyphens).ToLower();
        if (!ReadMetaballProcedural(definition, draw)) return false;
    }
    else if (!description.materials.empty())
    {
        if (!ReadEngineMaterial(description.materials, description.textures, description.inputs, false, draw.SpriteMaterial))
            return false;
        draw.Material.Reset(draw.SpriteMaterial.Materials[0].Get());
        draw.bCustomMaterial = true;
    }
    draw.bMetaball = true;
    return true;
}

// The surface material of one CPU or GPU metaball: a dynamic instance of the Engine Material (its textures
// and input defaults set), of the procedural master (bound each frame), or of the built-in surface (the
// procedural master's unlit vertex colour, docs/site/engine-differences.md).
UMaterialInstanceDynamic* FLiberaSpawnableRenderState::FImpl::MakeMetaballMaterial(const FCpuParticleDraw& system)
{
    auto* base = system.Material.Get();
    if (!base)
    {
        auto error = FString{};
        base = LiberaProceduralMaterial::Resolve(liberafx::procedural_adapter::Blend::Alpha, false, error);
        if (!base)
        {
            Fail(error);
            return nullptr;
        }
    }
    const auto constant = HasConstantMaterial(system);
    auto* material = UMaterialInstanceDynamic::Create(base, constant ? static_cast<UObject*>(GetTransientPackage()) : &Owner);
    if (!material)
    {
        Fail(TEXT("Could not create a metaball material."));
        return nullptr;
    }
    if (!system.bCustomMaterial)
    {
        // Built-in surface and procedural master: white with full emission until a procedural texture is bound.
        material->SetTextureParameterValue(TEXT("Texture"), LiberaProceduralMaterial::WhiteTexture());
        material->SetScalarParameterValue(TEXT("Emission"), 1.0f);
    }
    for (const auto& input : system.SpriteMaterial.Inputs)
    {
        if (!input.bMaterial) continue;
        if (input.Kind == TEXT("scalar")) material->SetScalarParameterValueByInfo(input.Parameter, input.Defaults.X);
        else material->SetVectorParameterValueByInfo(input.Parameter,
            FLinearColor(input.Defaults.X, input.Defaults.Y, input.Defaults.Z, input.Defaults.W));
    }
    for (const auto& texture : system.SpriteMaterial.Textures)
        material->SetTextureParameterValueByInfo(texture.Parameter, texture.Texture.Get());
    return constant ? LiberaSharedMaterials::Share(material) : material;
}

// #342: the procedural master of the metaball's Procedural Material, with its blend and sides (CPU and GPU metaballs).
bool FLiberaSpawnableRenderState::FImpl::ReadMetaballProcedural(const FDefinition& definition, FCpuParticleDraw& draw)
{
    auto error = FString{};
    const auto surface = LiberaProcedural::Surface(definition.Procedural, draw.ProceduralMaterial);
    draw.Material.Reset(LiberaProceduralMaterial::Resolve(surface.Blend, surface.bDoubleSided, error));
    return draw.Material.IsValid() || Fail(error);
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuMetaball(const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    auto evaluator = std::unique_ptr<liberafx::RenderGraphEvaluator>{};
    if (!system.RenderGraph || liberafx::RenderGraphEvaluator::create(system.RenderGraph, evaluator) != liberafx::Result::Ok)
        return Fail(TEXT("Could not create the CPU metaball Render Graph evaluator."));
    batch.ModelEvaluator = std::move(evaluator);
    auto* material = MakeMetaballMaterial(system);
    if (!material) return false;
    batch.MetaballMaterial.Reset(material);
    return true;
}

uint64 FLiberaSpawnableRenderState::MetaballBuilds = 0;

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuMetaball(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    auto* actor = Owner.GetOwner();
    if (!actor || !batch.ModelEvaluator || !batch.MetaballMaterial.IsValid())
        return Fail(TEXT("A CPU metaball batch lost its actor, evaluator or material."));

    // Simulation space -> host world: the authored Draw Matrix (identity when unconnected) under the effect basis.
    // #144 stage 5: effect values are relative to the instance origin O; EffectToWorld adds it (double).
    auto drawWorld = Owner.EffectToWorldMatrix();
    if (!system.DrawRows.IsEmpty())
    {
        for (auto row = 0; row < 4; ++row)
        {
            FVector4 value;
            auto width = int32{};
            const auto read = instance.Container.IsValid()
                ? Owner.ReadChildValue(instance.Container, instance.Id, system.DrawRows[row], value, width)
                : Owner.ReadRootValue(system.DrawRows[row], value, width);
            if (read != ELiberaRuntimeResult::Ok || width != 4 || !Finite(value))
                return Fail(TEXT("Could not read CPU Metaball Draw Matrix."));
            for (auto column = 0; column < 4; ++column) drawWorld.M[column][row] = value[column];
        }
        drawWorld = drawWorld * Owner.EffectToWorldMatrix();
    }

    const auto effectDraw = drawWorld * Owner.EffectToWorldMatrix().Inverse();
    double context[16];
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) context[row * 4 + column] = effectDraw.M[column][row];
    // #162 one rule in every engine (Unity, Godot, GPU): Render Particle Size carries the renderer's Draw scale only,
    // never the owner's or the Draw Matrix's scale.
    auto& evaluator = *batch.ModelEvaluator;
    if (evaluator.setContext(context, static_cast<double>(system.DrawScale)) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU metaball Draw Matrix."));

    // The Render View: the effect's camera override, the player camera or the editor viewport.
    auto view = std::array<double, 16>{};
    auto projection = std::array<double, 4>{};
    if (!ReadRenderGraphView(view.data(), projection.data(), instance.Definition->RenderView) ||
        evaluator.setView(view.data(), projection.data()) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU metaball Render View."));
    if (SetLiberaRenderGraphQuality(evaluator, Owner, instance.Container, instance.Id) != liberafx::Result::Ok) return Fail(TEXT("Could not set the CPU metaball quality tier."));

    const auto& program = evaluator.program();
    const auto customStride = static_cast<int32>(program.customSlotCount());
    const auto stride = static_cast<int32>(program.stride());
    auto particles = TArray<liberafx::RenderParticle>{};
    auto custom = TArray<double>{};
    auto outputs = TArray<double>{};
    particles.SetNumUninitialized(count);
    custom.SetNumZeroed(count * customStride);
    outputs.SetNumUninitialized(count * stride);
    for (auto offset = 0; offset < count; offset += 256)
    {
        const auto chunk = FMath::Min(256, count - offset);
        SIZE_T written = 0;
        if (Owner.ReadCpuParticleRender(instance.Container, instance.Id, system.SystemId, offset, particles.GetData() + offset,
                chunk, written, customStride ? custom.GetData() + offset * customStride : nullptr, customStride) !=
                ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk))
            return Fail(TEXT("CPU metaball Render Graph input read failed."));
    }
    if (count > 0 && evaluator.evaluate(particles.GetData(), static_cast<std::size_t>(count),
            customStride ? custom.GetData() : nullptr, static_cast<std::size_t>(customStride), outputs.GetData()) != liberafx::Result::Ok)
        return Fail(TEXT("CPU metaball Render Graph evaluation failed."));

    // Core skips spheres with a non-finite or non-positive value (LbMetaballMesher.cpp).
    TArray<liberafx::metaball::Sphere> spheres;
    spheres.SetNumUninitialized(count);
    for (int32 i = 0; i < count; ++i)
    {
        const double* row = outputs.GetData() + i * stride;
        auto& s = spheres[i];
        for (auto axis = 0; axis < 3; ++axis) s.position[axis] = static_cast<float>(row[system.MetaballSlots[0] + axis]);
        s.radius = static_cast<float>(row[system.MetaballSlots[1]]);
        s.weight = static_cast<float>(row[system.MetaballSlots[2]]);
        for (auto lane = 0; lane < 4; ++lane) s.color[lane] = static_cast<float>(row[system.MetaballSlots[3] + lane]);
    }

    const liberafx::metaball::Settings settings{system.MetaballIsoLevel, system.MetaballVoxelSize, system.MetaballMaxGridResolution};
    if (!batch.MetaballPrimitive)
    {
        batch.MetaballPrimitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
        batch.MetaballPrimitive->Placement = InstancePlacement(system.Placement, instance);
        if (!batch.MetaballPrimitive->Create(Owner, batch.MetaballMaterial.Get(), FTransform::Identity))
            return Fail(TEXT("Could not create CPU metaball primitive."));
    }

    // Graph-driven material inputs (the Engine Material's pins): this instance's source values.
    if (auto* material = Cast<UMaterialInstanceDynamic>(batch.MetaballMaterial.Get()))
    {
        for (const auto& input : system.SpriteMaterial.Inputs)
        {
            if (!input.bMaterial || !input.Source.IsValid()) continue;
            auto value = input.Defaults;
            auto source = FVector4{};
            auto width = int32{};
            const auto read = instance.Container.IsValid()
                ? Owner.ReadChildValue(instance.Container, instance.Id, input.Source, source, width)
                : Owner.ReadRootValue(input.Source, source, width);
            if (read != ELiberaRuntimeResult::Ok || input.Component + input.Width > width)
                return Fail(TEXT("A CPU metaball cannot read its material input's source value."));
            for (auto lane = 0; lane < input.Width; ++lane) value[lane] = source[input.Component + lane];
            if (!Finite(value)) return Fail(TEXT("A CPU metaball material input is not finite."));
            if (input.Kind == TEXT("scalar")) material->SetScalarParameterValueByInfo(input.Parameter, value.X);
            else material->SetVectorParameterValueByInfo(input.Parameter, FLinearColor(value.X, value.Y, value.Z, value.W));
        }
        // A Procedural Material: the scope's pixel program for this frame.
        if (!system.ProceduralMaterial.IsEmpty() && instance.Procedural)
            instance.Procedural->BindMaterial(system.ProceduralMaterial, material);
    }

    const auto* root = actor->GetRootComponent();
    const auto shown = !actor->IsHidden() && !BudgetHidden() && (!root || root->IsVisible());
    // #144 stage 5: vertices are relative to the instance origin O; the primitive sits at O (double).
    const auto origin = FTransform(Owner.EffectOriginHost());
    const FMatrix effectToHost = Owner.EffectToHostMatrix();
    // #492: balls at rest keep their surface. Its vertices have the basis in them. A hidden one is not built.
    if (!shown)
    {
        batch.MetaballPrimitive->SetVisible(false);
        return true;
    }
    if (!batch.MetaballMemory.mustBuild(spheres.GetData(), static_cast<std::size_t>(spheres.Num()), settings,
            &effectToHost.M[0][0], 16))
    {
        batch.MetaballPrimitive->SubmittedBytes = 0;
        batch.MetaballPrimitive->MoveTo(origin);
        batch.MetaballPrimitive->RefreshBounds();
        batch.MetaballPrimitive->SetVisible(batch.bMetaballSurface);
        return true;
    }
    // #499: a second renderer with the same balls (colour and Distortion of one system) uses the surface of the first one.
    if (LastMetaballFrom.mustBuild(spheres.GetData(), static_cast<std::size_t>(spheres.Num()), settings, nullptr, 0))
    {
        LastMetaball = liberafx::metaball::BuildMesh(spheres.GetData(), static_cast<std::size_t>(spheres.Num()), settings,
            FLiberaTaskScheduler::GetGameThreads());
        LastMetaballFrom.built();
        ++FLiberaSpawnableRenderState::MetaballBuilds;
    }
    const auto& mesh = LastMetaball;

    // The proxy swapped its previous arrays into these with the last upload; reuse them once it ran.
    batch.MetaballFence.Wait();
    batch.MetaballVertices.Reset(static_cast<int32>(mesh.vertices.size()));
    batch.MetaballIndices.Reset(static_cast<int32>(mesh.indices.size()));

    FBox box(ForceInit);
    for (const auto& v : mesh.vertices)
    {
        const FVector3f hostPos = FVector3f(FVector(effectToHost.TransformPosition(FVector(v.position[0], v.position[1], v.position[2]))));
        const FVector3f hostNormal = FVector3f(FVector(effectToHost.TransformVector(FVector(v.normal[0], v.normal[1], v.normal[2]))).GetSafeNormal());
        const FVector3f tangentX = (FMath::Abs(hostNormal.Z) < 0.9f
            ? FVector3f::CrossProduct(FVector3f(0.0f, 0.0f, 1.0f), hostNormal)
            : FVector3f::CrossProduct(FVector3f(1.0f, 0.0f, 0.0f), hostNormal)).GetSafeNormal();
        const FColor vertColor = FLinearColor(v.color[0], v.color[1], v.color[2], v.color[3]).ToFColor(true);
        batch.MetaballVertices.Add(FDynamicMeshVertex(hostPos, tangentX, hostNormal, FVector2f(v.uv[0], v.uv[1]), vertColor));
        box += FVector(hostPos);
    }
    batch.MetaballIndices.Append(reinterpret_cast<const uint32*>(mesh.indices.data()), static_cast<int32>(mesh.indices.size()));

    batch.bMetaballSurface = batch.MetaballIndices.Num() > 0;
    if (batch.bMetaballSurface)
    {
        batch.MetaballPrimitive->SetLocalBounds(FBoxSphereBounds(box));
        if (batch.MetaballPrimitive->SetGeometry(batch.MetaballVertices, batch.MetaballIndices, batch.MetaballFence, origin))
            batch.MetaballMemory.built();
    }
    else
    {
        batch.MetaballPrimitive->SubmittedBytes = 0;
        batch.MetaballMemory.built();
    }
    batch.MetaballPrimitive->SetVisible(batch.bMetaballSurface);
    return true;
}
