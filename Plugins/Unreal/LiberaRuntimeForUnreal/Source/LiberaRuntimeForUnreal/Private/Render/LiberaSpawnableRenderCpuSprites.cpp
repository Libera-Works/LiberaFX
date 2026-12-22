// CPU Sprite Renderer (docs/design/sprite-materials.md): every live particle is a unit quad instance of
// one instanced primitive, drawn with the renderer's material. The Render Graph (evaluated for the
// render camera) gives position, right, up, size and colour; the sprite timeline gives each part's
// placement and the flipbook channels. Custom data per instance: 0-3 colour, 4-19 the system channels
// (cell rects, blend, frame position / count, phase, age, normalized age, lifetime, random) and 20
// the particle index (procedural materials read their particle values texture with it).
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaSharedMaterials.h"
#include "LiberaCpuSpriteInstances.h"
#include "LiberaSpriteMaterials.h"
#include "LiberaRenderCamera.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "Render/LiberaCameraProjection.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "Transport/LiberaNativeState.h"
#include "Transport/LiberaTaskScheduler.h"
#include "liberafx/engine/Host/LbThreads.h"
#include "LiberaCpuSpriteBatches.h"

namespace
{
constexpr int32 SpriteExtraStride = LiberaCpuSpriteInstances::kLbExtraStride;
static_assert(SpriteExtraStride == LiberaSpriteMaterials::kLbSystemChannels + 1, "channels 4-19, then the particle index");

TAutoConsoleVariable<int32> CVarLiberaCpuSpritesGpu(TEXT("Libera.CpuSprites.Gpu"), 1,
    TEXT("#151: CPU sprites whose Render Graph lowered to a GPU program draw through the GPU sprite path (1, default) ")
    TEXT("or the CPU path (0: the reference the parity test compares against)."));
}

bool FLiberaSpawnableRenderState::FImpl::ReadRenderCamera(FVector& location, FQuat& rotation, FVector4d& projection,
    FName view) const
{
    return LiberaReadRenderCamera(Owner, location, rotation, projection, view);
}

bool FLiberaSpawnableRenderState::FImpl::ReadRenderGraphView(double view[16], double projection[4], FName renderView) const
{
    static constexpr double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    FMemory::Memcpy(view, identity, sizeof(identity));
    FMemory::Memcpy(projection, liberafx::kLbDefaultRenderProjection, sizeof(double) * 4);
    auto location = FVector::ZeroVector;
    auto rotation = FQuat::Identity;
    auto hostProjection = LiberaDefaultHostProjection();
    if (!ReadRenderCamera(location, rotation, hostProjection, renderView)) return true;
    const auto basis = Owner.EffectCoordinateBasis();
    const auto axes = FRotationMatrix(rotation.Rotator());
    const auto forward = axes.GetUnitAxis(EAxis::X), right = axes.GetUnitAxis(EAxis::Y), up = axes.GetUnitAxis(EAxis::Z);
    const double host[16]{right.X, up.X, forward.X, location.X, right.Y, up.Y, forward.Y, location.Y,
        right.Z, up.Z, forward.Z, location.Z, 0, 0, 0, 1};
    const double lens[4]{hostProjection.X, hostProjection.Y, hostProjection.Z, hostProjection.W};
    // #144 stage 5: the Render View is relative to the instance origin, like the particles it faces.
    const auto origin = Owner.EffectOrigin();
    return liberafx::renderViewFromHost(basis, host, view, &origin.X) == liberafx::Result::Ok &&
        liberafx::renderProjectionFromHost(basis, lens, projection) == liberafx::Result::Ok;
}

namespace
{
// #300: the colour of a sprite's particle values is free (the Render Graph's instance colour wins over it), so it carries
// the effect's local time: effects of different ages then draw with equal materials, in one batch.
void SetLocalTime(LiberaParticleMaterialValues& values, float localTime)
{
    values.color[0] = localTime;
    values.color[1] = values.color[2] = values.color[3] = 1;
}
}

static TAutoConsoleVariable<int32> CVarLiberaTimePerParticle(TEXT("libera.Render.TimePerParticle"), 1,
    TEXT("1 (default): a CPU sprite's Procedural Material reads its effect's local time from the particle values, so effects of any age batch (#300). ")
    TEXT("0: from a material parameter, for comparisons."));

bool FLiberaSpawnableRenderState::FImpl::ReadCpuSprite(const liberafx::draw::Draw& description,
    const FDefinition& definition, FCpuParticleDraw& draw)
{
    // Core checked the Render Graph's Sprite outputs, the blend, drawScale and the sprite timeline's shape.
    draw.Id = Guid(description.nodeId);
    draw.RenderGraph = description.renderGraph;
    if (description.gpuRenderGraph)
    {
        auto sprites = MakeShared<FLiberaGpuCpuSprites, ESPMode::ThreadSafe>();
        if (sprites->Configure(description))
        {
            draw.GpuProgram = *description.gpuRenderGraph;
            draw.GpuSprites = sprites;
        }
    }
    draw.Parameters = description.materialParameters; // #300
    if (const auto wrong = LiberaMaterialParameterList::Check(draw.Parameters); !wrong.IsEmpty()) return Fail(wrong);
    draw.DrawScale = static_cast<float>(description.drawScale);
    draw.SortMode = description.sortMode;
    draw.SortMethod = description.sortMethod;
    draw.SortResolution = description.sortResolution;
    draw.bFrameBlend = description.frameBlend;
    for (const auto slot : description.materialCustomSlots)
    {
        if (slot < 0 || slot >= 1000000) return Fail(TEXT("CPU material custom source slot is invalid."));
        draw.MaterialCustomSlots.Add(static_cast<uint32>(slot));
    }
    if (const auto& animation = description.spriteAnimation)
    {
        draw.HasSpriteAnimation = true;
        if (animation->partCount > 32 || animation->values.size() > 1'200'000 ||
            draw.SpriteAnimation.configure(animation->values.data(), animation->values.size(), animation->partCount) !=
                liberafx::Result::Ok)
            return Fail(TEXT("Invalid CPU Sprite editor animation."));
    }
    if (description.drawMatrix)
        for (const auto& row : *description.drawMatrix) draw.DrawRows.Add(Guid(row));
    const auto procedural = description.proceduralMaterial
        ? Guid(*description.proceduralMaterial).ToString(EGuidFormats::DigitsWithHyphens).ToLower() : FString{};
    return ReadSpriteMaterialChoice(Text(description.material), procedural, description.materials, description.textures,
        description.inputs, description.soft, definition, draw);
}

// The material a sprite quad draws with (CPU and GPU sprites): the procedural sprite master, an Engine
// Material with its textures and inputs, or the built-in default sprite material of the blend mode.
bool FLiberaSpawnableRenderState::FImpl::ReadSpriteMaterialChoice(const FString& material, const FString& procedural,
    const std::vector<liberafx::draw::MaterialSlot>& materials, const std::vector<liberafx::draw::Texture>& textures,
    const std::vector<liberafx::draw::Input>& inputs, const liberafx::draw::SoftParticles& soft,
    const FDefinition& definition, FCpuParticleDraw& draw)
{
    auto error = FString{};
    if (material == TEXT("builtin:procedural-material"))
    {
        if (procedural.IsEmpty()) return Fail(TEXT("A procedural CPU Sprite needs its Procedural Material."));
        draw.ProceduralMaterial = procedural;
        // #342: the material decides the blend; a sprite is double-sided in every engine.
        auto* master = LiberaProceduralMaterial::ResolveSprite(
            LiberaProcedural::Surface(definition.Procedural, procedural).Blend, error);
        if (!master) return Fail(error);
        draw.Material.Reset(master);
    }
    else if (material == TEXT("builtin:engine-material"))
    {
        if (!ReadEngineMaterial(materials, textures, inputs, true, draw.SpriteMaterial)) return false;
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
        draw.Soft = soft;
    }
    draw.Mesh.Reset(LiberaSpriteMaterials::Quad(error));
    if (!draw.Mesh.IsValid()) return Fail(error);
    return true;
}

UMaterialInstanceDynamic* FLiberaSpawnableRenderState::FImpl::MakeSpriteMaterial(const FCpuParticleDraw& system)
{
    const auto constant = HasConstantMaterial(system);
    auto* material = UMaterialInstanceDynamic::Create(system.Material.Get(), constant ? static_cast<UObject*>(GetTransientPackage()) : &Owner);
    if (!material) return nullptr;
    // #282: the built-in sprite is an untextured quad in the particle colour, as in every engine; a round look comes only
    // from what the effect wires (a Procedural Texture, a material).
    if (system.bDefaultSprite) material->SetTextureParameterValue(TEXT("Texture"), MakeWhiteTexture());
    if (system.bDefaultSprite && system.Soft.enabled())
    {
        // #219 (soft-particles.md): metres on the shipped M_LiberaSprite_* masters; a host binding of the built-in
        // identity without these parameters ignores them.
        const auto units = Owner.EffectCoordinateBasis().unitsPerMetre;
        material->SetScalarParameterValue(TEXT("MetresPerUnit"), units > 0 ? static_cast<float>(1.0 / units) : 0.01f);
        material->SetScalarParameterValue(TEXT("SoftDistance"), static_cast<float>(system.Soft.distance));
        material->SetScalarParameterValue(TEXT("CameraFadeStart"), static_cast<float>(system.Soft.fadeStart));
        material->SetScalarParameterValue(TEXT("CameraFadeLength"), static_cast<float>(system.Soft.fadeLength));
    }
    for (const auto& texture : system.SpriteMaterial.Textures)
        material->SetTextureParameterValueByInfo(texture.Parameter, texture.Texture.Get());
    for (const auto& input : system.SpriteMaterial.Inputs)
    {
        if (input.Kind == TEXT("scalar")) material->SetScalarParameterValueByInfo(input.Parameter, input.Defaults.X);
        else material->SetVectorParameterValueByInfo(input.Parameter,
            FLinearColor(input.Defaults.X, input.Defaults.Y, input.Defaults.Z, input.Defaults.W));
    }
    return constant ? LiberaSharedMaterials::Share(material) : material;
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
        if (!instance.Procedural->BindMaterial(system.ProceduralMaterial, batch.Material.Get(),
                CVarLiberaTimePerParticle.GetValueOnGameThread() != 0)) // #300
            return Fail(TEXT("Cannot bind CPU Sprite procedural material."));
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
    const auto effectOrigin = Owner.EffectOrigin();
    // Simulation space -> effect world: the host draw transform, back to the effect basis.
    // #162 one rule in every engine (Unity, Godot, GPU): the Draw Matrix (and the owner's scale through it) moves the
    // particles but does not size the sprites; Draw scale sizes the sprites (Render Particle Size) and moves nothing.
    // A Direct Draw's own scale is in its Render Graph's Size already (DirectDrawSchema.ScaleByDrawMatrix).
    const auto effectDraw = drawWorld * Owner.EffectToWorldMatrix().Inverse();
    double context[16];
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) context[row * 4 + column] = effectDraw.M[column][row];
    auto& evaluator = *batch.ModelEvaluator;
    if (evaluator.setContext(context, static_cast<double>(system.DrawScale)) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU Sprite Draw Matrix."));
    auto view = std::array<double, 16>{};
    auto projection = std::array<double, 4>{};
    if (!ReadRenderGraphView(view.data(), projection.data(), instance.Definition->RenderView) ||
        evaluator.setView(view.data(), projection.data()) != liberafx::Result::Ok)
        return Fail(TEXT("Invalid CPU Sprite Render View."));
    if (SetLiberaRenderGraphQuality(evaluator, Owner, instance.Container, instance.Id) != liberafx::Result::Ok) return Fail(TEXT("Could not set the CPU Sprite quality tier."));
    const auto visible = (!root || root->IsVisible()) && !actor->IsHidden() && !BudgetHidden();
    // #151 fix 2b, #285 stage 1: on the GPU sprite chain wherever there is compute, under a Render Texture target too.
    // A sorted Procedural Material sprite under a target stays on the CPU path: the slot pass reads its particle values
    // by instance (particle order), which sorted GPU instances are not in.
    const auto targetKeepsCpu = !system.TargetSlot.IsNone() && !system.bCustomMaterial && !system.ProceduralMaterial.IsEmpty() &&
        system.GpuSprites && system.GpuSprites->Sorted();
    if (system.GpuSprites && system.GpuProgram && !targetKeepsCpu && CVarLiberaCpuSpritesGpu.GetValueOnGameThread() != 0)
        return UpdateCpuSpriteOnGpu(instance, system, batch, count, context, view.data(), projection.data(), visible);
    // The paths never share a primitive: switching (the cvar) removes the other path's.
    batch.GpuSpritePrimitive.Reset();
    batch.GpuSpriteCapacity = 0;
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
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_Read);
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
    }
    auto order = TArray<uint32>{};
    auto keys = TArray<float>{};
    // #168 the sort reads effect-space positions, so it runs between the evaluation and the host conversion.
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_EvaluateSortConvert);
        auto evaluated = true;
        if (count > 0)
        {
            {
                TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_Evaluate);
                evaluated = evaluator.evaluate(particles.GetData(), static_cast<std::size_t>(count),
                    customStride ? custom.GetData() : nullptr, static_cast<std::size_t>(customStride), outputs.GetData()) == liberafx::Result::Ok;
            }
            if (evaluated)
            {
                TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_Sort);
                evaluated = LiberaParticleDrawOrder({system.SortMode, system.SortMethod, system.SortResolution}, view.data(), outputs, stride, positionSlot, particles, count, keys, order);
            }
            if (evaluated)
            {
                TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_Convert);
                evaluated = liberafx::convertRenderOutputsToHost(program, basis, outputs.GetData(), static_cast<std::size_t>(count),
                    &effectOrigin.X) == liberafx::Result::Ok;
            }
        }
        if (!evaluated) return Fail(TEXT("CPU Sprite Render Graph evaluation failed."));
    }
    auto& channels = batch.SpriteChannels;
    batch.ExtraValues.Reset();
    batch.ParticleValues.Reset();
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_BuildInstances);
        const auto slots = LiberaCpuSpriteInstances::FSlots{stride, positionSlot, rightSlot, upSlot, sizeSlot, colorSlot};
        if (!LiberaCpuSpriteInstances::Build(outputs.GetData(), slots, particles.GetData(), count, order.GetData(),
                system.HasSpriteAnimation ? &system.SpriteAnimation : nullptr, system.bFrameBlend,
                procedural ? materials.GetData() : nullptr, batch.Matrices, batch.Colors, channels))
            return Fail(TEXT("CPU Sprite transform or animation time is not valid."));
    }
    if (procedural)
    {
        for (auto index = 0; index < count; ++index)
        {
            auto values = materials[index];
            SetLocalTime(values, instance.Procedural ? instance.Procedural->LocalTime() : 0);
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
    if (!system.TargetSlot.IsNone() && !system.bCustomMaterial)
    {
        // #112: under a Render Texture target the quads go to the slot, never to the scene. Engine Material
        // sprites take the primitive path below; their primitive draws into the slot (#132, Placement.Slot).
        SubmitCpuSpriteTarget(instance, system, batch, drawWorld.GetOrigin(),
            visible && LiberaLodViews::DrawnAnywhere(instance.Lod, system.Placement.LodEntry)); // #146/#185: slots are not per view
        return true;
    }
    const auto extraStride = LiberaInstanceParameters::Append(system.Parameters, outputs, stride, order, count,
        batch.Matrices.Num(), SpriteExtraStride, basis, channels); // #300
    // The primitive frame only keeps instance matrices local for precision: the draw origin, no rotation.
    const auto rootTransform = FTransform(drawWorld.GetOrigin());
    const auto vertexReach = system.Parameters.reach(outputs.GetData(), stride, count) * basis.unitsPerMetre; // #375
    if (!batch.Primitive.IsValid())
    {
        auto overrides = TArray<TObjectPtr<UMaterialInterface>>{batch.Material.Get()};
        auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        created->Placement = InstancePlacement(system.Placement, instance);
        created->bVertexOffset = LiberaInstanceParameters::MovesVertices(system.Parameters);
        created->VertexReach = vertexReach;
        if (!created->CreateWithMatrices(Owner, system.Mesh.Get(), MakeArrayView(overrides), batch.Matrices, batch.Colors,
                rootTransform, {}, channels, extraStride))
            return Fail(TEXT("Could not create the CPU Sprite primitive."));
        batch.Primitive = MoveTemp(created);
    }
    else if (batch.Primitive->VertexReach = vertexReach;
        !batch.Primitive->UpdateMatrices(batch.Matrices, batch.Colors, rootTransform, {}, channels))
    {
        return Fail(TEXT("Could not update the CPU Sprite primitive."));
    }
    batch.Primitive->SetVisible(visible);
    return true;
}

namespace
{
// The CPU evaluator's draw context: simulation space to effect world through the Draw Matrix (drawWorld, host world),
// back to the effect basis. The same arithmetic on the game thread and in the shared prepare (#256).
void DrawContext(const FMatrix& drawWorld, const FMatrix& effectToWorld, double context[16])
{
    const auto effectDraw = drawWorld * effectToWorld.Inverse();
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) context[row * 4 + column] = effectDraw.M[column][row];
}
double LargestAxis(const double* m)
{
    auto most = 0.0;
    for (auto column = 0; column < 3; ++column)
        most = FMath::Max(most, FMath::Sqrt(m[column] * m[column] + m[4 + column] * m[4 + column] + m[8 + column] * m[8 + column]));
    return most;
}
}

// #151 fix 2b / #256: reads one CPU sprite draw's live particles from the host and packs them in the GPU particle
// layout, with the procedural material values and (when `context` is given or the Position is the particle's own) the
// auto-bounds position box and the CPU reach estimate. Touches no engine object: the shared effect world runs it on the
// game's threads for every component at once (PrepareCpuSprites), and the game thread runs it for a draw nobody
// prepared. The same arithmetic either way, so the render data does not depend on the thread count.
bool FLiberaSpawnableRenderState::FImpl::PackCpuSprite(liberafx::SpawnableHost& host, const FInstance& instance,
    const FCpuParticleDraw& system, const LiberaCpuParticleRendering::FBatch& batch, int32 count, const double* context,
    float localTime, FPreparedCpuSprite& out, FString& error) const
{
    out.LocalTime = localTime;
    const auto& program = *system.GpuProgram;
    const auto customSlots = static_cast<int32>(batch.ModelEvaluator->program().customSlotCount());
    const auto procedural = !system.ProceduralMaterial.IsEmpty();
    const auto extraCount = system.MaterialCustomSlots.Num() > 16 ? system.MaterialCustomSlots.Num() - 16 : 0;
    // #266: one big draw is read and packed in pieces on the game's threads (#251), not on the one thread that prepares
    // this component. Each piece reads 256 particles at a time into its own small buffers and packs them at once.
    // Every particle's words depend on that particle alone, and the pieces' boxes and reaches are combined in particle
    // order (min, max and the largest keep the first of equal values, as one pass does), so the result is the same
    // bits for any thread count.
    static constexpr int32 PieceParticles = 8192; // a multiple of the host's 256-particle reads
    struct FPiece
    {
        liberafx::CpuSpriteGpuBox Positions;
        double Reach = -1;
        const TCHAR* Error = nullptr;
    };
    struct FContext
    {
        liberafx::SpawnableHost* Host;
        const FCpuParticleDraw* System;
        const liberafx::draw::CpuSpriteGpuProgram* Program;
        liberafx::SpawnableScope Scope;
        uint8 Id[16];
        int32 Count, CustomSlots, ExtraCount;
        bool bProcedural, bBounds, bReach;
        double Rows[12], SizeScale, LengthScale;
        FPreparedCpuSprite* Out;
        TArray<FPiece> Pieces;
    } work{};
    LiberaNodeIdBytes(system.Id, work.Id);
    if (instance.Container.IsValid())
    {
        work.Scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(instance.Container, work.Scope.containerId);
        work.Scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instance.Id);
    }
    work.Host = &host;
    work.System = &system;
    work.Program = &program;
    work.Count = count;
    work.CustomSlots = customSlots;
    work.ExtraCount = extraCount;
    work.bProcedural = procedural;
    work.Out = &out;
    out.Count = count;
    out.Materials.Reset();
    out.Extras.Reset();
    out.Randoms.Reset();
    // Auto bounds from this frame's CPU positions (cpu-particle-speed.md, "Bounds"): through the Draw Matrix when the
    // Render Graph's Position is drawn (context), then effect space to host (relative to HostOrigin). A Fixed box
    // (the placement) needs none; without the context the game thread completes it.
    using FPositionSource = liberafx::draw::CpuSpriteGpuProgram::PositionSource;
    out.bBounds = false;
    out.Positions = {};
    out.Reach = -1;
    work.bBounds = system.Placement.BoundsMode != ELiberaBoundsMode::Fixed && program.positionSource != FPositionSource::None &&
        (program.positionSource == FPositionSource::Particle || context);
    if (work.bBounds)
    {
        double lanes[16];
        if (!LiberaCpuGpuFrames::EffectToHostLanes(host.coordinateBasis(), lanes))
        {
            error = TEXT("The CPU Sprite coordinate basis cannot convert effect space.");
            return false;
        }
        for (auto row = 0; row < 3; ++row)
            for (auto column = 0; column < 4; ++column)
            {
                if (program.positionSource == FPositionSource::Particle)
                {
                    work.Rows[row * 4 + column] = lanes[row * 4 + column];
                    continue;
                }
                auto sum = 0.0;
                for (auto k = 0; k < 4; ++k) sum += lanes[row * 4 + k] * context[k * 4 + column];
                work.Rows[row * 4 + column] = sum;
            }
        // One quad per particle sized by its Size: the reach is known on the CPU until the GPU measures it (and in runs
        // that render no frame, where the GPU never draws).
        work.bReach = system.GpuSprites->Parts() == 1 && !system.bModel && // #285: a model's reach is measured only
            !LiberaInstanceParameters::MovesVertices(system.Parameters);  // #375: and with World Offset
        work.SizeScale = system.DrawScale;
        work.LengthScale = FMath::Max(LargestAxis(lanes), LargestAxis(work.Rows));
    }
    out.MaterialBytes.Reset();
    out.MaterialRows = 0;
    if (procedural)
    {
        out.Materials.SetNumUninitialized(count);
        out.Extras.SetNumZeroed(count * extraCount);
        out.Randoms.SetNumUninitialized(count);
        if (extraCount == 0 && count > 0)
        {
            // The texture's bytes, laid out here so the game thread only hands them to the render thread.
            using namespace liberafx::procedural;
            out.MaterialRows = static_cast<int32>(particleMaterialRows(count));
            const auto bytes = static_cast<SIZE_T>(kLbParticleMaterialWidth) * out.MaterialRows * 16;
            const auto used = static_cast<SIZE_T>(count) * sizeof(LiberaParticleMaterialValues);
            out.MaterialBytes = TUniquePtr<uint8[]>(new uint8[bytes]); // only the rows' tail past the particles is zeroed
            FMemory::Memzero(out.MaterialBytes.Get() + used, bytes - used);
        }
    }
    out.Particles.SetNumUninitialized(count * static_cast<int32>(liberafx::kLbCpuSpriteGpuParticleWords));
    out.Custom.SetNumUninitialized(count * static_cast<int32>(program.customStride));
    work.Pieces.SetNum((count + PieceParticles - 1) / PieceParticles);
    const auto pieces = static_cast<uint32>(work.Pieces.Num());
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_ReadPack);
        const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::SpriteRead); // read and pack together
        liberafx::parallelFor(pieces > 1 ? FLiberaTaskScheduler::GetGameThreads() : liberafx::Threads{}, pieces,
            [](void* context, uint32 piece) noexcept
        {
            auto& work = *static_cast<FContext*>(context);
            auto& result = work.Pieces[static_cast<int32>(piece)];
            const auto& system = *work.System;
            const auto& program = *work.Program;
            auto& out = *work.Out;
            liberafx::RenderParticle particles[256];
            TArray<double, TInlineAllocator<1024>> custom;
            custom.SetNumZeroed(256 * work.CustomSlots);
            const auto end = FMath::Min(work.Count, static_cast<int32>(piece + 1) * PieceParticles);
            for (auto offset = static_cast<int32>(piece) * PieceParticles; offset < end; offset += 256)
            {
                const auto chunk = FMath::Min(256, end - offset);
                auto written = std::size_t{};
                if (work.Host->cpuParticleReadRender(work.Scope, work.Id, offset, particles, chunk, written,
                        work.CustomSlots ? custom.GetData() : nullptr, work.CustomSlots) != liberafx::Result::Ok ||
                        written != static_cast<std::size_t>(chunk))
                {
                    result.Error = TEXT("CPU Sprite Render Graph input read failed.");
                    return;
                }
                if (work.bProcedural)
                {
                    if (work.Host->cpuParticleReadMaterial(work.Scope, work.Id, offset, out.Materials.GetData() + offset,
                            chunk, written, system.MaterialCustomSlots.GetData()) != liberafx::Result::Ok ||
                            written != static_cast<std::size_t>(chunk))
                    {
                        result.Error = TEXT("CPU Sprite material attribute read failed.");
                        return;
                    }
                    if (work.ExtraCount && (work.Host->cpuParticleReadMaterialCustom(work.Scope, work.Id, offset,
                            system.MaterialCustomSlots.GetData() + 16, work.ExtraCount,
                            out.Extras.GetData() + offset * work.ExtraCount, chunk, written) != liberafx::Result::Ok ||
                            written != static_cast<std::size_t>(chunk)))
                    {
                        result.Error = TEXT("CPU Sprite custom data read failed.");
                        return;
                    }
                    // Channel 19 is the material random (standard[3]); the Render Graph colour wins over the material's.
                    for (auto index = offset; index < offset + chunk; ++index)
                    {
                        auto& values = out.Materials[index];
                        out.Randoms[index] = values.standard[3];
                        SetLocalTime(values, out.LocalTime);
                    }
                    if (out.MaterialBytes)
                        FMemory::Memcpy(out.MaterialBytes.Get() + static_cast<SIZE_T>(offset) * sizeof(LiberaParticleMaterialValues),
                            out.Materials.GetData() + offset, static_cast<SIZE_T>(chunk) * sizeof(LiberaParticleMaterialValues));
                }
                if (liberafx::packCpuSpriteGpuParticles(program, particles, static_cast<std::size_t>(chunk),
                        work.CustomSlots ? custom.GetData() : nullptr, static_cast<std::size_t>(work.CustomSlots),
                        out.Particles.GetData() + static_cast<SIZE_T>(offset) * liberafx::kLbCpuSpriteGpuParticleWords,
                        program.customStride ? out.Custom.GetData() + static_cast<SIZE_T>(offset) * program.customStride : nullptr,
                        work.bProcedural ? out.Randoms.GetData() + offset : nullptr) != liberafx::Result::Ok)
                {
                    result.Error = TEXT("Could not pack the CPU Sprite particles for the GPU.");
                    return;
                }
                if (!work.bBounds) continue;
                const auto box = liberafx::cpuSpriteGpuPositionBox(particles, static_cast<std::size_t>(chunk), work.Rows);
                if (box.valid)
                {
                    for (auto axis = 0; axis < 3; ++axis)
                    {
                        result.Positions.min[axis] = result.Positions.valid ? FMath::Min(result.Positions.min[axis], box.min[axis]) : box.min[axis];
                        result.Positions.max[axis] = result.Positions.valid ? FMath::Max(result.Positions.max[axis], box.max[axis]) : box.max[axis];
                    }
                    result.Positions.valid = true;
                }
                if (work.bReach)
                    result.Reach = FMath::Max(result.Reach, liberafx::cpuSpriteGpuSizeReach(program, particles,
                        static_cast<std::size_t>(chunk), work.SizeScale, work.LengthScale));
            }
        }, &work);
    }
    const LiberaHandoffTimings::FScope timing(LiberaHandoffTimings::EStage::SpritePack); // the pieces combined
    if (out.MaterialBytes) out.Materials.Empty();
    auto positions = liberafx::CpuSpriteGpuBox{};
    auto reach = -1.0;
    for (const auto& piece : work.Pieces)
    {
        if (piece.Error)
        {
            error = piece.Error;
            return false;
        }
        if (piece.Positions.valid)
        {
            for (auto axis = 0; axis < 3; ++axis)
            {
                positions.min[axis] = positions.valid ? FMath::Min(positions.min[axis], piece.Positions.min[axis]) : piece.Positions.min[axis];
                positions.max[axis] = positions.valid ? FMath::Max(positions.max[axis], piece.Positions.max[axis]) : piece.Positions.max[axis];
            }
            positions.valid = true;
        }
        reach = FMath::Max(reach, piece.Reach);
    }
    if (!work.bBounds) return true;
    out.Positions = positions;
    if (work.bReach) out.Reach = reach;
    out.bBounds = true;
    return true;
}

FPreparedCpuSprite FPreparedCpuSprite::Copy() const
{
    auto copy = FPreparedCpuSprite{};
    copy.Preparation = Preparation;
    copy.Count = Count;
    copy.LocalTime = LocalTime;
    copy.Particles = Particles;
    copy.Custom = Custom;
    copy.Materials = Materials;
    copy.Extras = Extras;
    copy.Randoms = Randoms;
    if (MaterialBytes)
    {
        const auto bytes = static_cast<SIZE_T>(liberafx::procedural::kLbParticleMaterialWidth) * MaterialRows * 16;
        copy.MaterialBytes = TUniquePtr<uint8[]>(new uint8[bytes]);
        FMemory::Memcpy(copy.MaterialBytes.Get(), MaterialBytes.Get(), bytes);
    }
    copy.MaterialRows = MaterialRows;
    copy.bBounds = bBounds;
    copy.Positions = Positions;
    copy.Reach = Reach;
    return copy;
}

// #256: every CPU sprite draw of this effect that took the GPU sprite path at its last update and still has its
// instance, read and packed now (any thread; nothing else touches this render state meanwhile). StageUpdate takes the
// result for the first (or only) LOD Fade variant; anything it does not take is dropped when the update ends.
void FLiberaSpawnableRenderState::FImpl::PrepareCpuSprites(liberafx::SpawnableHost& host)
{
    ++Preparation;
    if (bGpuAdmissionClosed || CVarLiberaCpuSpritesGpu.GetValueOnAnyThread() == 0) return;
    for (const auto& instance : Instances)
    {
        const auto& systems = instance->Definition->CpuParticles;
        if (instance->CpuDraws.Num() != systems.Num()) continue;
        for (auto index = 0; index < systems.Num(); ++index)
        {
            const auto& system = systems[index];
            const auto& batch = instance->CpuDraws[index];
            // A connected Draw Matrix is read from the host's values on the game thread: such a draw is not prepared.
            if (!batch.bGpuSpritePrepared || !system.GpuSprites || !system.GpuProgram || !batch.ModelEvaluator ||
                !system.DrawRows.IsEmpty() || !system.TargetSlot.IsNone())
                continue;
            uint8 id[16]{};
            LiberaNodeIdBytes(system.Id, id);
            auto scope = liberafx::SpawnableScope{};
            if (instance->Container.IsValid())
            {
                scope.kind = liberafx::SpawnableScopeKind::Instance;
                LiberaNodeIdBytes(instance->Container, scope.containerId);
                scope.instanceId = static_cast<liberafx::GeneratorInstanceId>(instance->Id);
            }
            auto count = std::size_t{};
            if (host.cpuParticleCount(scope, id, count) != liberafx::Result::Ok || count > 1000000) continue;
            if (instance->Prepared.Num() != systems.Num()) instance->Prepared.SetNum(systems.Num());
            auto& prepared = instance->Prepared[index];
            // Unconnected Draw Matrix: the effect's own placement (UpdateCpuSprite's drawWorld).
            const auto effectToWorld = Owner.EffectToWorldMatrix();
            double context[16];
            DrawContext(effectToWorld, effectToWorld, context);
            auto error = FString{};
            const auto packed = PackCpuSprite(host, *instance, system, batch, static_cast<int32>(count), context,
                static_cast<float>(host.timeSnapshot().effectTime - instance->Started), prepared, error);
            prepared.Preparation = packed ? Preparation : 0;
        }
    }
}

// #151 fix 2b: the live CPU particles, packed in the GPU particle layout, through the GPU sprite chain (the draw's
// lowered Render Graph, sort, sprite instances, scene writer) into a compute-written primitive.
bool FLiberaSpawnableRenderState::FImpl::UpdateCpuSpriteOnGpu(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch, int32 count, const double context[16], const double view[16],
    const double projection[4], bool visible)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_Gpu);
    batch.bGpuSpritePrepared = true; // #256: prepared on the game's threads from the next shared frame on
    const auto procedural = !system.ProceduralMaterial.IsEmpty();
    const auto localTime = instance.Procedural ? instance.Procedural->LocalTime() : 0.0f;
    // #256: the particles PrepareCpuSprites read and packed for this draw (variant 0 only; the LOD Fade variants of
    // a transition read their own), else read and pack them here.
    auto own = FPreparedCpuSprite{};
    auto* packed = static_cast<FPreparedCpuSprite*>(nullptr);
    const auto& placementViews = LiberaDrawViews::Filter(); // #285
    if (LiberaLodViews::CurrentVariant() == 0)
    {
        const auto systemIndex = static_cast<int32>(&system - instance.Definition->CpuParticles.GetData());
        if (instance.Prepared.IsValidIndex(systemIndex))
        {
            auto& item = instance.Prepared[systemIndex];
            if (item.Preparation == Preparation && item.Count == count && (!procedural || item.LocalTime == localTime)) packed = &item;
        }
    }
    const auto perView = placementViews.IsSplit();
    if (perView && placementViews.Index > 0 && PerViewPacked && PerViewPacked->Count == count)
    {
        own = PerViewPacked->Copy();
        packed = &own;
    }
    if (!packed)
    {
        auto* host = Owner.RenderHost();
        auto error = FString{};
        if (!host) return Fail(TEXT("CPU Sprite Render Graph input read failed."));
        if (!PackCpuSprite(*host, instance, system, batch, count, context, localTime, own, error)) return Fail(error);
        packed = &own;
    }
    else if (!packed->bBounds && system.Placement.BoundsMode != ELiberaBoundsMode::Fixed &&
        system.GpuProgram->positionSource != liberafx::draw::CpuSpriteGpuProgram::PositionSource::None)
    {
        // Prepared without the Draw Matrix (its Position is not the particle's own): the box needs this frame's context.
        auto* host = Owner.RenderHost();
        auto error = FString{};
        if (!host || !PackCpuSprite(*host, instance, system, batch, count, context, localTime, own, error))
            return Fail(error.IsEmpty() ? FString(TEXT("CPU Sprite Render Graph input read failed.")) : error);
        packed = &own;
    }
    if (perView && placementViews.Index == 0) PerViewPacked = packed->Copy();
    // #265: a batched draw hands its particle values to the batch (one texture for every member) instead.
    // A card in a draw stack (#130: other cards of the scope in its Sort Group) stays on its own primitive too: a batch
    // per card would interleave the stacks of overlapping effects (one effect's second card over another's first).
    auto stacked = system.Placement.bSorted && (system.Placement.Order != 0 || !instance.Definition->Ribbons.IsEmpty() ||
        !instance.Definition->Gpu.IsEmpty());
    for (const auto& other : instance.Definition->CpuParticles)
        stacked |= &other != &system && other.Placement.bSorted && system.Placement.bSorted && other.Placement.Group == system.Placement.Group;
    // #262: the instance's own placement (its anchor and LOD scope), as a separate primitive would get.
    const auto placement = InstancePlacement(system.Placement, instance);
    const auto batching = LiberaCpuSpriteBatches::Collecting() && !stacked &&
        (LiberaLodViews::CurrentVariant() == 0 || perView) &&
        !placement.LodToken.IsValid() && !placement.FadeToken.IsValid() && placement.Slot.IsNone() && system.TargetSlot.IsNone();
    // #285 stage 1: a sprite with its own quads under a Render Texture target goes to the slot pass, which runs the
    // chain itself (Engine Material sprites keep their primitive, drawn into the slot by #132).
    const auto slotQuads = !system.TargetSlot.IsNone() && !system.bCustomMaterial;
    if (batching && procedural)
    {
        if (!batch.BatchMember) batch.BatchMember = MakeShared<FLiberaCpuSpriteBatchMember>();
        auto& member = *batch.BatchMember;
        member.bProcedural = true;
        member.ExtraCount = uint32(system.MaterialCustomSlots.Num() > 16 ? system.MaterialCustomSlots.Num() - 16 : 0);
        member.Extras.Reset();
        auto data = MakeShared<FLiberaCpuSpriteBatchMember::FMaterialData, ESPMode::ThreadSafe>();
        data->Count = count;
        member.MaterialData.Reset();
        if (packed->MaterialBytes)
            data->Bytes = MoveTemp(packed->MaterialBytes);
        else if (packed->Materials.Num() == count)
        {
            data->Rows = MoveTemp(packed->Materials);
            member.Extras = MoveTemp(packed->Extras);
        }
        else
            return Fail(TEXT("CPU Sprite material values are missing."));
        member.MaterialData = data;
    }
    else if (procedural)
    {
        // As on the CPU path: the particle values texture (row = particle index, channel 20) and the material random.
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_CpuSprite_MaterialValues);
        const auto extraCount = system.MaterialCustomSlots.Num() > 16 ? system.MaterialCustomSlots.Num() - 16 : 0;
        if (packed->MaterialBytes)
        {
            batch.ParticleValues.Reset();
            batch.ExtraValues.Reset();
            batch.ExtraCount = 0;
            if (!LiberaCpuParticleRendering::UploadParticleValueBytes(batch, packed->MaterialRows, MoveTemp(packed->MaterialBytes)))
                return Fail(TEXT("Could not upload CPU Sprite material values."));
        }
        else
        {
            batch.ParticleValues = MoveTemp(packed->Materials);
            batch.ExtraValues = MoveTemp(packed->Extras);
            batch.ExtraCount = extraCount;
        }
        if (!packed->MaterialRows && !batch.ParticleValues.IsEmpty())
        {
            batch.BoundValuesMaterial = nullptr; // UploadMaterialValues sets the parameters itself
            if (!LiberaCpuParticleRendering::UploadMaterialValues(batch))
                return Fail(TEXT("Could not upload CPU Sprite material values."));
            batch.Material->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), 1);
        }
    }
    const LiberaHandoffTimings::FScope submitTiming(LiberaHandoffTimings::EStage::SpriteSubmit);
    auto frame = MakeShared<FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>();
    const auto reachEstimate = packed->Reach;
    if (!MakeCpuGpuFrame(instance, system, count, *packed, context, view, projection, *frame))
        return Fail(TEXT("The CPU Sprite coordinate basis cannot convert effect space."));
    frame->bParticleIndex = procedural;
    // #256 tests: the render data handed to the GPU sprite chain, the same whether the game's threads prepared it.
    LiberaHandoffTimings::MixDigest(frame->Particles.GetData(), frame->Particles.Num() * sizeof(uint32));
    LiberaHandoffTimings::MixDigest(frame->Custom.GetData(), frame->Custom.Num() * sizeof(float));
    LiberaHandoffTimings::MixDigest(frame->Positions.min, sizeof(frame->Positions.min));
    LiberaHandoffTimings::MixDigest(frame->Positions.max, sizeof(frame->Positions.max));
    LiberaHandoffTimings::MixDigest(&frame->Positions.valid, sizeof(bool));
    LiberaHandoffTimings::MixDigest(&reachEstimate, sizeof(reachEstimate));
    if (packed != &own) LiberaHandoffTimings::GPreparedTaken.fetch_add(1, std::memory_order_relaxed);
    auto& sprites = *system.GpuSprites;
    if (slotQuads)
    {
        batch.BatchMember.Reset();
        batch.GpuSpritePrimitive.Reset();
        batch.GpuSpriteCapacity = 0;
        batch.Primitive.Reset();
        if (!batch.RenderTarget) batch.RenderTarget = MakeRenderTargetHandle(system.TargetSlot, system.TargetBlend, system.Placement.Order);
        if (!batch.RenderTarget) return true;
        auto source = visible && LiberaLodViews::DrawnAnywhere(instance.Lod, system.Placement.LodEntry) // #146/#185
            ? sprites.RenderTargetSource(frame) : FLiberaRenderTargetGpuSource{};
        if (!source)
        {
            batch.RenderTarget->Clear();
            return true;
        }
        auto target = FLiberaRenderTargetSprites{};
        target.Gpu = MoveTemp(source);
        SubmitCpuSpriteTargetMaterial(instance, system, batch, target.Material);
        batch.RenderTarget->Submit(MoveTemp(target));
        return true;
    }
    // #265 (docs/design/draw-batching.md): in the shared effect world's completion the draw joins its world's batch
    // (one primitive and one chain per batch key), keeping its bounds, anchor, visibility and particle values as member
    // data. A draw views hide per effect (a LOD / LOD Fade token) or a render target slot stays on its own primitive.
    if (batching)
    {
        if (!batch.BatchMember) batch.BatchMember = MakeShared<FLiberaCpuSpriteBatchMember>();
        auto& member = *batch.BatchMember;
        if (!procedural)
        {
            member.bProcedural = false;
            member.MaterialData.Reset();
            member.Extras.Reset();
            member.ExtraCount = 0;
        }
        member.Owner = &Owner;
        member.Sprites = system.GpuSprites;
        member.ExtraFloats = LiberaInstanceParameters::ExtraFloats(system.Parameters, LiberaSpriteMaterials::kLbSystemChannels + 4);
        member.bVertexOffset = LiberaInstanceParameters::MovesVertices(system.Parameters);
        member.Mesh.Reset(system.Mesh.Get());
        member.Material.Reset(batch.Material.Get());
        member.Placement = placement;
        member.bVisible = visible;
        auto margin = 0.0;
        member.Box = FBox(ForceInit);
        member.Measured = FBox(ForceInit);
        if (frame->Positions.valid && sprites.ReachMargin(reachEstimate, margin))
        {
            const auto low = FVector(frame->Positions.min[0], frame->Positions.min[1], frame->Positions.min[2]) - FVector(margin);
            const auto high = FVector(frame->Positions.max[0], frame->Positions.max[1], frame->Positions.max[2]) + FVector(margin);
            member.Measured = FBox(low, high).ShiftBy(frame->HostOrigin);
            member.Box = placement.TrueBox(&Owner, member.Measured);
        }
        else if (placement.BoundsMode == ELiberaBoundsMode::Fixed)
        {
            member.Box = placement.TrueBox(&Owner, FBox(ForceInit));
        }
        // #262: the instance's anchor (effect-to-world x its instance translation), the sort point a separate
        // primitive would use; the segment origin stays the effect origin the particles are relative to (HostOrigin).
        auto effectToWorld = FMatrix::Identity;
        if (!LiberaDrawPlacement::AnchorFrame(&Owner, placement.Anchor.Get(), member.Anchor, effectToWorld)) member.Anchor = frame->HostOrigin;
        member.Frame = frame;
        member.Key = LiberaCpuSpriteBatches::Key(member);
        LiberaCpuSpriteBatches::Submit(batch.BatchMember.ToSharedRef());
        batch.GpuSpritePrimitive.Reset();
        batch.GpuSpriteCapacity = 0;
        batch.Primitive.Reset();
        return true;
    }
    batch.BatchMember.Reset();
    const auto needed = FMath::Max(sprites.InstanceCount(count), 1);
    if (!batch.GpuSpritePrimitive || batch.GpuSpriteCapacity < needed)
    {
        // Grows by LiberaCpuSpriteBatches::Capacity; the instances past this frame's particles are hidden by the scene writer.
        const auto capacity = LiberaCpuSpriteBatches::Capacity(needed);
        auto overrides = TArray<TObjectPtr<UMaterialInterface>>{batch.Material.Get()};
        auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        created->Placement = InstancePlacement(system.Placement, instance);
        created->bVertexOffset = LiberaInstanceParameters::MovesVertices(system.Parameters);
        batch.GpuSpritePrimitive.Reset();
        // Channels 4-19, then the particle index (channel 20) and three spare floats: whole custom vectors (#300: and the
        // material parameters after them).
        if (!created->CreateForCompute(Owner, system.Mesh.Get(), overrides, capacity,
                LiberaInstanceParameters::ExtraFloats(system.Parameters, LiberaSpriteMaterials::kLbSystemChannels + 4)))
            return Fail(TEXT("Could not create the CPU Sprite GPU primitive."));
        batch.GpuSpritePrimitive = MoveTemp(created);
        batch.GpuSpriteCapacity = capacity;
    }
    batch.Primitive.Reset();
    auto& primitive = *batch.GpuSpritePrimitive;
    // Bounds (bounds.md): the position box grown by the sprites' measured reach; else (a Position that is not the
    // particle position, or before the first download) the scene-wide box. The placement applies a Fixed box and
    // the Auto padding.
    auto margin = 0.0;
    if (frame->Positions.valid && sprites.ReachMargin(reachEstimate, margin))
    {
        const auto low = FVector(frame->Positions.min[0], frame->Positions.min[1], frame->Positions.min[2]) - FVector(margin);
        const auto high = FVector(frame->Positions.max[0], frame->Positions.max[1], frame->Positions.max[2]) + FVector(margin);
        primitive.SetComputeBounds(FBoxSphereBounds(FBox(low, high).ShiftBy(frame->HostOrigin)));
    }
    else
    {
        primitive.SetComputeBounds(FLiberaNativeInstancedMeshPrimitive::SceneWideBounds());
    }
    primitive.SetVisible(visible);
    primitive.LiveInstanceCount = sprites.InstanceCount(count);
    // False only while the new primitive has no scene proxy yet (new instances are hidden until the first write).
    sprites.Write(primitive.GetScene(), primitive.GetSceneDesc(), batch.GpuSpriteCapacity, frame);
    return true;
}
