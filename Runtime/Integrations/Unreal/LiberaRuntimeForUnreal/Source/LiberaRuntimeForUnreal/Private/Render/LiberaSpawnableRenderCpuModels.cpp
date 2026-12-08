// CPU Model Renderer: the bound StaticMesh drawn at every live particle as one instanced primitive.
// The Render Graph places each instance (position, xAxis, yAxis, zAxis, scale) in effect world space;
// its color goes to per-instance custom data 0-3.
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/LbCoordinateBasis.h"

bool FLiberaSpawnableRenderState::FImpl::ReadCpuModel(const TSharedPtr<FJsonObject>& object, FCpuParticleDraw& draw)
{
    auto id = FString{}, renderGraph = FString{};
    auto graphBytes = TArray<uint8>{};
    if (!object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, draw.Id) || !draw.Id.IsValid() ||
        !object->TryGetStringField(TEXT("renderGraph"), renderGraph) || renderGraph.IsEmpty() ||
        !FBase64::Decode(renderGraph, graphBytes) ||
        liberafx::RenderGraphProgram::load(graphBytes.GetData(), graphBytes.Num(), draw.RenderGraph) != liberafx::Result::Ok)
        return Fail(TEXT("CPU model renderer has no valid Render Graph."));
    const char* ids[] = {"position", "xAxis", "yAxis", "zAxis", "scale", "color"};
    const uint8 widths[] = {3, 3, 3, 3, 3, 4};
    for (auto slot = 0; slot < 6; ++slot)
    {
        const auto found = draw.RenderGraph->find(ids[slot]);
        if (found < 0 || draw.RenderGraph->output(static_cast<std::size_t>(found))->width != widths[slot])
            return Fail(TEXT("CPU model Render Graph lacks an output: ") + FString(ids[slot]));
        draw.ModelSlots[slot] = static_cast<int32>(draw.RenderGraph->output(static_cast<std::size_t>(found))->offset);
    }
    const auto rowValue = object->TryGetField(TEXT("drawMatrixRowNodeIds"));
    if (rowValue.IsValid() && rowValue->Type != EJson::Null)
    {
        const TArray<TSharedPtr<FJsonValue>>* rows = nullptr;
        if (!object->TryGetArrayField(TEXT("drawMatrixRowNodeIds"), rows) || rows->Num() != 4)
            return Fail(TEXT("CPU Draw Matrix requires four row IDs."));
        for (const auto& value : *rows)
        {
            auto text = FString{};
            auto row = FGuid{};
            if (!value.IsValid() || !value->TryGetString(text) || !FGuid::Parse(text, row) || !row.IsValid())
                return Fail(TEXT("Invalid CPU Draw Matrix row identity."));
            draw.DrawRows.Add(row);
        }
    }
    draw.bModel = true;
    draw.Mesh.Reset(draw.ModelDraw.Mesh.Get());
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuModel(const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    if (!MakeModelMaterials(system.ModelDraw, batch.ModelMaterials)) return false;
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
            auto* instance = UMaterialInstanceDynamic::Create(material, &Owner);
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
            material = instance;
        }
        material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
        materials.Emplace(material);
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuModel(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    auto* actor = Owner.GetOwner();
    auto* root = actor ? actor->GetRootComponent() : nullptr;
    if (!root || !batch.ModelEvaluator) return Fail(TEXT("A CPU model batch lost its actor root or evaluator."));
    const auto rootTransform = root->GetComponentTransform();
    // Simulation space -> host world, as for CPU sprites: the owner, or the authored Draw Matrix.
    auto drawWorld = Owner.EffectToHostMatrix() * rootTransform.ToMatrixWithScale();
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
        drawWorld = drawWorld * Owner.EffectToHostMatrix();
    }
    const auto basis = Owner.EffectCoordinateBasis();
    const auto effectDraw = drawWorld * Owner.EffectToHostMatrix().Inverse();
    double context[16];
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) context[row * 4 + column] = effectDraw.M[column][row];
    const auto ownerScale = drawWorld.GetScaledAxis(EAxis::X).Size();
    auto& evaluator = *batch.ModelEvaluator;
    if (evaluator.setContext(context, ownerScale / basis.unitsPerMetre) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU model Draw Matrix."));
    // The Render View: the player camera when there is one.
    auto view = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto* world = Owner.GetWorld();
    auto* controller = world ? world->GetFirstPlayerController() : nullptr;
    if (auto* camera = controller ? controller->PlayerCameraManager.Get() : nullptr)
    {
        const auto axes = FRotationMatrix(camera->GetCameraRotation());
        const auto forward = axes.GetUnitAxis(EAxis::X), right = axes.GetUnitAxis(EAxis::Y), up = axes.GetUnitAxis(EAxis::Z);
        const auto location = camera->GetCameraLocation();
        const double host[16]{forward.X, right.X, up.X, location.X, forward.Y, right.Y, up.Y, location.Y,
            forward.Z, right.Z, up.Z, location.Z, 0, 0, 0, 1};
        if (liberafx::renderViewFromHost(basis, host, view.data()) != liberafx::Result::Ok)
            return Fail(TEXT("Invalid CPU model Render View."));
    }
    if (evaluator.setView(view.data()) != liberafx::Result::Ok) return Fail(TEXT("Invalid CPU model Render View."));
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
        if (Owner.ReadCpuParticleRender(instance.Container, instance.Id, system.Id, offset, particles.GetData() + offset,
                chunk, written, customStride ? custom.GetData() + offset * customStride : nullptr, customStride) !=
                ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk))
            return Fail(TEXT("CPU model Render Graph input read failed."));
    }
    if (count > 0 && evaluator.evaluate(particles.GetData(), static_cast<std::size_t>(count),
            customStride ? custom.GetData() : nullptr, static_cast<std::size_t>(customStride), outputs.GetData()) != liberafx::Result::Ok)
        return Fail(TEXT("CPU model Render Graph evaluation failed."));
    batch.Transforms.Reset(count);
    batch.Colors.Reset(count);
    const auto* slots = system.ModelSlots;
    for (auto index = 0; index < count; ++index)
    {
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
        batch.Transforms.Add(FTransform(matrix));
        batch.Colors.Add(FLinearColor(row[slots[5]], row[slots[5] + 1], row[slots[5] + 2], row[slots[5] + 3]));
    }
    const auto visible = root->IsVisible() && !actor->IsHidden();
    if (!batch.Primitive.IsValid())
    {
        auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
        for (const auto& material : batch.ModelMaterials) materials.Add(material.Get());
        auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        if (!created->CreateWithInstances(Owner, system.Mesh.Get(), MakeArrayView(materials),
                batch.Transforms, batch.Colors, rootTransform))
            return Fail(TEXT("Could not create the CPU model primitive."));
        batch.Primitive = MoveTemp(created);
    }
    else if (!batch.Primitive->Update(batch.Transforms, batch.Colors, rootTransform))
    {
        return Fail(TEXT("Could not update the CPU model primitive."));
    }
    batch.Primitive->SetVisible(visible);
    return true;
}
