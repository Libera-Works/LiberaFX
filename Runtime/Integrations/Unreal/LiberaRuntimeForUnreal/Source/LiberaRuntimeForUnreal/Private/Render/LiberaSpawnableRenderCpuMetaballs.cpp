// CPU Metaball Renderer (docs/design/metaball-renderer.md): evaluates the metaball Render Graph
// (position, radius, weight, color) for the render camera, builds a fused Marching Cubes mesh with
// Core's LbMetaballMesher and uploads it to a dynamic mesh primitive (FLiberaNativeRibbonPrimitive).
// The surface draws with its Material pin: an Engine Material (textures, inputs and Fluid generated
// textures), a Procedural Material, or the built-in vertex-colour surface. A dynamic mesh uses the
// local vertex factory, so the material needs no instanced-mesh usage flag.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaProceduralMaterial.h"
#include "liberafx/LbCoordinateBasis.h"

namespace
{
FString CanonicalMetaballId(const FString& text)
{
    auto parsed = FGuid{};
    return FGuid::Parse(text, parsed) ? parsed.ToString(EGuidFormats::DigitsWithHyphens).ToLower() : text;
}
}

// The Material pin's Engine Material (slot 0), its textures and its inputs (defaults and graph sources).
bool FLiberaSpawnableRenderState::FImpl::ReadMetaballMaterial(const TSharedPtr<FJsonObject>& object, FDraw& material)
{
    using EKind = ELiberaPackageResourceKind;
    const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
    if (!object->TryGetArrayField(TEXT("materials"), materials) || materials->Num() != 1)
        return Fail(TEXT("A metaball Engine Material needs exactly one material slot."));
    const auto entry = (*materials)[0].IsValid() && (*materials)[0]->Type == EJson::Object ? (*materials)[0]->AsObject() : nullptr;
    auto identity = FString{};
    auto slot = double{};
    if (!entry || !entry->TryGetNumberField(TEXT("slot"), slot) || slot != 0 || !entry->TryGetStringField(TEXT("path"), identity))
        return Fail(TEXT("Invalid metaball Engine Material slot."));
    auto* resolved = Resolve<UMaterialInterface>(identity, EKind::Material);
    if (!resolved) return Fail(TEXT("Missing metaball Material binding: ") + identity);
    material.Materials.Reset();
    material.Materials.Emplace(resolved);
    const TArray<TSharedPtr<FJsonValue>>* textures = nullptr;
    if (object->TryGetArrayField(TEXT("textures"), textures))
    {
        for (const auto& value : *textures)
        {
            const auto textureObject = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto texture = FDraw::FTexture{};
            auto path = FString{};
            if (!textureObject || !ReadParameter(textureObject, texture.Parameter, texture.Slot) || texture.Slot != 0 ||
                !textureObject->TryGetStringField(TEXT("path"), path) ||
                !HasParameter(resolved, texture.Parameter, TEXT("texture")))
                return Fail(TEXT("Requested metaball material texture parameter is unavailable."));
            if (path.IsEmpty()) continue;
            texture.Texture.Reset(Resolve<UTexture>(path, EKind::Texture));
            if (!texture.Texture.IsValid()) return Fail(TEXT("Missing Texture binding: ") + path);
            material.Textures.Add(MoveTemp(texture));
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
            if (!inputObject || !inputObject->TryGetObjectField(TEXT("materialParameter"), parameter) ||
                !ReadParameter(*parameter, input.Parameter, input.Slot) || input.Slot != 0 ||
                !inputObject->TryGetArrayField(TEXT("defaults"), defaults) || defaults->Num() < 1 || defaults->Num() > 4)
                return Fail(TEXT("Invalid metaball material input."));
            inputObject->TryGetStringField(TEXT("id"), input.Id);
            input.bMaterial = true;
            input.Width = defaults->Num();
            input.Kind = input.Width == 1 ? TEXT("scalar") : TEXT("vector");
            for (auto lane = 0; lane < input.Width; ++lane)
                if (!(*defaults)[lane].IsValid() || !(*defaults)[lane]->TryGetNumber(input.Defaults[lane]))
                    return Fail(TEXT("Metaball material input defaults must be numeric."));
            if (!Finite(input.Defaults) || !HasParameter(resolved, input.Parameter, input.Kind))
                return Fail(TEXT("Requested metaball material parameter is unavailable."));
            auto source = FString{};
            if (inputObject->TryGetStringField(TEXT("sourceNodeId"), source) &&
                (!FGuid::Parse(source, input.Source) || !input.Source.IsValid()))
                return Fail(TEXT("Invalid metaball material input source."));
            material.Inputs.Add(MoveTemp(input));
        }
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadCpuMetaball(const TSharedPtr<FJsonObject>& object, FCpuParticleDraw& draw)
{
    auto id = FString{}, renderGraph = FString{};
    auto graphBytes = TArray<uint8>{};
    if (!object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, draw.Id) || !draw.Id.IsValid() ||
        !object->TryGetStringField(TEXT("renderGraph"), renderGraph) || renderGraph.IsEmpty() ||
        !FBase64::Decode(renderGraph, graphBytes) ||
        liberafx::RenderGraphProgram::load(graphBytes.GetData(), graphBytes.Num(), draw.RenderGraph) != liberafx::Result::Ok)
        return Fail(TEXT("CPU metaball renderer has no valid Render Graph."));

    const char* ids[] = {"position", "radius", "weight", "color"};
    const uint8 widths[] = {3, 1, 1, 4};
    for (auto slot = 0; slot < 4; ++slot)
    {
        const auto found = draw.RenderGraph->find(ids[slot]);
        if (found < 0 || draw.RenderGraph->output(static_cast<std::size_t>(found))->width != widths[slot])
            return Fail(TEXT("CPU metaball Render Graph lacks an output: ") + FString(ids[slot]));
        draw.MetaballSlots[slot] = static_cast<int32>(draw.RenderGraph->output(static_cast<std::size_t>(found))->offset);
    }

    auto iso = 0.5, voxel = 0.1, maxRes = 48.0;
    object->TryGetNumberField(TEXT("isoLevel"), iso);
    object->TryGetNumberField(TEXT("voxelSize"), voxel);
    object->TryGetNumberField(TEXT("maxGridResolution"), maxRes);
    if (!FMath::IsFinite(iso) || !FMath::IsFinite(voxel) || !FMath::IsFinite(maxRes))
        return Fail(TEXT("CPU metaball settings must be finite."));
    draw.MetaballIsoLevel = FMath::Clamp(static_cast<float>(iso), 0.01f, 100.0f);
    draw.MetaballVoxelSize = FMath::Clamp(static_cast<float>(voxel), 0.005f, 100.0f);
    draw.MetaballMaxGridResolution = FMath::Clamp(static_cast<int32>(maxRes), 8, 96);

    const auto rowValue = object->TryGetField(TEXT("drawMatrixRowNodeIds"));
    if (rowValue.IsValid() && rowValue->Type != EJson::Null)
    {
        const TArray<TSharedPtr<FJsonValue>>* rows = nullptr;
        if (!object->TryGetArrayField(TEXT("drawMatrixRowNodeIds"), rows) || rows->Num() != 4)
            return Fail(TEXT("CPU Metaball Draw Matrix requires four row IDs."));
        for (const auto& value : *rows)
        {
            auto text = FString{};
            auto row = FGuid{};
            if (!value.IsValid() || !value->TryGetString(text) || !FGuid::Parse(text, row) || !row.IsValid())
                return Fail(TEXT("Invalid CPU Metaball Draw Matrix row identity."));
            draw.DrawRows.Add(row);
        }
    }

    // The Material pin: a Procedural Material, or an Engine Material with its textures and inputs.
    auto procedural = FString{};
    if (object->TryGetStringField(TEXT("proceduralMaterial"), procedural))
    {
        if (procedural.IsEmpty() || object->HasField(TEXT("materials")))
            return Fail(TEXT("A CPU metaball takes either a Procedural Material or an Engine Material."));
        draw.ProceduralMaterial = CanonicalMetaballId(procedural);
    }
    else if (object->HasField(TEXT("materials")))
    {
        if (!ReadMetaballMaterial(object, draw.SpriteMaterial)) return false;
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
        base = LiberaProceduralMaterial::Resolve(false, false, error);
        if (!base)
        {
            Fail(error);
            return nullptr;
        }
    }
    auto* material = UMaterialInstanceDynamic::Create(base, &Owner);
    if (!material)
    {
        Fail(TEXT("Could not create a metaball material."));
        return nullptr;
    }
    if (!system.Material.IsValid())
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
    return material;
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

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuMetaball(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    auto* actor = Owner.GetOwner();
    if (!actor || !batch.ModelEvaluator || !batch.MetaballMaterial.IsValid())
        return Fail(TEXT("A CPU metaball batch lost its actor, evaluator or material."));

    // Simulation space -> host world: the authored Draw Matrix (identity when unconnected) under the effect basis.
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
                return Fail(TEXT("Could not read CPU Metaball Draw Matrix."));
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
        return Fail(TEXT("Invalid CPU metaball Draw Matrix."));

    // The Render View: the effect's camera override, the player camera or the editor viewport.
    auto view = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto location = FVector::ZeroVector;
    auto rotation = FQuat::Identity;
    if (ReadRenderCamera(location, rotation))
    {
        const auto axes = FRotationMatrix(rotation.Rotator());
        const auto forward = axes.GetUnitAxis(EAxis::X), right = axes.GetUnitAxis(EAxis::Y), up = axes.GetUnitAxis(EAxis::Z);
        const double host[16]{right.X, up.X, forward.X, location.X, right.Y, up.Y, forward.Y, location.Y,
            right.Z, up.Z, forward.Z, location.Z, 0, 0, 0, 1};
        if (liberafx::renderViewFromHost(basis, host, view.data()) != liberafx::Result::Ok)
            return Fail(TEXT("Invalid CPU metaball Render View."));
    }
    if (evaluator.setView(view.data()) != liberafx::Result::Ok) return Fail(TEXT("Invalid CPU metaball Render View."));
    if (SetLiberaRenderGraphQuality(evaluator) != liberafx::Result::Ok) return Fail(TEXT("Could not set the CPU metaball quality tier."));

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
    const auto mesh = liberafx::metaball::BuildMesh(spheres.GetData(), static_cast<std::size_t>(spheres.Num()), settings);

    if (!batch.MetaballPrimitive)
    {
        batch.MetaballPrimitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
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
        // A Procedural Material: the scope's pixel program and generated texture for this frame.
        if (!system.ProceduralMaterial.IsEmpty() && instance.Procedural)
        {
            if (auto* texture = instance.Procedural->GetResourceTexture(system.ProceduralMaterial))
                material->SetTextureParameterValue(TEXT("Texture"), texture);
            instance.Procedural->BindMaterial(system.ProceduralMaterial, material);
        }
    }

    // The proxy swapped its previous arrays into these with the last upload; reuse them once it ran.
    batch.MetaballFence.Wait();
    batch.MetaballVertices.Reset(static_cast<int32>(mesh.vertices.size()));
    batch.MetaballIndices.Reset(static_cast<int32>(mesh.indices.size()));

    const FMatrix effectToHost = Owner.EffectToHostMatrix();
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

    const auto* root = actor->GetRootComponent();
    const bool visible = !actor->IsHidden() && (!root || root->IsVisible()) && batch.MetaballIndices.Num() > 0;
    if (visible)
    {
        batch.MetaballPrimitive->SetLocalBounds(FBoxSphereBounds(box));
        batch.MetaballPrimitive->SetGeometry(batch.MetaballVertices, batch.MetaballIndices, batch.MetaballFence, FTransform::Identity);
    }
    batch.MetaballPrimitive->SetVisible(visible);
    return true;
}
