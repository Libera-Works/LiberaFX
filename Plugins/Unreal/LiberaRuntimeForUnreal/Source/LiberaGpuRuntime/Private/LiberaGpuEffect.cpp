// A GPU particle program for the engine: Core reads and checks the program (liberafx/engine/Gpu/LbGpuPayload.h);
// this file finds its textures and makes the steps that the draws take.
#include "Gpu/LiberaGpuEffect.h"
#include "LiberaGpuShaders.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "Engine/Texture2D.h"

namespace
{
namespace lbgpu = liberafx::gpu_payload;

FString Utf8Text(const std::string& text)
{
    if (text.empty()) return {};
    const auto converted = FUTF8ToTCHAR(text.data(), static_cast<int32>(text.size()));
    return FString(converted.Length(), converted.Get());
}

// A renderer binding as its RenderSprite flow step: the Render Graph and its contract slots (Core's slot order).
// False for a renderer kind this plugin does not know (#302): it must not draw as another kind.
bool RenderStep(const lbgpu::Renderer& renderer, FLiberaGpuFlowStep& step)
{
    step.Kind = TEXT("RenderSprite");
    step.Id = Utf8Text(renderer.flowId);
    step.Index = INDEX_NONE;
    step.SizeScale = static_cast<float>(renderer.sizeScale);
    step.bFrameBlend = renderer.frameBlend;
    step.SortMode = static_cast<int32>(renderer.sortMode);
    step.SortMethod = static_cast<int32>(renderer.sortMethod);
    step.SortResolution = static_cast<int32>(renderer.sortResolution);
    if (renderer.bounds && renderer.bounds->mode == liberafx::draw::BoundsMode::Fixed)
    {
        step.bSortBox = true;
        step.SortBoxCenter = FVector(renderer.bounds->center[0], renderer.bounds->center[1], renderer.bounds->center[2]);
        step.SortBoxExtent = FVector(renderer.bounds->extent[0], renderer.bounds->extent[1], renderer.bounds->extent[2]);
    }
    const auto& graph = renderer.renderGraph;
    step.RenderPacket = TArray<uint8>(graph.packet.data(), static_cast<int32>(graph.packet.size()));
    step.RenderStride = static_cast<int32>(graph.stride);
    const auto& slots = graph.slots;
    step.RenderPositionSlot = slots[0];
    LiberaGpuSetStepParameters(step, renderer.materialParameters);
    switch (renderer.kind)
    {
    case lbgpu::RendererKind::Model:
        step.bModel = true;
        step.RenderRightSlot = slots[1];
        step.RenderUpSlot = slots[2];
        step.RenderZAxisSlot = slots[3];
        step.RenderScaleSlot = slots[4];
        step.RenderColorSlot = slots[5];
        break;
    case lbgpu::RendererKind::Decal:
        // #175: the box rows (position, xAxis, yAxis, zAxis, size, color) read back for engine decals.
        step.bDecal = true;
        step.RenderRightSlot = slots[1];
        step.RenderUpSlot = slots[2];
        step.RenderZAxisSlot = slots[3];
        step.RenderScaleSlot = slots[4];
        step.RenderColorSlot = slots[5];
        break;
    case lbgpu::RendererKind::Light:
        // #150: position, color, brightness, radius: fake lights made on the GPU, or read back for engine lights.
        step.bLight = true;
        step.RenderRightSlot = slots[1];
        step.RenderUpSlot = slots[2];
        step.RenderZAxisSlot = slots[3];
        break;
    case lbgpu::RendererKind::Metaball:
        step.bMetaball = true;
        step.RenderRightSlot = slots[1]; // radius
        step.RenderUpSlot = slots[2];    // weight
        step.RenderColorSlot = slots[3];
        step.RenderShapeSlot = FMath::Max(slots[4], 0);
        step.MetaballIsoLevel = static_cast<float>(renderer.metaball.isoLevel);
        step.MetaballVoxelSize = static_cast<float>(renderer.metaball.voxelSize);
        step.MetaballMaxGridResolution = static_cast<int32>(renderer.metaball.maxGridResolution);
        break;
    case lbgpu::RendererKind::Sprite:
        step.RenderRightSlot = slots[1];
        step.RenderUpSlot = slots[2];
        step.RenderSizeSlot = slots[3];
        step.RenderColorSlot = slots[4];
        break;
    default:
        return false;
    }
    if (renderer.spriteAnimation)
    {
        step.bSpriteAnimation = true;
        step.SpritePartCount = static_cast<int32>(renderer.spriteAnimation->partCount);
        step.SpriteValues.Reserve(static_cast<int32>(renderer.spriteAnimation->values.size()));
        for (const auto value : renderer.spriteAnimation->values) step.SpriteValues.Add(static_cast<float>(value));
    }
    return true;
}

// The steps of a program.
bool ReadFlow(const lbgpu::Program& program, TArray<FLiberaGpuFlowStep>& flow, FString& error)
{
    for (const auto* kind : {TEXT("Spawn"), TEXT("Update")})
    {
        auto& step = flow.AddDefaulted_GetRef();
        step.Kind = kind;
        step.Index = flow.Num() - 1;
    }
    for (const auto& renderer : program.renderers)
    {
        if (!RenderStep(renderer, flow.AddDefaulted_GetRef()))
        {
            error = FString::Printf(TEXT("Unknown GPU renderer kind %u."), static_cast<uint32>(renderer.kind));
            return false;
        }
    }
    for (auto& step : flow) step.ParticleLayout = program.particleLayout;
    return true;
}

// Whether the engine has to find a texture for this slot.
bool NeedsTexture(const lbgpu::Resource& resource)
{
    return !resource.producer && resource.kind != lbgpu::ResourceKind::SceneDepth && resource.path != "builtin:white";
}
}

FGuid LiberaGpuGuid(const liberafx::gpu_payload::Id& id)
{
    uint32 words[4]{};
    for (auto index = 0; index < 16; ++index) words[index / 4] = words[index / 4] << 8 | id[index];
    return FGuid(words[0], words[1], words[2], words[3]);
}

FLiberaGpuEffect::FLiberaGpuEffect() = default;
FLiberaGpuEffect::~FLiberaGpuEffect() = default;

TSharedPtr<const FLiberaGpuEffect> FLiberaGpuEffect::Create(FProgram program, FTextureResolver resolve, FString& error)
{
    check(IsInGameThread());
    if (!program || program->capacity < 1 || program->capacity > uint32(MAX_int32))
    {
        error = TEXT("The capacity of a GPU program is out of range.");
        return nullptr;
    }
    const TSharedPtr<FLiberaGpuEffect> effect = MakeShareable(new FLiberaGpuEffect);
    if (!ReadFlow(*program, effect->Flow, error)) return nullptr;
    for (const auto& resource : program->resources)
    {
        auto& texture = effect->Textures.AddDefaulted_GetRef();
        if (!NeedsTexture(resource)) continue;
        const auto identity = Utf8Text(resource.path);
        texture.Reset(resolve(identity));
        if (!texture)
        {
            error = FString::Printf(TEXT("GPU texture not found or wrong type: %s"), *identity);
            return nullptr;
        }
    }
    effect->Program = MoveTemp(program);
    return effect;
}
