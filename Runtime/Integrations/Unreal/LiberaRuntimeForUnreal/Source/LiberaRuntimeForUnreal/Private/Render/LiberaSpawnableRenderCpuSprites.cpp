// CPU Sprite Renderer (docs/design/sprite-materials.md): every live particle is a unit quad instance of
// one instanced primitive, drawn with the renderer's material. The Render Graph (evaluated for the
// render camera) gives position, right, up, size and colour; the sprite timeline gives each part's
// placement and the flipbook channels. Custom data per instance: 0-3 colour, 4-19 the system channels
// (cell rects, blend, frame position / count, phase, age, normalized age, lifetime, random) and 20
// the particle index (procedural materials read their particle values texture with it).
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSpriteMaterials.h"
#include "liberafx/LbCoordinateBasis.h"
#include "Render/LiberaCameraProjection.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameViewportClient.h"

namespace
{
constexpr int32 SpriteExtraStride = LiberaSpriteMaterials::SystemChannels + 1;

FString CanonicalId(const FString& text)
{
    auto parsed = FGuid{};
    return FGuid::Parse(text, parsed) ? parsed.ToString(EGuidFormats::DigitsWithHyphens).ToLower() : text;
}

float Random01(std::uint64_t id)
{
    // Stable per particle when the material values do not carry the seed.
    auto x = id * 0x9E3779B97F4A7C15ull;
    x ^= x >> 31;
    return static_cast<float>((x >> 40) & 0xFFFFFFu) / 16777215.0f;
}
}

bool FLiberaSpawnableRenderState::FImpl::ReadRenderCamera(FVector& location, FQuat& rotation, FVector4d& projection) const
{
    projection = LiberaDefaultHostProjection();
    if (auto* overrideCamera = Owner.EffectCameraOverride.Get(); IsValid(overrideCamera))
    {
        location = overrideCamera->GetComponentLocation();
        rotation = overrideCamera->GetComponentQuat();
        const auto orthographic = overrideCamera->ProjectionMode == ECameraProjectionMode::Orthographic;
        projection = LiberaHostProjection(orthographic, overrideCamera->FieldOfView, overrideCamera->OrthoWidth,
            overrideCamera->AspectRatio, orthographic ? overrideCamera->OrthoNearClipPlane : GNearClippingPlane);
        return true;
    }
    auto* world = Owner.GetWorld();
    auto* controller = world ? world->GetFirstPlayerController() : nullptr;
    if (auto* camera = controller ? controller->PlayerCameraManager.Get() : nullptr)
    {
        location = camera->GetCameraLocation();
        rotation = camera->GetCameraRotation().Quaternion();
        // The drawn aspect is the game viewport's unless the camera constrains it.
        const auto& pov = camera->GetCameraCacheView();
        auto aspect = double(pov.AspectRatio);
        const auto* viewport = world->GetGameViewport() ? world->GetGameViewport()->Viewport : nullptr;
        if (!pov.bConstrainAspectRatio && viewport && viewport->GetSizeXY().X > 0 && viewport->GetSizeXY().Y > 0)
            aspect = double(viewport->GetSizeXY().X) / double(viewport->GetSizeXY().Y);
        const auto orthographic = pov.ProjectionMode == ECameraProjectionMode::Orthographic;
        projection = LiberaHostProjection(orthographic, camera->GetFOVAngle(), pov.OrthoWidth, aspect,
            orthographic ? pov.OrthoNearClipPlane : GNearClippingPlane);
        return true;
    }
#if WITH_EDITOR
    if (auto* client = GCurrentLevelEditingViewportClient;
        client && (!world || world->WorldType == EWorldType::Editor || world->WorldType == EWorldType::EditorPreview))
    {
        location = client->GetViewLocation();
        rotation = client->GetViewRotation().Quaternion();
        const auto size = client->Viewport ? client->Viewport->GetSizeXY() : FIntPoint(16, 9);
        const auto aspect = size.X > 0 && size.Y > 0 ? double(size.X) / double(size.Y) : 16.0 / 9.0;
        // Orthographic editor views (Top, Front, ...) keep the default: their rotation is not the drawn one.
        if (client->IsPerspective())
            projection = LiberaHostProjection(false, client->ViewFOV, 0, aspect, GNearClippingPlane);
        return true;
    }
#endif
    return false;
}

bool FLiberaSpawnableRenderState::FImpl::ReadRenderGraphView(double view[16], double projection[4]) const
{
    static constexpr double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    FMemory::Memcpy(view, identity, sizeof(identity));
    FMemory::Memcpy(projection, liberafx::defaultRenderProjection, sizeof(double) * 4);
    auto location = FVector::ZeroVector;
    auto rotation = FQuat::Identity;
    auto hostProjection = LiberaDefaultHostProjection();
    if (!ReadRenderCamera(location, rotation, hostProjection)) return true;
    const auto basis = Owner.EffectCoordinateBasis();
    const auto axes = FRotationMatrix(rotation.Rotator());
    const auto forward = axes.GetUnitAxis(EAxis::X), right = axes.GetUnitAxis(EAxis::Y), up = axes.GetUnitAxis(EAxis::Z);
    const double host[16]{right.X, up.X, forward.X, location.X, right.Y, up.Y, forward.Y, location.Y,
        right.Z, up.Z, forward.Z, location.Z, 0, 0, 0, 1};
    const double lens[4]{hostProjection.X, hostProjection.Y, hostProjection.Z, hostProjection.W};
    return liberafx::renderViewFromHost(basis, host, view) == liberafx::Result::Ok &&
        liberafx::renderProjectionFromHost(basis, lens, projection) == liberafx::Result::Ok;
}

// A renderer's Engine Material (slot 0), its textures and parameter defaults, in the model draw format.
bool FLiberaSpawnableRenderState::FImpl::ReadSpriteMaterial(const TSharedPtr<FJsonObject>& object, FDraw& material)
{
    using EKind = ELiberaPackageResourceKind;
    const TArray<TSharedPtr<FJsonValue>>* materials = nullptr;
    if (!object->TryGetArrayField(TEXT("materials"), materials) || materials->Num() != 1)
        return Fail(TEXT("A sprite Engine Material needs exactly one material slot."));
    const auto entry = (*materials)[0].IsValid() && (*materials)[0]->Type == EJson::Object ? (*materials)[0]->AsObject() : nullptr;
    auto identity = FString{};
    auto slot = double{};
    if (!entry || !entry->TryGetNumberField(TEXT("slot"), slot) || slot != 0 || !entry->TryGetStringField(TEXT("path"), identity))
        return Fail(TEXT("Invalid sprite Engine Material slot."));
    auto additive = false;
    auto* resolved = Resolve<UMaterialInterface>(identity, EKind::Material);
    if (!resolved && LiberaSpriteMaterials::IsDefault(identity, additive))
    {
        auto error = FString{};
        resolved = LiberaSpriteMaterials::Default(additive, error);
        if (!resolved) return Fail(error);
    }
    if (!resolved) return Fail(TEXT("Missing sprite Material binding: ") + identity);
    if (!resolved->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes))
        return Fail(TEXT("Sprite material must support instanced static meshes: ") + identity);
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
                return Fail(TEXT("Requested sprite material texture parameter is unavailable."));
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
                return Fail(TEXT("Invalid sprite material input."));
            input.bMaterial = true;
            input.Width = defaults->Num();
            input.Kind = input.Width == 1 ? TEXT("scalar") : TEXT("vector");
            for (auto lane = 0; lane < input.Width; ++lane)
                if (!(*defaults)[lane].IsValid() || !(*defaults)[lane]->TryGetNumber(input.Defaults[lane]))
                    return Fail(TEXT("Sprite material input defaults must be numeric."));
            if (!Finite(input.Defaults) || !HasParameter(resolved, input.Parameter, input.Kind))
                return Fail(TEXT("Requested sprite material parameter is unavailable."));
            material.Inputs.Add(MoveTemp(input));
        }
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadCpuSprite(const TSharedPtr<FJsonObject>& object, FCpuParticleDraw& draw)
{
    auto id = FString{}, material = FString{}, blendMode = FString{}, renderGraph = FString{};
    auto drawScale = double{};
    if (!object || !object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, draw.Id) || !draw.Id.IsValid() ||
        !object->TryGetStringField(TEXT("material"), material) ||
        !object->TryGetStringField(TEXT("blendMode"), blendMode) ||
        (blendMode != TEXT("Alpha") && blendMode != TEXT("Additive")) ||
        !object->TryGetNumberField(TEXT("drawScale"), drawScale) ||
        !FMath::IsFinite(drawScale) || drawScale <= 0 || drawScale > MAX_flt ||
        !object->TryGetStringField(TEXT("renderGraph"), renderGraph) || renderGraph.IsEmpty())
        return Fail(TEXT("CPU Sprite descriptor is invalid or has no Render Graph."));
    auto graphBytes = TArray<uint8>{};
    if (!FBase64::Decode(renderGraph, graphBytes) ||
        liberafx::RenderGraphProgram::load(graphBytes.GetData(), graphBytes.Num(), draw.RenderGraph) != liberafx::Result::Ok)
        return Fail(TEXT("CPU Sprite Render Graph is invalid or unsupported by this runtime."));
    draw.DrawScale = static_cast<float>(drawScale);
    draw.bAdditive = blendMode == TEXT("Additive");
    object->TryGetBoolField(TEXT("frameBlend"), draw.bFrameBlend);
    if (object->HasField(TEXT("materialCustomSlots")))
    {
        const TArray<TSharedPtr<FJsonValue>>* slots = nullptr;
        if (!object->TryGetArrayField(TEXT("materialCustomSlots"), slots) || slots->Num() < 16 || slots->Num() > 1000000)
            return Fail(TEXT("CPU material custom slot mapping is invalid."));
        for (const auto& value : *slots)
        {
            auto slot = double{};
            if (!value.IsValid() || !value->TryGetNumber(slot) || !FMath::IsFinite(slot) || slot < 0 || slot >= 1000000 ||
                slot != FMath::FloorToDouble(slot))
                return Fail(TEXT("CPU material custom source slot is invalid."));
            draw.MaterialCustomSlots.Add(static_cast<uint32>(slot));
        }
    }
    if (!LiberaParticleSpriteData::Read(object, draw.HasSpriteAnimation, draw.SpriteAnimation))
        return Fail(TEXT("Invalid CPU Sprite editor animation."));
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
    const auto* program = draw.RenderGraph.get();
    for (const auto* output : {"position", "right", "up"})
    {
        const auto found = program->find(output);
        if (found < 0 || program->output(static_cast<std::size_t>(found))->width != 3)
            return Fail(TEXT("The CPU Sprite Render Graph lacks the Sprite output: ") + FString(output));
    }
    return ReadSpriteMaterialChoice(object, material, draw);
}

// The material a sprite quad draws with (CPU and GPU sprites): the procedural sprite master, an Engine
// Material with its textures and inputs, or the built-in default sprite material of the blend mode.
bool FLiberaSpawnableRenderState::FImpl::ReadSpriteMaterialChoice(const TSharedPtr<FJsonObject>& object,
    const FString& material, FCpuParticleDraw& draw)
{
    auto error = FString{};
    if (material == TEXT("builtin:procedural-material"))
    {
        auto procedural = FString{};
        if (!object->TryGetStringField(TEXT("proceduralMaterial"), procedural) || procedural.IsEmpty())
            return Fail(TEXT("A procedural CPU Sprite needs its Procedural Material."));
        draw.ProceduralMaterial = CanonicalId(procedural);
        auto* master = LiberaProceduralMaterial::ResolveSprite(draw.bAdditive, error);
        if (!master) return Fail(error);
        draw.Material.Reset(master);
    }
    else if (material == TEXT("builtin:engine-material"))
    {
        if (!ReadSpriteMaterial(object, draw.SpriteMaterial)) return false;
        draw.Material.Reset(draw.SpriteMaterial.Materials[0].Get());
        draw.bCustomMaterial = true;
    }
    else
    {
        auto additive = false;
        if (!LiberaSpriteMaterials::IsDefault(material, additive))
            return Fail(TEXT("Unsupported CPU Sprite material: ") + material);
        // A host or package binding of the built-in identity wins over the shipped material.
        auto* resolved = Resolve<UMaterialInterface>(material, ELiberaPackageResourceKind::Material);
        if (!resolved) resolved = LiberaSpriteMaterials::Default(additive, error);
        if (!resolved) return Fail(error);
        draw.Material.Reset(resolved);
        draw.bDefaultSprite = true;
    }
    draw.Mesh.Reset(LiberaSpriteMaterials::Quad(error));
    if (!draw.Mesh.IsValid()) return Fail(error);
    return true;
}

UMaterialInstanceDynamic* FLiberaSpawnableRenderState::FImpl::MakeSpriteMaterial(const FCpuParticleDraw& system)
{
    auto* material = UMaterialInstanceDynamic::Create(system.Material.Get(), &Owner);
    if (!material) return nullptr;
    if (system.bDefaultSprite) material->SetTextureParameterValue(TEXT("Texture"), MakeWhiteTexture(true));
    for (const auto& texture : system.SpriteMaterial.Textures)
        material->SetTextureParameterValueByInfo(texture.Parameter, texture.Texture.Get());
    for (const auto& input : system.SpriteMaterial.Inputs)
    {
        if (input.Kind == TEXT("scalar")) material->SetScalarParameterValueByInfo(input.Parameter, input.Defaults.X);
        else material->SetVectorParameterValueByInfo(input.Parameter,
            FLinearColor(input.Defaults.X, input.Defaults.Y, input.Defaults.Z, input.Defaults.W));
    }
    return material;
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuSprite(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch)
{
    auto* material = MakeSpriteMaterial(system);
    if (!material) return Fail(TEXT("Could not create a CPU Sprite material."));
    batch.Material.Reset(material);
    auto evaluator = std::unique_ptr<liberafx::RenderGraphEvaluator>{};
    if (!system.RenderGraph || liberafx::RenderGraphEvaluator::create(system.RenderGraph, evaluator) != liberafx::Result::Ok)
        return Fail(TEXT("Could not create the CPU Sprite Render Graph evaluator."));
    batch.ModelEvaluator = std::move(evaluator);
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuSprite(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count)
{
    auto* actor = Owner.GetOwner();
    auto* root = actor ? actor->GetRootComponent() : nullptr;
    if (!actor || !batch.Material.IsValid() || !batch.ModelEvaluator)
        return Fail(TEXT("An owned CPU Sprite batch lost its actor, material or evaluator."));
    if (instance.Procedural && !system.ProceduralMaterial.IsEmpty())
    {
        if (auto* texture = instance.Procedural->GetResourceTexture(system.ProceduralMaterial))
            batch.Material->SetTextureParameterValue(TEXT("Texture"), texture);
        if (!instance.Procedural->BindMaterial(system.ProceduralMaterial, batch.Material.Get()))
            return Fail(TEXT("Cannot bind CPU Sprite procedural material."));
    }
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
    // Simulation space -> effect world: draw scale, host draw transform, back to the effect basis.
    const auto effectDraw = FScaleMatrix(FVector(system.DrawScale)) * drawWorld * Owner.EffectToHostMatrix().Inverse();
    double context[16];
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) context[row * 4 + column] = effectDraw.M[column][row];
    const auto ownerScale = drawWorld.GetScaledAxis(EAxis::X).Size();
    auto& evaluator = *batch.ModelEvaluator;
    if (evaluator.setContext(context, static_cast<double>(system.DrawScale) * ownerScale / basis.unitsPerMetre) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU Sprite Draw Matrix."));
    auto view = std::array<double, 16>{};
    auto projection = std::array<double, 4>{};
    if (!ReadRenderGraphView(view.data(), projection.data()) ||
        evaluator.setView(view.data(), projection.data()) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU Sprite Render View."));
    if (SetLiberaRenderGraphQuality(evaluator) != liberafx::Result::Ok) return Fail(TEXT("Could not set the CPU Sprite quality tier."));
    const auto& program = evaluator.program();
    const auto customStride = static_cast<int32>(program.customSlotCount());
    const auto stride = static_cast<int32>(program.stride());
    const auto slot = [&](const char* name) { return static_cast<int32>(program.output(static_cast<std::size_t>(program.find(name)))->offset); };
    const auto positionSlot = slot("position"), rightSlot = slot("right"), upSlot = slot("up");
    const auto sizeIndex = program.find("size"), colorIndex = program.find("color");
    const auto sizeSlot = sizeIndex >= 0 ? static_cast<int32>(program.output(static_cast<std::size_t>(sizeIndex))->offset) : -1;
    const auto colorSlot = colorIndex >= 0 ? static_cast<int32>(program.output(static_cast<std::size_t>(colorIndex))->offset) : -1;
    const auto procedural = !system.ProceduralMaterial.IsEmpty();
    const auto extraCount = system.MaterialCustomSlots.Num() > 16 ? system.MaterialCustomSlots.Num() - 16 : 0;
    auto particles = TArray<liberafx::RenderParticle>{};
    auto custom = TArray<double>{};
    auto outputs = TArray<double>{};
    auto materials = TArray<LiberaParticleMaterialValues>{};
    auto extras = TArray<float>{};
    particles.SetNumUninitialized(count);
    custom.SetNumZeroed(count * customStride);
    outputs.SetNumUninitialized(count * stride);
    if (procedural)
    {
        materials.SetNumUninitialized(count);
        extras.SetNumZeroed(count * extraCount);
    }
    for (auto offset = 0; offset < count; offset += 256)
    {
        const auto chunk = FMath::Min(256, count - offset);
        SIZE_T written = 0;
        if (Owner.ReadCpuParticleRender(instance.Container, instance.Id, system.Id, offset, particles.GetData() + offset,
                chunk, written, customStride ? custom.GetData() + offset * customStride : nullptr, customStride) !=
                ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk))
            return Fail(TEXT("CPU Sprite Render Graph input read failed."));
        if (!procedural) continue;
        if (Owner.ReadCpuParticleMaterialBatch(instance.Container, instance.Id, system.Id, offset,
                materials.GetData() + offset, chunk, written, system.MaterialCustomSlots.GetData()) != ELiberaRuntimeResult::Ok ||
            written != static_cast<SIZE_T>(chunk))
            return Fail(TEXT("CPU Sprite material attribute read failed."));
        if (extraCount && (Owner.ReadCpuParticleMaterialCustom(instance.Container, instance.Id, system.Id, offset,
                system.MaterialCustomSlots.GetData() + 16, extraCount, extras.GetData() + offset * extraCount, chunk, written) !=
                ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk)))
            return Fail(TEXT("CPU Sprite custom data read failed."));
    }
    if (count > 0 && (evaluator.evaluate(particles.GetData(), static_cast<std::size_t>(count),
            customStride ? custom.GetData() : nullptr, static_cast<std::size_t>(customStride), outputs.GetData()) != liberafx::Result::Ok ||
        liberafx::convertRenderOutputsToHost(program, basis, outputs.GetData(), static_cast<std::size_t>(count)) != liberafx::Result::Ok))
        return Fail(TEXT("CPU Sprite Render Graph evaluation failed."));
    const auto parts = system.HasSpriteAnimation ? static_cast<int32>(system.SpriteAnimation.partCount()) : 1;
    batch.Matrices.Reset(count * parts);
    batch.Colors.Reset(count * parts);
    batch.ExtraValues.Reset();
    batch.ParticleValues.Reset();
    auto& channels = batch.SpriteChannels;
    channels.Reset(count * parts * SpriteExtraStride);
    for (auto part = 0; part < parts; ++part)
    {
        for (auto index = 0; index < count; ++index)
        {
            const auto& particle = particles[index];
            const auto* row = outputs.GetData() + index * stride;
            auto center = FVector(row[positionSlot], row[positionSlot + 1], row[positionSlot + 2]);
            auto axisX = FVector(row[rightSlot], row[rightSlot + 1], row[rightSlot + 2]);
            auto axisY = FVector(row[upSlot], row[upSlot + 1], row[upSlot + 2]);
            auto width = sizeSlot >= 0 ? row[sizeSlot] : 1.0, height = sizeSlot >= 0 ? row[sizeSlot + 1] : 1.0;
            auto sprite = liberafx::ParticleSpriteSample{};
            sprite.uv[2] = sprite.uv[3] = sprite.nextUv[2] = sprite.nextUv[3] = 1;
            sprite.scaleX = sprite.scaleY = 1;
            sprite.frameCount = 1;
            if (system.HasSpriteAnimation &&
                system.SpriteAnimation.sample(static_cast<std::size_t>(part), particle.age, sprite, system.bFrameBlend) != liberafx::Result::Ok)
                return Fail(TEXT("Invalid CPU sprite animation time."));
            // The part's placement on the quad: offset in units of size, then scale and turn.
            center += axisX * (width * sprite.x) + axisY * (height * sprite.y);
            width *= sprite.scaleX;
            height *= sprite.scaleY;
            const auto cosine = FMath::Cos(sprite.rotation), sine = FMath::Sin(sprite.rotation);
            const auto turnedX = axisX * cosine + axisY * sine;
            axisY = axisY * cosine - axisX * sine;
            axisX = turnedX;
            auto normal = FVector::CrossProduct(axisX, axisY).GetSafeNormal();
            if (normal.IsNearlyZero()) normal = FVector::UpVector;
            const auto matrix = FMatrix(axisX * width, axisY * height, normal, center);
            if (matrix.ContainsNaN()) return Fail(TEXT("CPU Sprite transform is not finite."));
            batch.Matrices.Add(matrix);
            batch.Colors.Add(colorSlot >= 0 ? FLinearColor(row[colorSlot], row[colorSlot + 1], row[colorSlot + 2], row[colorSlot + 3])
                : FLinearColor::White);
            const auto random = procedural ? materials[index].standard[3] : Random01(particle.id);
            const float values[SpriteExtraStride]{
                static_cast<float>(sprite.uv[0]), static_cast<float>(sprite.uv[1]), static_cast<float>(sprite.uv[2]), static_cast<float>(sprite.uv[3]),
                static_cast<float>(sprite.nextUv[0]), static_cast<float>(sprite.nextUv[1]), static_cast<float>(sprite.nextUv[2]), static_cast<float>(sprite.nextUv[3]),
                static_cast<float>(sprite.blend), static_cast<float>(sprite.framePosition), static_cast<float>(sprite.frameCount), static_cast<float>(sprite.phase),
                static_cast<float>(particle.age), particle.life > 0 ? static_cast<float>(FMath::Clamp(particle.age / particle.life, 0.0, 1.0)) : 0.0f,
                static_cast<float>(particle.life), static_cast<float>(random), static_cast<float>(index)};
            channels.Append(values, SpriteExtraStride);
        }
    }
    if (procedural)
    {
        for (auto index = 0; index < count; ++index)
        {
            auto values = materials[index];
            // The Render Graph colour is authoritative (instance colour).
            values.color[0] = values.color[1] = values.color[2] = values.color[3] = 1;
            batch.ParticleValues.Add(values);
            if (extraCount) batch.ExtraValues.Append(extras.GetData() + index * extraCount, extraCount);
        }
        batch.ExtraCount = extraCount;
        if (!batch.ParticleValues.IsEmpty())
        {
            if (!LiberaCpuParticleRendering::UploadMaterialValues(batch))
                return Fail(TEXT("Could not upload CPU Sprite material values."));
            batch.Material->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), 1);
        }
    }
    const auto visible = (!root || root->IsVisible()) && !actor->IsHidden();
    if (!system.TargetSlot.IsNone() && !system.bCustomMaterial)
    {
        // #112: under a Render Texture target the quads go to the slot, never to the scene. Engine Material
        // sprites take the primitive path below; their primitive draws into the slot (#132, Placement.Slot).
        SubmitCpuSpriteTarget(instance, system, batch, drawWorld.GetOrigin(), visible);
        return true;
    }
    // The primitive frame only keeps instance matrices local for precision: the draw origin, no rotation.
    const auto rootTransform = FTransform(drawWorld.GetOrigin());
    if (!batch.Primitive.IsValid())
    {
        auto overrides = TArray<TObjectPtr<UMaterialInterface>>{batch.Material.Get()};
        auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        created->Placement = system.Placement;
        if (!created->CreateWithMatrices(Owner, system.Mesh.Get(), MakeArrayView(overrides), batch.Matrices, batch.Colors,
                rootTransform, {}, channels, SpriteExtraStride))
            return Fail(TEXT("Could not create the CPU Sprite primitive."));
        batch.Primitive = MoveTemp(created);
    }
    else if (!batch.Primitive->UpdateMatrices(batch.Matrices, batch.Colors, rootTransform, {}, channels))
    {
        return Fail(TEXT("Could not update the CPU Sprite primitive."));
    }
    batch.Primitive->SetVisible(visible);
    return true;
}
