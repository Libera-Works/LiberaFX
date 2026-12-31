// A GPU particle program as an asset (#139): Core reads and checks the program (liberafx/engine/Gpu/LbGpuPayload.h);
// this file only turns Core's Program into the asset's saved fields and resolves its textures to UTexture2D.
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuShaders.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "Engine/Texture2D.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"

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

FLiberaGpuTopologyDraw TopologyDraw(const lbgpu::TopologyDraw& source)
{
    auto draw = FLiberaGpuTopologyDraw{};
    draw.NodeId = LiberaGpuGuid(source.nodeId);
    draw.Rule = static_cast<uint32>(source.rule);
    draw.TrailPoints = source.trailPoints;
    draw.MaxAge = source.maxAge;
    draw.MaxSegment = source.maxSegment;
    draw.TailWidth = source.tailWidth;
    draw.TailAlpha = source.tailAlpha;
    draw.MinDistance = source.minDistance;
    draw.MaxLength = source.maxLength;
    draw.ExposureCompensation = source.exposureCompensation;
    draw.Subdivisions = source.subdivisions;
    draw.Curve = source.curve;
    draw.Center = FVector3f(source.center[0], source.center[1], source.center[2]);
    draw.Width = source.width;
    draw.Tint = FLinearColor(source.tint[0], source.tint[1], source.tint[2], source.tint[3]);
    draw.bCameraFacing = source.cameraFacing;
    draw.bCrossRibbon = source.crossRibbon;
    draw.bLoop = source.loop;
    draw.bDirect = source.direct;
    draw.Up = FVector3f(source.up[0], source.up[1], source.up[2]);
    draw.UvMode = source.uvMode;
    draw.Uv = FVector4f(source.uv[0], source.uv[1], source.uv[2], source.uv[3]);
    draw.SizeScale = source.sizeScale;
    draw.Radius = source.radius;
    draw.MaxNeighbors = source.maxNeighbors;
    draw.MaxDistance = source.maxDistance;
    draw.Metric = source.metric;
    draw.Falloff = source.falloff;
    draw.Aggregate = source.aggregate;
    draw.Passes = source.passes;
    draw.BlendWeight = source.blendWeight;
    draw.bIncludeSelf = source.includeSelf;
    draw.FilterLength = source.filterLength;
    if (source.custom)
    {
        const auto& custom = *source.custom;
        draw.CustomPacket = TArray<uint8>(custom.packet.data(), static_cast<int32>(custom.packet.size()));
        draw.CustomStride = custom.stride;
        draw.CustomLinkTo = custom.linkTo;
        draw.CustomWidth = custom.width;
        draw.CustomColor = custom.color;
        draw.bCustomWrap = custom.wrap;
        for (const auto& input : custom.inputs) draw.CustomInputs.Add(FVector4f(input[0], input[1], input[2], input[3]));
    }
    if (source.drawMatrix)
        for (const auto& row : *source.drawMatrix) draw.DrawRows.Add(LiberaGpuGuid(row));
    if (source.look)
        for (const auto& node : *source.look) draw.LookNodes.Add(LiberaGpuGuid(node));
    if (source.renderGraph)
    {
        draw.RenderPacket = TArray<uint8>(source.renderGraph->packet.data(), static_cast<int32>(source.renderGraph->packet.size()));
        draw.RenderStride = source.renderGraph->stride;
    }
    draw.bPublishOnly = source.publishOnly;
    draw.Links = source.links;
    draw.Constraint = source.constraint;
    draw.Group = source.group;
    draw.SurfaceSet = source.surfaceSet;
    draw.LodEntry = source.target.levels;
    return draw;
}
}

FGuid LiberaGpuGuid(const liberafx::gpu_payload::Id& id)
{
    uint32 words[4]{};
    for (auto index = 0; index < 16; ++index) words[index / 4] = words[index / 4] << 8 | id[index];
    return FGuid(words[0], words[1], words[2], words[3]);
}

FLiberaGpuFieldSource LiberaGpuFieldSourceFrom(const std::optional<liberafx::gpu_payload::FieldSource>& source)
{
    auto output = FLiberaGpuFieldSource{};
    if (!source) return output;
    for (const auto& tag : source->tags) output.Tags.Add(Utf8Text(tag));
    output.Cell = static_cast<float>(source->cell);
    output.Slots = static_cast<int32>(source->slots);
    return output;
}

static FLiberaGpuPointSetPublishDesc PublishFrom(const lbgpu::PointSetPublish& publish)
{
    auto desc = FLiberaGpuPointSetPublishDesc{};
    desc.Set = publish.set;
    desc.Topology = publish.topology == lbgpu::kLbNoTopologyDraw ? -1 : static_cast<int32>(publish.topology);
    desc.Points = publish.points;
    desc.Primitives = publish.primitives;
    desc.Slots = publish.slots;
    desc.RegionWords = publish.regionWords;
    desc.ScratchWords = publish.scratchWords;
    desc.Events = publish.events;
    return desc;
}

TArray<FLiberaGpuFluidSurfaceEvents> LiberaGpuFluidSurfaceEventsFrom(const std::vector<liberafx::gpu_payload::SurfaceEvents>& events)
{
    auto output = TArray<FLiberaGpuFluidSurfaceEvents>{};
    for (const auto& item : events) output.Add({PublishFrom(item.publish), item.events.amount, item.events.fromSpeed});
    return output;
}

FLiberaGpuFluidField LiberaGpuFluidFieldFrom(const liberafx::gpu_payload::FluidField& field)
{
    auto output = FLiberaGpuFluidField{};
    if (field.tags.empty()) return output;
    for (const auto& tag : field.tags) output.Tags.Add(Utf8Text(tag));
    output.Factor = static_cast<int32>(field.grid.factor);
    output.Dims = FIntVector(static_cast<int32>(field.grid.dims[0]), static_cast<int32>(field.grid.dims[1]),
        static_cast<int32>(field.grid.dims[2]));
    return output;
}

ULiberaGpuEffectAsset* ULiberaGpuEffectAsset::CreateInMemory(UObject* outer, TConstArrayView<uint8> bundle, FString& error)
{
    if (!IsInGameThread() || (outer && !IsValid(outer)))
    {
        error = TEXT("GPU asset creation requires a valid outer on the game thread.");
        return nullptr;
    }
    auto asset = NewObject<ULiberaGpuEffectAsset>(outer ? outer : GetTransientPackage());
    if (!asset->ImportBundle(bundle, error))
    {
        asset->MarkAsGarbage();
        return nullptr;
    }
    return asset;
}

ULiberaGpuEffectAsset* ULiberaGpuEffectAsset::CreateInMemory(UObject* outer, const liberafx::gpu_payload::Program& program,
    FTextureResolver resolve, FString& error)
{
    if (!IsInGameThread() || (outer && !IsValid(outer)))
    {
        error = TEXT("GPU asset creation requires a valid outer on the game thread.");
        return nullptr;
    }
    auto asset = NewObject<ULiberaGpuEffectAsset>(outer ? outer : GetTransientPackage());
    if (!asset->ImportProgram(program, resolve, error))
    {
        asset->MarkAsGarbage();
        return nullptr;
    }
    return asset;
}

bool ULiberaGpuEffectAsset::ImportBundle(TConstArrayView<uint8> bundle, FString& error)
{
    if (!IsInGameThread() || bundle.Num() > MaximumBundleBytes)
    {
        error = TEXT("GPU bundle is too large or import is not on the game thread.");
        return false;
    }
    auto program = lbgpu::Program{};
    auto describeError = liberafx::draw::DescribeError{};
    if (lbgpu::readGpuProgram(bundle.GetData(), static_cast<std::size_t>(bundle.Num()), program, &describeError) != liberafx::Result::Ok)
    {
        error = Utf8Text(describeError.message);
        return false;
    }
    // A standalone bundle names its textures by engine object path.
    return ImportProgram(program, [](const FString& path) -> UTexture2D*
    {
        return FSoftObjectPath(path).IsValid() ? LoadObject<UTexture2D>(nullptr, *path) : nullptr;
    }, error);
}

bool ULiberaGpuEffectAsset::ImportProgram(const liberafx::gpu_payload::Program& program, FTextureResolver resolve, FString& error)
{
    if (!IsInGameThread() || program.capacity < 1 || program.capacity > uint32(MAX_int32))
    {
        error = TEXT("GPU program import is not on the game thread or its capacity is out of range.");
        return false;
    }
    auto newKernels = TArray<FLiberaGpuKernelPacket>{};
    auto newFlow = TArray<FLiberaGpuFlowStep>{};
    for (auto stage = 0; stage < 2; ++stage)
    {
        const auto& kernel = program.kernels[stage];
        auto packet = FLiberaGpuKernelPacket{};
        packet.Id = Utf8Text(kernel.id);
        packet.bUpdate = stage == static_cast<int32>(lbgpu::Stage::Update);
        packet.Bytes = TArray<uint8>(kernel.packet.data(), static_cast<int32>(kernel.packet.size()));
        auto step = FLiberaGpuFlowStep{};
        step.Kind = packet.bUpdate ? TEXT("Update") : TEXT("Spawn");
        step.Id = packet.Id;
        step.Index = stage;
        newKernels.Add(MoveTemp(packet));
        newFlow.Add(MoveTemp(step));
    }
    for (const auto& renderer : program.renderers)
    {
        if (RenderStep(renderer, newFlow.AddDefaulted_GetRef())) continue;
        error = FString::Printf(TEXT("Unknown GPU renderer kind %u."), static_cast<uint32>(renderer.kind));
        return false;
    }
    // Resources in slot order: engine textures resolve here; generated ones bind to their producer at spawn.
    auto newTextures = TArray<FLiberaGpuTextureBinding>{};
    for (const auto& resource : program.resources)
    {
        auto binding = FLiberaGpuTextureBinding{};
        binding.Id = Utf8Text(resource.id);
        if (resource.producer)
        {
            binding.GeneratedProducerNodeId = LiberaGpuGuid(*resource.producer).ToString(EGuidFormats::DigitsWithHyphens);
            binding.GeneratedOutput = uint32(resource.output);
        }
        else if (resource.kind == lbgpu::ResourceKind::SceneDepth)
            binding.bSceneDepth = true;
        else if (resource.path == "builtin:white")
            binding.bBuiltinWhite = true;
        else
        {
            const auto path = Utf8Text(resource.path);
            binding.Texture = resolve(path);
            if (!binding.Texture)
            {
                error = FString::Printf(TEXT("GPU texture not found or wrong type: %s"), *path);
                return false;
            }
        }
        newTextures.Add(MoveTemp(binding));
    }
    auto newTopologyDraws = TArray<FLiberaGpuTopologyDraw>{};
    for (const auto& source : program.topologyDraws)
    {
        auto draw = TopologyDraw(source);
        draw.bSurface = !source.publishOnly && source.surface();
        draw.ValueRows = source.valueRows;
        draw.PointValues = TArray<uint32>(source.pointValues.data(), static_cast<int32>(source.pointValues.size()));
        draw.SurfaceVertices = draw.bSurface ? source.surfaceVertices(program.capacity) : 0u;
        newTopologyDraws.Add(MoveTemp(draw));
    }
    auto newParticleFields = TArray<FLiberaGpuParticleFieldGather>{};
    for (const auto& field : program.particleFields)
    {
        auto gather = FLiberaGpuParticleFieldGather{};
        gather.Field = static_cast<int32>(field.field);
        gather.BoxMin = FVector(field.boxMin[0], field.boxMin[1], field.boxMin[2]);
        gather.Cell = field.cell;
        gather.Dims = FIntVector(static_cast<int32>(field.dims[0]), static_cast<int32>(field.dims[1]), static_cast<int32>(field.dims[2]));
        gather.Channel = static_cast<int32>(field.channel);
        gather.CustomOffset = static_cast<int32>(field.customOffset);
        gather.CustomWidth = static_cast<int32>(field.customWidth);
        newParticleFields.Add(gather);
    }
    // #140: Core checked the capacities against the program; the snapshot walks exactly the buffers the runtime builds.
    auto newPointSetPublishes = TArray<FLiberaGpuPointSetPublishDesc>{};
    for (const auto& publish : program.pointSetPublishes)
    {
        const auto desc = PublishFrom(publish);
        const auto slots = desc.Topology < 0 ? program.capacity * liberafx::gpu_point_set::publishCopies(desc.Events)
            : newTopologyDraws.IsValidIndex(desc.Topology) && newTopologyDraws[desc.Topology].bPublishOnly
                ? newTopologyDraws[desc.Topology].PointCapacity(static_cast<int32>(program.capacity)) : 0u;
        if (slots == 0 || slots != desc.Slots || desc.RegionWords == 0)
        {
            error = TEXT("GPU Point Set publish does not match its particles or publish-only topology.");
            return false;
        }
        newPointSetPublishes.Add(desc);
    }
    auto newConstraints = TArray<FLiberaGpuConstraints>{};
    for (const auto& c : program.constraints)
    {
        auto& constraint = newConstraints.AddDefaulted_GetRef();
        constraint.Iterations = c.iterations;
        constraint.Substeps = c.substeps;
        constraint.Compliance = c.compliance;
        constraint.BendCompliance = c.bendCompliance;
        constraint.Damping = c.damping;
        constraint.BreakStretch = c.breakStretch;
        constraint.IdOffset = c.idOffset;
        constraint.PrevOffset = c.prevOffset;
        constraint.RestOffset = c.restOffset;
        constraint.InvMassOffset = c.invMassOffset;
        constraint.LinkOffset = c.linkOffset;
        constraint.RestScaleOffset = c.restScaleOffset;
        constraint.TensionOffset = c.tensionOffset;
        constraint.CollideRadius = c.collideRadius;
        constraint.CollideFriction = c.collideFriction;
        for (auto index = 0u; index < c.shapeCount * 2; ++index)
            constraint.Shapes.Emplace(c.shapes[index * 4], c.shapes[index * 4 + 1], c.shapes[index * 4 + 2], c.shapes[index * 4 + 3]);
    }
    Capacity = static_cast<int32>(program.capacity);
    BatchFallback = liberafx::gpu_batch::programFallback(program); // #274
    AuthoredSpawnRate = program.spawnRate ? static_cast<float>(*program.spawnRate) : -1.0f;
    bDynamicSpawnRate = program.dynamicSpawnRate;
    ContentHash = Utf8Text(program.contentHash);
    Kernels = MoveTemp(newKernels);
    Textures = MoveTemp(newTextures);
    Flow = MoveTemp(newFlow);
    TopologyDraws = MoveTemp(newTopologyDraws);
    FieldSource = LiberaGpuFieldSourceFrom(program.fieldSource);
    ParticleFields = MoveTemp(newParticleFields);
    PointSetPublishes = MoveTemp(newPointSetPublishes);
    EventSpawnSet = program.eventSpawn ? program.eventSpawn->set : 0u; // #212
    EventSpawnPerEvent = program.eventSpawn ? program.eventSpawn->perEvent : 0u;
    Constraints = MoveTemp(newConstraints);
    error.Reset();
    return true;
}
