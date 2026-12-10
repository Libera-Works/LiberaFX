// CPU Model Renderer: the bound StaticMesh drawn at every live particle as one instanced primitive.
// The Render Graph places each instance (position, xAxis, yAxis, zAxis, scale) in effect world space;
// its color goes to per-instance custom data 0-3.
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/LbCoordinateBasis.h"
#include "Render/LiberaCameraProjection.h"

namespace
{
FString CanonicalModelId(const FString& text)
{
    auto parsed = FGuid{};
    return FGuid::Parse(text, parsed) ? parsed.ToString(EGuidFormats::DigitsWithHyphens).ToLower() : text;
}
}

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
    auto procedural = FString{};
    if (object->TryGetStringField(TEXT("proceduralModel"), procedural))
    {
        // The procedural scope draws the generated mesh with its Procedural Material (or white).
        if (procedural.IsEmpty() || object->HasField(TEXT("materials")))
            return Fail(TEXT("A Procedural Model takes a Procedural Material, not an Engine Material."));
        draw.ProceduralModel = CanonicalModelId(procedural);
        draw.bModel = true;
        return true;
    }
    if (object->HasField(TEXT("proceduralMaterial")))
        return Fail(TEXT("A Procedural Material on an Engine Model is not supported by the Unreal runtime yet."));
    // The renderer's Material pin (an Engine Material) replaces the model's slots, textures and parameters.
    if (!ReadModelMaterialOverride(object, draw.ModelDraw)) return false;
    draw.bModel = true;
    draw.Mesh.Reset(draw.ModelDraw.Mesh.Get());
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadModelMaterialOverride(const TSharedPtr<FJsonObject>& object, FDraw& draw)
{
    using EKind = ELiberaPackageResourceKind;
    const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
    if (!object->TryGetArrayField(TEXT("materials"), materials)) return true;
    auto slots = TSet<int32>{};
    for (const auto& value : *materials)
    {
        const auto entry = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto slot = double{};
        auto identity = FString{};
        if (!entry || !entry->TryGetNumberField(TEXT("slot"), slot) || slot != FMath::FloorToDouble(slot) ||
            !draw.Materials.IsValidIndex(static_cast<int32>(slot)) || slots.Contains(static_cast<int32>(slot)) ||
            !entry->TryGetStringField(TEXT("path"), identity))
            return Fail(TEXT("Invalid CPU model Material pin slot."));
        auto* material = Resolve<UMaterialInterface>(identity, EKind::Material);
        if (!material) return Fail(TEXT("Missing CPU model Material pin binding: ") + identity);
        slots.Add(static_cast<int32>(slot));
        draw.Materials[static_cast<int32>(slot)].Reset(material);
    }
    // Parameters and textures of replaced slots now belong to the pin's material.
    draw.Textures.RemoveAll([&](const auto& texture) { return slots.Contains(texture.Slot); });
    draw.Inputs.RemoveAll([&](const auto& input) { return input.bMaterial && slots.Contains(input.Slot); });
    const TArray<TSharedPtr<FJsonValue>>* textures = nullptr;
    if (object->TryGetArrayField(TEXT("textures"), textures))
    {
        for (const auto& value : *textures)
        {
            const auto textureObject = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto texture = FDraw::FTexture{};
            auto path = FString{};
            if (!textureObject || !ReadParameter(textureObject, texture.Parameter, texture.Slot) || !slots.Contains(texture.Slot) ||
                !textureObject->TryGetStringField(TEXT("path"), path) ||
                !HasParameter(draw.Materials[texture.Slot].Get(), texture.Parameter, TEXT("texture")))
                return Fail(TEXT("Requested CPU model Material pin texture parameter is unavailable."));
            if (path.IsEmpty()) continue;
            texture.Texture.Reset(Resolve<UTexture>(path, EKind::Texture));
            if (!texture.Texture.IsValid()) return Fail(TEXT("Missing Texture binding: ") + path);
            draw.Textures.Add(MoveTemp(texture));
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* inputs = nullptr;
    if (object->TryGetArrayField(TEXT("inputs"), inputs))
    {
        for (const auto& value : *inputs)
        {
            const auto inputObject = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
            const TSharedPtr<FJsonObject>* parameter = nullptr;
            const TArray<TSharedPtr<FJsonValue>>* defaults = nullptr;
            auto input = FInput{};
            if (!inputObject || !inputObject->TryGetStringField(TEXT("id"), input.Id) ||
                !inputObject->TryGetObjectField(TEXT("materialParameter"), parameter) ||
                !ReadParameter(*parameter, input.Parameter, input.Slot) || !slots.Contains(input.Slot) ||
                !inputObject->TryGetArrayField(TEXT("defaults"), defaults) || defaults->Num() < 1 || defaults->Num() > 4)
                return Fail(TEXT("Invalid CPU model Material pin input."));
            input.bMaterial = true;
            input.Width = defaults->Num();
            input.Kind = input.Width == 1 ? TEXT("scalar") : TEXT("vector");
            for (auto lane = 0; lane < input.Width; ++lane)
                if (!(*defaults)[lane].IsValid() || !(*defaults)[lane]->TryGetNumber(input.Defaults[lane]))
                    return Fail(TEXT("CPU model Material pin defaults must be numeric."));
            if (!Finite(input.Defaults) || !HasParameter(draw.Materials[input.Slot].Get(), input.Parameter, input.Kind))
                return Fail(TEXT("Requested CPU model Material pin parameter is unavailable."));
            auto source = FString{};
            if (inputObject->TryGetStringField(TEXT("sourceNodeId"), source) &&
                (!FGuid::Parse(source, input.Source) || !input.Source.IsValid()))
                return Fail(TEXT("Invalid CPU model Material pin source."));
            draw.Inputs.Add(MoveTemp(input));
        }
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuModel(const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    if (system.ProceduralModel.IsEmpty() && !MakeModelMaterials(system.ModelDraw, batch.ModelMaterials)) return false;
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
        auto value = input.Defaults;
        auto source = FVector4{};
        auto width = int32{};
        const auto read = instance.Container.IsValid()
            ? Owner.ReadChildValue(instance.Container, instance.Id, input.Source, source, width)
            : Owner.ReadRootValue(input.Source, source, width);
        if (read != ELiberaRuntimeResult::Ok || input.Component + input.Width > width)
        {
            return Fail(TEXT("A model cannot read its material input's source value."));
        }
        for (auto lane = 0; lane < input.Width; ++lane)
        {
            value[lane] = source[input.Component + lane];
        }
        if (!Finite(value))
        {
            return Fail(TEXT("A model material input is not finite."));
        }
        if (input.Kind == TEXT("scalar"))
        {
            material->SetScalarParameterValueByInfo(input.Parameter, value.X);
        }
        else
        {
            material->SetVectorParameterValueByInfo(input.Parameter, FLinearColor(value.X, value.Y, value.Z, value.W));
        }
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuModel(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    auto* actor = Owner.GetOwner();
    auto* root = actor ? actor->GetRootComponent() : nullptr;
    if (!actor || !batch.ModelEvaluator) return Fail(TEXT("A CPU model batch lost its actor or evaluator."));
    // Simulation space -> host world: the authored Draw Matrix. Unconnected means identity, the host world
    // origin under the effect basis; the owner actor's transform is never applied implicitly.
    auto drawWorld = Owner.EffectToHostMatrix();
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
    auto projection = std::array<double, 4>{liberafx::defaultRenderProjection[0], liberafx::defaultRenderProjection[1],
        liberafx::defaultRenderProjection[2], liberafx::defaultRenderProjection[3]};
    auto* world = Owner.GetWorld();
    auto* controller = world ? world->GetFirstPlayerController() : nullptr;
    if (auto* camera = controller ? controller->PlayerCameraManager.Get() : nullptr)
    {
        const auto axes = FRotationMatrix(camera->GetCameraRotation());
        const auto forward = axes.GetUnitAxis(EAxis::X), right = axes.GetUnitAxis(EAxis::Y), up = axes.GetUnitAxis(EAxis::Z);
        const auto location = camera->GetCameraLocation();
        const double host[16]{right.X, up.X, forward.X, location.X, right.Y, up.Y, forward.Y, location.Y,
            right.Z, up.Z, forward.Z, location.Z, 0, 0, 0, 1};
        if (liberafx::renderViewFromHost(basis, host, view.data()) != liberafx::Result::Ok)
            return Fail(TEXT("Invalid CPU model Render View."));
        // #124: the player camera's projection.
        const auto& pov = camera->GetCameraCacheView();
        const auto orthographic = pov.ProjectionMode == ECameraProjectionMode::Orthographic;
        const auto hostProjection = LiberaHostProjection(orthographic, camera->GetFOVAngle(), pov.OrthoWidth, pov.AspectRatio,
            orthographic ? pov.OrthoNearClipPlane : GNearClippingPlane);
        const double lens[4]{hostProjection.X, hostProjection.Y, hostProjection.Z, hostProjection.W};
        if (liberafx::renderProjectionFromHost(basis, lens, projection.data()) != liberafx::Result::Ok)
            return Fail(TEXT("Invalid CPU model Render View projection."));
    }
    if (evaluator.setView(view.data(), projection.data()) != liberafx::Result::Ok) return Fail(TEXT("Invalid CPU model Render View."));
    if (SetLiberaRenderGraphQuality(evaluator) != liberafx::Result::Ok) return Fail(TEXT("Could not set the CPU model quality tier."));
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
    const auto visible = (!root || root->IsVisible()) && !actor->IsHidden();
    // The primitive frame only keeps instance matrices local for precision: the draw origin, no rotation.
    const auto rootTransform = FTransform(drawWorld.GetOrigin());
    if (!system.ProceduralModel.IsEmpty())
    {
        auto error = FString{};
        if (!instance.Procedural ||
            !instance.Procedural->PresentModel(system.Id.ToString(EGuidFormats::DigitsWithHyphens).ToLower(),
                batch.Transforms, batch.Colors, visible, error, &system.Placement))
            return Fail(error.IsEmpty() ? FString(TEXT("A procedural model renderer has no procedural scope.")) : error);
        return true;
    }
    // Graph-driven material inputs (an Engine Model's material pins): this instance's source values.
    if (!UpdateModelMaterialInputs(instance, system.ModelDraw, batch.ModelMaterials))
    {
        return false;
    }
    if (!batch.Primitive.IsValid())
    {
        auto materials = TArray<TObjectPtr<UMaterialInterface>>{};
        for (const auto& material : batch.ModelMaterials) materials.Add(material.Get());
        auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        created->Placement = system.Placement;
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
