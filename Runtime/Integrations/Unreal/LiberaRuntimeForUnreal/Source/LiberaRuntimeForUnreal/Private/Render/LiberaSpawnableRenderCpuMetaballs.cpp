// CPU Metaball Renderer: evaluates the metaball Render Graph (position, radius, weight, color),
// builds a fused Marching Cubes mesh via LbMetaballMesher, and uploads it to FLiberaNativeRibbonPrimitive.
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaProceduralMaterial.h"
#include "liberafx/LbCoordinateBasis.h"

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

    const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
    if (object->TryGetArrayField(TEXT("materials"), materials) && materials->Num() > 0)
    {
        draw.SpriteMaterial.Materials.SetNum(1);
        if (!ReadSpriteMaterial(object, draw.SpriteMaterial)) return false;
        draw.Material.Reset(draw.SpriteMaterial.Materials[0].Get());
    }
    draw.bMetaball = true;
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuMetaball(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    auto* actor = Owner.GetOwner();
    if (!actor || !batch.ModelEvaluator) return Fail(TEXT("A CPU metaball batch lost its actor or evaluator."));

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
            return Fail(TEXT("Invalid CPU metaball Render View."));
    }
    if (evaluator.setView(view.data()) != liberafx::Result::Ok) return Fail(TEXT("Invalid CPU metaball Render View."));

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

    TArray<liberafx::metaball::Sphere> spheres;
    spheres.Reserve(count);
    for (int32 i = 0; i < count; ++i)
    {
        const double* row = outputs.GetData() + i * stride;
        liberafx::metaball::Sphere s;
        s.position[0] = static_cast<float>(row[system.MetaballSlots[0] + 0]);
        s.position[1] = static_cast<float>(row[system.MetaballSlots[0] + 1]);
        s.position[2] = static_cast<float>(row[system.MetaballSlots[0] + 2]);
        s.radius = static_cast<float>(row[system.MetaballSlots[1]]);
        s.weight = static_cast<float>(row[system.MetaballSlots[2]]);
        s.color[0] = static_cast<float>(row[system.MetaballSlots[3] + 0]);
        s.color[1] = static_cast<float>(row[system.MetaballSlots[3] + 1]);
        s.color[2] = static_cast<float>(row[system.MetaballSlots[3] + 2]);
        s.color[3] = static_cast<float>(row[system.MetaballSlots[3] + 3]);
        spheres.Add(s);
    }

    const liberafx::metaball::Settings settings{system.MetaballIsoLevel, system.MetaballVoxelSize, system.MetaballMaxGridResolution};
    const auto mesh = liberafx::metaball::BuildMesh(spheres.GetData(), static_cast<std::size_t>(spheres.Num()), settings);

    if (!batch.MetaballPrimitive)
    {
        UMaterialInterface* mat = system.Material.Get();
        if (!mat)
        {
            FString matError;
            auto* master = LiberaProceduralMaterial::Resolve(false, false, matError);
            if (!master) return Fail(matError);
            auto* dyn = UMaterialInstanceDynamic::Create(master, &Owner);
            if (!dyn) return Fail(TEXT("Could not create default metaball material."));
            dyn->SetTextureParameterValue(TEXT("Texture"), LiberaProceduralMaterial::WhiteTexture());
            dyn->SetScalarParameterValue(TEXT("Emission"), 0.0f);
            mat = dyn;
        }
        batch.MetaballMaterial.Reset(mat);
        batch.MetaballPrimitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
        if (!batch.MetaballPrimitive->Create(Owner, batch.MetaballMaterial.Get(), FTransform::Identity))
            return Fail(TEXT("Could not create CPU metaball primitive."));
    }

    batch.MetaballFence.Wait();
    batch.MetaballVertices.Reset(mesh.vertices.size());
    batch.MetaballIndices.Reset(mesh.indices.size());

    const FMatrix effectToHost = Owner.EffectToHostMatrix();
    FBox box(ForceInit);
    for (const auto& v : mesh.vertices)
    {
        const FVector3f hostPos = FVector3f(effectToHost.TransformPosition(FVector(v.position[0], v.position[1], v.position[2])));
        const FVector3f hostNormal = FVector3f(effectToHost.TransformVector(FVector(v.normal[0], v.normal[1], v.normal[2])).GetSafeNormal());
        const FVector3f tangentX = (FMath::Abs(hostNormal.Z) < 0.9f
            ? FVector3f::CrossProduct(FVector3f(0.0f, 0.0f, 1.0f), hostNormal)
            : FVector3f::CrossProduct(FVector3f(1.0f, 0.0f, 0.0f), hostNormal)).GetSafeNormal();
        const FColor vertColor = FLinearColor(v.color[0], v.color[1], v.color[2], v.color[3]).ToFColor(true);
        FDynamicMeshVertex dv(hostPos, tangentX, hostNormal, FVector2f(v.uv[0], v.uv[1]), vertColor);
        batch.MetaballVertices.Add(dv);
        box += FVector(hostPos);
    }
    for (const auto idx : mesh.indices)
    {
        batch.MetaballIndices.Add(idx);
    }

    const bool visible = !actor->IsHidden() && (!actor->GetRootComponent() || actor->GetRootComponent()->IsVisible()) && batch.MetaballIndices.Num() > 0;
    if (visible)
    {
        batch.MetaballPrimitive->SetLocalBounds(FBoxSphereBounds(box));
        batch.MetaballPrimitive->SetGeometry(batch.MetaballVertices, batch.MetaballIndices, batch.MetaballFence, FTransform::Identity);
    }
    batch.MetaballPrimitive->SetVisible(visible);
    return true;
}
