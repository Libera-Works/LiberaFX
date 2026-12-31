// CPU Model Renderer: the bound StaticMesh drawn at every live particle. The Render Graph places each instance
// (position, xAxis, yAxis, zAxis, scale) in effect world space; its color goes to per-instance custom data 0-3 on an
// instanced primitive, or to UV6/UV7 on the vertex-expansion route (#285 stage 2, LiberaSpawnableRenderCpuModelsGpu.cpp:
// the route follows the materials, which the plugin never changes).
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaGraphics.h"
#include "LiberaSharedMaterials.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "Render/LiberaCameraProjection.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralScope.h"
#include "Transport/LiberaNativeState.h"
#include "liberafx/engine/Renderer/LbRibbonAdapterDefinition.h"
#include <array>

bool FLiberaSpawnableRenderState::FImpl::ReadCpuModel(const liberafx::draw::Draw& description,
    const FDefinition& definition, FCpuParticleDraw& draw)
{
    // Core checked the Render Graph's outputs (position, xAxis, yAxis, zAxis, scale, color) and merged the card's
    // Material pin (an Engine Material) into the model's slots, textures and parameters.
    draw.Id = Guid(description.nodeId);
    draw.SystemId = Guid(description.systemNodeId);
    draw.RenderGraph = description.renderGraph;
    draw.Parameters = description.materialParameters; // #300
    if (const auto wrong = LiberaMaterialParameterList::Check(draw.Parameters); !wrong.IsEmpty()) return Fail(wrong);
    draw.SortMode = description.sortMode;
    draw.SortMethod = description.sortMethod;
    draw.SortResolution = description.sortResolution;
    for (auto slot = 0; slot < 6; ++slot) draw.ModelSlots[slot] = description.renderSlots[slot];
    if (description.drawMatrix)
        for (const auto& row : *description.drawMatrix) draw.DrawRows.Add(Guid(row));
    if (description.proceduralModel)
    {
        // The procedural scope draws the generated mesh with its Procedural Material (or white), or an Engine Material (#380).
        draw.ProceduralModel = Guid(*description.proceduralModel).ToString(EGuidFormats::DigitsWithHyphens).ToLower();
        if (description.proceduralMaterial)
            draw.ProceduralMaterial = Guid(*description.proceduralMaterial).ToString(EGuidFormats::DigitsWithHyphens).ToLower();
        const auto moving = LiberaProcedural::IsVertexAnimation(definition.Procedural, draw.ProceduralModel); // #351
        if (description.model && !description.model->materials.empty())
        {
            if (moving) return Fail(TEXT("A Vertex Animation takes a Procedural Material, not an Engine Material."));
            if (description.proceduralMaterial) return Fail(TEXT("A Procedural Model takes one material."));
            draw.ModelDraw.Id = draw.Id;
            draw.ModelDraw.Materials.Emplace(); // its one slot, without a material of its own
            if (!ReadModelMaterials(*description.model, draw.ModelDraw)) return false;
            CheckInstancedUsage(draw.ModelDraw, TEXT("model"));
        }
        else if (!ReadProceduralModelMaster(definition, draw)) return false;
        draw.bModel = true;
        // The CPU path writes the place in the animation into each instance; the GPU chain is a stage of its own (vertex-animation.md).
        if (!moving) ConfigureCpuModelOnGpu(description, draw);
        return true;
    }
    if (description.proceduralMaterial)
    {
        // #380: the master that draws a Procedural Model draws the engine's mesh, on every slot. A Nanite mesh draws its fallback mesh:
        // the instanced primitive is no Nanite one, and the master reads instance values in its vertex shader.
        if (!description.model || !description.model->materials.empty()) return Fail(TEXT("A Model Renderer takes one material."));
        const auto asset = Text(description.model->assetPath);
        draw.Mesh.Reset(Resolve<UStaticMesh>(asset, ELiberaPackageResourceKind::Model, true));
        if (!draw.Mesh.IsValid()) return Fail(TEXT("Missing StaticMesh binding: ") + asset);
        draw.ProceduralMaterial = Guid(*description.proceduralMaterial).ToString(EGuidFormats::DigitsWithHyphens).ToLower();
        draw.bModel = true;
        if (!ReadProceduralModelMaster(definition, draw)) return false;
        ConfigureCpuModelOnGpu(description, draw);
        return true;
    }
    if (!description.model || !ReadModel(*description.model, draw.Id, draw.ModelDraw)) return false;
    draw.bModel = true;
    draw.Mesh.Reset(draw.ModelDraw.Mesh.Get());
    // #285: instances only; a material without the instanced-static-mesh usage leaves this renderer undrawn.
    CheckInstancedUsage(draw.ModelDraw, TEXT("model"));
    ConfigureCpuModelOnGpu(description, draw);
    return true;
}

// #342: the instanced master of a Procedural Model or Material, with the blend and sides of its Procedural Material (CPU and GPU models).
bool FLiberaSpawnableRenderState::FImpl::ReadProceduralModelMaster(const FDefinition& definition, FCpuParticleDraw& draw)
{
    auto error = FString{};
    const auto surface = LiberaProcedural::Surface(definition.Procedural, draw.ProceduralMaterial);
    draw.Material.Reset(LiberaProceduralMaterial::ResolveSprite(surface.Blend, error, surface.bDoubleSided,
        LiberaProcedural::IsVertexAnimation(definition.Procedural, draw.ProceduralModel)));
    return draw.Material.IsValid() || Fail(error);
}

// #285 stage 2: a Render Graph the compiler lowered to a GPU program draws through the GPU chain.
void FLiberaSpawnableRenderState::FImpl::ConfigureCpuModelOnGpu(const liberafx::draw::Draw& description, FCpuParticleDraw& draw)
{
    if (!description.gpuRenderGraph || !LiberaRunsGpuPrograms(Owner.GetWorld())) return;
    auto models = MakeShared<FLiberaGpuCpuSprites, ESPMode::ThreadSafe>();
    if (!models->Configure(description)) return;
    draw.GpuProgram = *description.gpuRenderGraph;
    draw.GpuSprites = models;
}

// #285: a Procedural Model is instanced like any model: the scope's mesh (a new one when its triangles changed: the
// primitives are made again) with the instanced procedural master in the particle colour, as GPU models draw it.
bool FLiberaSpawnableRenderState::FImpl::UpdateCpuProceduralModel(const FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    auto error = FString{};
    if (!instance.Procedural) return Fail(TEXT("A procedural model renderer has no procedural scope."));
    auto* mesh = instance.Procedural->GetModelMesh(system.ProceduralModel, error);
    if (!mesh && !instance.Procedural->IsEmptyModel(system.ProceduralModel)) return Fail(error);
    if (batch.ModelMesh.Get() != mesh)
    {
        batch.Primitive.Reset();
        batch.GpuSpritePrimitive.Reset();
        batch.GpuSpriteCapacity = 0;
        batch.ModelFrame.Reset();
        batch.ModelMesh.Reset(mesh);
    }
    return !mesh || system.HasModelMaterials() || UpdateProceduralModelMaterial(instance, system, batch, 1); // #380: an Engine Material was made with the batch
}

// The instanced procedural master in the particle colour, with the renderer's Procedural Material (or white), on every slot of the mesh.
bool FLiberaSpawnableRenderState::FImpl::UpdateProceduralModelMaterial(const FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 slots)
{
    if (batch.ModelMaterials.IsEmpty())
    {
        auto* created = UMaterialInstanceDynamic::Create(system.Material.Get(), &Owner);
        if (!created) return Fail(TEXT("Could not create a Procedural Model material."));
        created->SetTextureParameterValue(TEXT("Texture"), LiberaProceduralMaterial::WhiteTexture());
        created->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), LiberaInstanceParameters::ModelValues(system.Parameters));
        if (!system.ProceduralModel.IsEmpty()) instance.Procedural->BindMovement(system.ProceduralModel, *created); // #351
        batch.ModelMaterials.Init(TStrongObjectPtr<UMaterialInterface>(created), slots);
    }
    if (system.ProceduralMaterial.IsEmpty()) return true;
    auto* material = CastChecked<UMaterialInstanceDynamic>(batch.ModelMaterials[0].Get());
    return instance.Procedural->BindMaterial(system.ProceduralMaterial, material) ||
        Fail(TEXT("Cannot bind a CPU model's Procedural Material."));
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuModel(const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    if (system.HasModelMaterials() && !MakeModelMaterials(system.ModelDraw, batch.ModelMaterials)) return false;
    auto evaluator = std::unique_ptr<liberafx::RenderGraphEvaluator>{};
    if (!system.RenderGraph || liberafx::RenderGraphEvaluator::create(system.RenderGraph, evaluator) != liberafx::Result::Ok)
        return Fail(TEXT("Could not create the CPU model Render Graph evaluator."));
    batch.ModelEvaluator = std::move(evaluator);
    return true;
}

// The materials of a particle model renderer's model: its slots, with the authored material parameters and textures.
bool FLiberaSpawnableRenderState::FImpl::MakeModelMaterials(const FDraw& draw,
    TArray<TStrongObjectPtr<UMaterialInterface>>& materials)
{
    for (auto slot = 0; slot < draw.Materials.Num(); ++slot)
    {
        const auto parameterized = draw.Inputs.ContainsByPredicate([&](const auto& input) { return input.bMaterial && input.Slot == slot; }) ||
            draw.Textures.ContainsByPredicate([&](const auto& texture) { return texture.Slot == slot; });
        auto* material = draw.Materials[slot].Get();
        if (parameterized)
        {
            // #300: one instance for every effect, unless an input is wired (UpdateModelMaterialInputs sets it each frame).
            const auto constant = !draw.Inputs.ContainsByPredicate(
                [&](const auto& input) { return input.bMaterial && input.Slot == slot && input.Source.IsValid(); });
            auto* instance = UMaterialInstanceDynamic::Create(material, constant ? static_cast<UObject*>(GetTransientPackage()) : &Owner);
            if (!instance) return Fail(TEXT("Could not create a CPU model material."));
            for (const auto& input : draw.Inputs)
            {
                if (!input.bMaterial || input.Slot != slot) continue;
                if (input.Kind == TEXT("scalar")) instance->SetScalarParameterValueByInfo(input.Parameter, input.Defaults.X);
                else instance->SetVectorParameterValueByInfo(input.Parameter,
                    FLinearColor(input.Defaults.X, input.Defaults.Y, input.Defaults.Z, input.Defaults.W));
            }
            for (const auto& texture : draw.Textures)
                if (texture.Slot == slot) instance->SetTextureParameterValueByInfo(texture.Parameter, texture.Texture.Get());
            material = constant ? LiberaSharedMaterials::Share(instance) : instance;
        }
        // The material is never changed (#285): no usage flag is set; the route follows the flags it has.
        materials.Emplace(material);
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ApplyMaterialInput(const FInstance& instance, const FInput& input,
    UMaterialInstanceDynamic& material, const TCHAR* what)
{
    auto values = std::array<double, 4>{input.Defaults.X, input.Defaults.Y, input.Defaults.Z, input.Defaults.W};
    uint8 sourceId[16]{};
    LiberaNodeIdBytes(input.Source, sourceId);
    const auto result = liberafx::ribbon_adapter::readInputValue(sourceId, static_cast<uint32>(input.Component),
        static_cast<uint32>(input.Width), [this, &instance, &input](const uint8*, double* out, uint8& width) -> LiberaResult
        {
            auto source = FVector4{};
            auto count = int32{};
            const auto read = instance.Container.IsValid()
                ? Owner.ReadChildValue(instance.Container, instance.Id, input.Source, source, count)
                : Owner.ReadRootValue(input.Source, source, count);
            width = static_cast<uint8>(count);
            for (auto lane = 0; lane < 4; ++lane) out[lane] = source[lane];
            return static_cast<LiberaResult>(read);
        }, values);
    if (result != LIBERA_OK)
    {
        return Fail(result == LIBERA_NON_FINITE ? FString::Printf(TEXT("A %s material input is not finite."), what)
            : FString::Printf(TEXT("A %s cannot read its material input's source value."), what));
    }
    if (input.Kind == TEXT("scalar"))
        material.SetScalarParameterValueByInfo(input.Parameter, static_cast<float>(values[0]));
    else
        material.SetVectorParameterValueByInfo(input.Parameter, FLinearColor(static_cast<float>(values[0]), static_cast<float>(values[1]),
            static_cast<float>(values[2]), static_cast<float>(values[3])));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateModelMaterialInputs(const FInstance& instance, const FDraw& draw,
    const TArray<TStrongObjectPtr<UMaterialInterface>>& materials)
{
    for (const auto& input : draw.Inputs)
    {
        if (!input.bMaterial || !input.Source.IsValid() || !materials.IsValidIndex(input.Slot))
        {
            continue;
        }
        auto* material = Cast<UMaterialInstanceDynamic>(materials[input.Slot].Get());
        if (!material)
        {
            continue;
        }
        if (!ApplyMaterialInput(instance, input, *material, TEXT("model"))) return false;
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuModel(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    auto* actor = Owner.GetOwner();
    auto* root = actor ? actor->GetRootComponent() : nullptr;
    if (!actor || !batch.ModelEvaluator) return Fail(TEXT("A CPU model batch lost its actor or evaluator."));
    if (!system.ModelDraw.NotDrawn.IsEmpty())
    {
        // #285: a material lacks the instanced-static-mesh usage (warned once, in the statistics): nothing is drawn.
        batch.Primitive.Reset();
        batch.GpuSpritePrimitive.Reset();
        batch.GpuSpriteCapacity = 0;
        batch.BatchMember.Reset();
        batch.ModelFrame.Reset();
        batch.ModelRoute = TEXT("not-drawn");
        return true;
    }
    if (!system.ProceduralModel.IsEmpty())
    {
        if (!UpdateCpuProceduralModel(instance, system, batch)) return false;
    }
    else
    {
        batch.ModelMesh.Reset(system.Mesh.Get());
        if (!system.ProceduralMaterial.IsEmpty()) // #380
        {
            if (!instance.Procedural) return Fail(TEXT("A Procedural Material has no procedural scope."));
            if (!UpdateProceduralModelMaterial(instance, system, batch, FMath::Max(1, system.Mesh->GetStaticMaterials().Num()))) return false;
        }
    }
    if (!batch.ModelMesh.IsValid())
    {
        batch.BatchMember.Reset();
        batch.ModelRoute = TEXT("no-triangles");
        return true;
    }
    // Simulation space -> host world: the authored Draw Matrix. Unconnected means identity, the host world
    // origin under the effect basis; the owner actor's transform is never applied implicitly.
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
                return Fail(TEXT("Could not read CPU Draw Matrix."));
            for (auto column = 0; column < 4; ++column) drawWorld.M[column][row] = value[column];
        }
        drawWorld = drawWorld * Owner.EffectToWorldMatrix();
    }
    const auto basis = Owner.EffectCoordinateBasis();
    const auto effectDraw = drawWorld * Owner.EffectToWorldMatrix().Inverse();
    double context[16];
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) context[row * 4 + column] = effectDraw.M[column][row];
    // #162 one rule in every engine (Unity, Godot, GPU): Render Particle Size carries the renderer's Draw scale only,
    // never the owner's or the Draw Matrix's scale.
    auto& evaluator = *batch.ModelEvaluator;
    if (evaluator.setContext(context, static_cast<double>(system.DrawScale)) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU model Draw Matrix."));
    // The Render View: the camera of the scope's Render View, the same one sprites and metaballs use (#128).
    auto view = std::array<double, 16>{};
    auto projection = std::array<double, 4>{};
    if (!ReadRenderGraphView(view.data(), projection.data(), instance.Definition->RenderView) ||
        evaluator.setView(view.data(), projection.data()) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU model Render View."));
    if (SetLiberaRenderGraphQuality(evaluator, Owner, instance.Container, instance.Id) != liberafx::Result::Ok) return Fail(TEXT("Could not set the CPU model quality tier."));
    const auto visible = (!root || root->IsVisible()) && !actor->IsHidden() && !BudgetHidden();
    const auto* slots = system.ModelSlots;
    if (CpuModelOnGpu(system))
    {
        // #625: a mirrored model is right from its first frame on. Later ones are found by the GPU (FLiberaGpuMirrorWatch).
        const auto sign = effectDraw.Determinant() < 0 ? -1 : 1;
        if (count > 0 && batch.MirrorSign != sign)
        {
            constexpr auto first = 256;
            const auto looked = FMath::Min(count, first);
            const auto width = static_cast<int32>(evaluator.program().stride()), custom = static_cast<int32>(evaluator.program().customSlotCount());
            auto some = TArray<liberafx::RenderParticle>{};
            auto extra = TArray<double>{}, rows = TArray<double>{};
            some.SetNumUninitialized(looked);
            extra.SetNumZeroed(looked * custom);
            rows.SetNumUninitialized(looked * width);
            auto written = SIZE_T{};
            if (Owner.ReadCpuParticleRender(instance.Container, instance.Id, system.SystemId, 0, some.GetData(), looked, written,
                    custom ? extra.GetData() : nullptr, custom) == ELiberaRuntimeResult::Ok && written == static_cast<SIZE_T>(looked) &&
                evaluator.evaluate(some.GetData(), static_cast<std::size_t>(looked), custom ? extra.GetData() : nullptr,
                    static_cast<std::size_t>(custom), rows.GetData()) == liberafx::Result::Ok)
            {
                batch.MirrorSign = sign;
                for (auto index = 0; index < looked && !batch.bMirrored; ++index)
                {
                    const auto at = [row = rows.GetData() + index * width](int32 slot) { return FVector(row[slot], row[slot + 1], row[slot + 2]); };
                    const auto scale = at(slots[4]);
                    batch.bMirrored = FVector::DotProduct(FVector::CrossProduct(at(slots[1]), at(slots[2])), at(slots[3])) * scale.X * scale.Y * scale.Z < 0;
                }
            }
        }
        return UpdateCpuModelOnGpu(instance, system, batch, count, context, view.data(), projection.data(), visible);
    }
    // The paths never share a primitive: switching (the cvar) removes the GPU chain's.
    batch.GpuSpritePrimitive.Reset();
    batch.BatchMember.Reset();
    batch.GpuSpriteCapacity = 0;
    batch.ModelFrame.Reset();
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
            return Fail(TEXT("CPU model Render Graph input read failed."));
    }
    if (count > 0 && evaluator.evaluate(particles.GetData(), static_cast<std::size_t>(count),
            customStride ? custom.GetData() : nullptr, static_cast<std::size_t>(customStride), outputs.GetData()) != liberafx::Result::Ok)
        return Fail(TEXT("CPU model Render Graph evaluation failed."));
    auto order = TArray<uint32>{};
    auto keys = TArray<float>{};
    if (!LiberaParticleDrawOrder({system.SortMode, system.SortMethod, system.SortResolution}, view.data(), outputs, stride, system.ModelSlots[0], particles, count, keys, order))
        return Fail(TEXT("Could not sort the CPU model particles."));
    batch.Transforms.Reset(count);
    batch.Colors.Reset(count);
    const auto hostOrigin = Owner.EffectOriginHost();
    for (auto rank = 0; rank < count; ++rank)
    {
        const auto index = static_cast<int32>(order[rank]);
        const auto* row = outputs.GetData() + index * stride;
        // Effect-world model matrix (columns: axes times scale, then position), conjugated into the host.
        double model[16]{};
        for (auto axis = 0; axis < 3; ++axis)
            for (auto lane = 0; lane < 3; ++lane) model[lane * 4 + axis] = row[slots[1 + axis] + lane] * row[slots[4] + axis];
        for (auto lane = 0; lane < 3; ++lane) model[lane * 4 + 3] = row[slots[0] + lane];
        model[15] = 1;
        double host[16];
        if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Transform, true, model, 16, host) != liberafx::Result::Ok)
            return Fail(TEXT("CPU model transform is not finite."));
        auto matrix = FMatrix::Identity;
        for (auto r = 0; r < 4; ++r)
            for (auto c = 0; c < 4; ++c) matrix.M[c][r] = host[r * 4 + c];
        matrix.SetOrigin(matrix.GetOrigin() + hostOrigin); // #144 stage 5: relative to O -> host world, in double
        batch.Transforms.Add(FTransform(matrix));
        batch.Colors.Add(FLinearColor(row[slots[5]], row[slots[5] + 1], row[slots[5] + 2], row[slots[5] + 3]));
    }
    batch.SpriteChannels.Reset();
    const auto extraStride = LiberaInstanceParameters::Append(system.Parameters, outputs, stride, order, count, count, 0,
        basis, batch.SpriteChannels); // #300
    // The primitive frame only keeps instance matrices local for precision: the draw origin, no rotation.
    const auto rootTransform = FTransform(drawWorld.GetOrigin());
    // Graph-driven material inputs (an Engine Model's material pins): this instance's source values.
    if (!UpdateModelMaterialInputs(instance, system.ModelDraw, batch.ModelMaterials))
    {
        return false;
    }
    batch.ModelRoute = TEXT("instanced-cpu");
    const auto vertexReach = system.Parameters.reach(outputs.GetData(), stride, count) * basis.unitsPerMetre; // #375
    if (!batch.Primitive.IsValid())
    {
        auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
        for (const auto& material : batch.ModelMaterials) materials.Add(material.Get());
        auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        created->Placement = InstancePlacement(system.Placement, instance);
        created->bVertexOffset = LiberaInstanceParameters::MovesVertices(system.Parameters);
        created->bSplitMirrored = true;
        created->VertexReach = vertexReach;
        if (!created->CreateWithInstances(Owner, batch.ModelMesh.Get(), MakeArrayView(materials),
                batch.Transforms, batch.Colors, rootTransform, {}, batch.SpriteChannels, extraStride))
            return Fail(TEXT("Could not create the CPU model primitive."));
        batch.Primitive = MoveTemp(created);
    }
    else if (batch.Primitive->VertexReach = vertexReach;
        !batch.Primitive->Update(batch.Transforms, batch.Colors, rootTransform, {}, batch.SpriteChannels))
    {
        return Fail(TEXT("Could not update the CPU model primitive."));
    }
    batch.Primitive->SetVisible(visible);
    return true;
}
