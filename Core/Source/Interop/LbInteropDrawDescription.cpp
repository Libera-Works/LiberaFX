// #139 draw descriptions through the C ABI (liberafx/Renderer.h).
#if defined(LIBERA_INTEROP_BUILD)
#include "LbInteropMaterialParameters.h"
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace interop_draw_description_detail {
using namespace liberafx::draw;

static_assert(LIBERA_DRAW_METABALL == static_cast<int>(Kind::Metaball) && LIBERA_DRAW_DEBUG_MODEL == static_cast<int>(Kind::DebugModel) &&
    LIBERA_DRAW_DECAL == static_cast<int>(Kind::Decal) && LIBERA_DRAW_PROJECT == static_cast<int>(Kind::Project) && LIBERA_DRAW_LIGHT == static_cast<int>(Kind::Light), "C draw kinds follow Core's");

template <typename T>
auto copyOut(const T& full, T* out) -> LiberaResult
{
    if (!out || out->structSize < sizeof(std::uint32_t)) return LIBERA_INVALID_ARGUMENT;
    const auto size = std::min<std::uint32_t>(out->structSize, sizeof(T));
    std::memcpy(out, &full, size);
    out->structSize = size;
    return LIBERA_OK;
}

auto copyBytes(const void* data, std::size_t size, std::size_t element, void* destination, std::uint64_t capacity,
    std::uint64_t* outCount) -> LiberaResult
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = size;
    if (size == 0) return LIBERA_OK;
    if (!destination || capacity < size) return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, data, size * element);
    return LIBERA_OK;
}

auto copyText(const std::string& text, std::uint8_t* destination, std::uint64_t capacity, std::uint64_t* outCount)
    -> LiberaResult
{
    return copyBytes(text.data(), text.size(), 1, destination, capacity, outCount);
}

auto find(LiberaRenderDescriptionHandle handle, std::uint32_t index) -> const Draw*
{
    return handle && index < handle->description.draws.size() ? &handle->description.draws[index] : nullptr;
}

static_assert(LIBERA_RENDERER_VALUE_FLOAT == static_cast<int>(RendererValueType::Float) &&
    LIBERA_RENDERER_VALUE_INT == static_cast<int>(RendererValueType::Int) &&
    LIBERA_RENDERER_VALUE_BOOL == static_cast<int>(RendererValueType::Bool) &&
    LIBERA_RENDERER_VALUE_STRING == static_cast<int>(RendererValueType::String), "C renderer value types follow Core's");

auto inputs(const Draw& draw, std::uint32_t list) -> const std::vector<Input>*
{
    if (list == LIBERA_DRAW_LIST_INPUTS) return &draw.inputs;
    if (list == LIBERA_DRAW_LIST_MODEL_INPUTS && draw.model) return &draw.model->inputs;
    return nullptr;
}
auto materials(const Draw& draw, std::uint32_t list) -> const std::vector<MaterialSlot>*
{
    if (list == LIBERA_DRAW_LIST_MATERIALS) return &draw.materials;
    if (list == LIBERA_DRAW_LIST_MODEL_MATERIALS && draw.model) return &draw.model->materials;
    return nullptr;
}
auto textures(const Draw& draw, std::uint32_t list) -> const std::vector<Texture>*
{
    if (list == LIBERA_DRAW_LIST_TEXTURES) return &draw.textures;
    if (list == LIBERA_DRAW_LIST_MODEL_TEXTURES && draw.model) return &draw.model->textures;
    return nullptr;
}
} // namespace interop_draw_description_detail
using namespace interop_draw_description_detail;

LiberaResult LIBERA_INTEROP_CALL libera_render_describe(const uint8_t* json, uint64_t byteCount, uint32_t includePreview,
    uint32_t featureLevel, LiberaRenderDescriptionHandle* outDescription, char* message, uint64_t messageCapacity)
{
    if (!outDescription) return LIBERA_INVALID_ARGUMENT;
    *outDescription = nullptr;
    if (message && messageCapacity) message[0] = '\0';
    if (!json || byteCount > SIZE_MAX || featureLevel > liberafx::levels::kLbMaxFeatureLevel) return LIBERA_INVALID_ARGUMENT;
    auto* handle = new (std::nothrow) LiberaRenderDescription{};
    if (!handle) return LIBERA_OUT_OF_MEMORY;
    auto error = DescribeError{};
    const auto result = describeRender(json, static_cast<std::size_t>(byteCount), handle->description,
        includePreview != 0, &error, featureLevel);
    if (result != liberafx::Result::Ok)
    {
        delete handle;
        if (message && messageCapacity)
        {
            const auto length = std::min<std::size_t>(error.message.size(), static_cast<std::size_t>(messageCapacity - 1));
            std::memcpy(message, error.message.data(), length);
            message[length] = '\0';
        }
        return static_cast<LiberaResult>(result);
    }
    *outDescription = handle;
    return LIBERA_OK;
}

void LIBERA_INTEROP_CALL libera_render_description_destroy(LiberaRenderDescriptionHandle description)
{
    delete description;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_info(
    LiberaRenderDescriptionHandle description, LiberaRenderDescriptionInfo* info)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    auto full = LiberaRenderDescriptionInfo{};
    full.structSize = sizeof(full);
    full.drawCount = static_cast<std::uint32_t>(description->description.draws.size());
    full.sortGroupCount = static_cast<std::uint32_t>(std::min<std::size_t>(description->description.sortGroups.size(), 16));
    for (auto index = 0u; index < full.sortGroupCount; ++index)
        full.sortGroupGlobalOrder[index] = description->description.sortGroups[index];
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_render_view(
    LiberaRenderDescriptionHandle description, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    return copyText(description->description.renderView, destination, capacity, outByteCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaDrawInfo* info)
{
    const auto* draw = find(description, index);
    if (!draw) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    auto full = LiberaDrawInfo{};
    full.structSize = sizeof(full);
    full.kind = static_cast<std::uint32_t>(draw->kind);
    std::memcpy(full.nodeId, draw->nodeId.data(), 16);
    std::memcpy(full.systemNodeId, draw->systemNodeId.data(), 16);
    full.flags = (draw->drawMatrix ? LIBERA_DRAW_HAS_DRAW_MATRIX : 0u) |
        (draw->spriteAnimation ? LIBERA_DRAW_HAS_SPRITE_ANIMATION : 0u) |
        (draw->proceduralTexture ? LIBERA_DRAW_HAS_PROCEDURAL_TEXTURE : 0u) |
        (draw->proceduralMaterial ? LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL : 0u) |
        (draw->proceduralModel ? LIBERA_DRAW_HAS_PROCEDURAL_MODEL : 0u) |
        (draw->frameBlend ? LIBERA_DRAW_FRAME_BLEND : 0u) |
        (draw->renderGraph ? LIBERA_DRAW_HAS_RENDER_GRAPH : 0u);
    full.targetKind = static_cast<std::uint32_t>(draw->target.kind);
    full.slotBlend = static_cast<std::uint32_t>(draw->target.blend);
    full.sortGroup = draw->target.group;
    full.globalOrder = draw->target.globalOrder;
    full.order = draw->target.order;
    full.boundsMode = static_cast<std::uint32_t>(draw->bounds.mode);
    full.boundsPadding = draw->bounds.padding;
    for (auto lane = 0u; lane < 3; ++lane)
    {
        full.boundsCenter[lane] = draw->bounds.center[lane];
        full.boundsExtent[lane] = draw->bounds.extent[lane];
    }
    if (draw->spriteAnimation)
    {
        full.spriteAnimationVersion = draw->spriteAnimation->version;
        full.spriteAnimationPartCount = draw->spriteAnimation->partCount;
    }
    for (auto slot = 0u; slot < 6; ++slot) full.renderSlots[slot] = draw->renderSlots[slot];
    full.drawScale = draw->drawScale;
    full.textSize = draw->textSize;
    full.metaballIsoLevel = static_cast<float>(draw->metaball.isoLevel);
    full.metaballVoxelSize = static_cast<float>(draw->metaball.voxelSize);
    full.metaballMaxGridResolution = draw->metaball.maxGridResolution;
    full.sortMode = static_cast<std::uint32_t>(draw->sortMode);
    full.sortMethod = static_cast<std::uint32_t>(draw->sortMethod);
    full.sortResolution = draw->sortResolution;
    full.viewDependent = draw->viewDependent; // #285
    full.decalMaxAngle = draw->decal.maxAngle;
    full.softDistance = draw->soft.distance;
    full.cameraFadeStart = draw->soft.fadeStart;
    full.cameraFadeLength = draw->soft.fadeLength;
    if (draw->drawMatrix)
        for (auto row = 0u; row < 4; ++row) std::memcpy(full.drawMatrixRows[row], (*draw->drawMatrix)[row].data(), 16);
    if (draw->proceduralTexture) std::memcpy(full.proceduralTexture, draw->proceduralTexture->data(), 16);
    if (draw->proceduralMaterial) std::memcpy(full.proceduralMaterial, draw->proceduralMaterial->data(), 16);
    if (draw->proceduralModel) std::memcpy(full.proceduralModel, draw->proceduralModel->data(), 16);
    if (draw->project) std::memcpy(full.rendererType, draw->project->typeId.data(), 16);
    full.lightType = static_cast<std::uint32_t>(draw->light.type);
    if (draw->kind == Kind::Light) full.maxLights = draw->light.maximum;
    return copyOut(full, info);
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_string(LiberaRenderDescriptionHandle description,
    uint32_t index, uint32_t which, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    const auto* draw = find(description, index);
    if (!draw) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    static const std::string empty;
    const auto& text = which == LIBERA_DRAW_STRING_MATERIAL ? draw->material
        : which == LIBERA_DRAW_STRING_TARGET_SLOT ? draw->target.slot
        : which == LIBERA_DRAW_STRING_TEXT ? draw->text
        : which == LIBERA_DRAW_STRING_MODEL_ASSET && draw->model ? draw->model->assetPath
        : which == LIBERA_DRAW_STRING_GPU_RENDER_FALLBACK ? draw->gpuRenderFallback
        : which == LIBERA_DRAW_STRING_BOUNDS_FALLBACK && draw->gpuRenderGraph ? draw->gpuRenderGraph->boundsFallback
        : which == LIBERA_DRAW_STRING_UNMERGED ? draw->unmerged
        : which == LIBERA_DRAW_STRING_RENDERER && draw->project ? draw->project->name : empty;
    if (which > LIBERA_DRAW_STRING_RENDERER) return LIBERA_INVALID_ARGUMENT;
    return copyText(text, destination, capacity, outByteCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_render_graph(LiberaRenderDescriptionHandle description,
    uint32_t index, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    const auto* draw = find(description, index);
    if (!draw) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    return copyBytes(draw->renderGraphBytes.data(), draw->renderGraphBytes.size(), 1, destination, capacity, outByteCount);
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_list_count(
    LiberaRenderDescriptionHandle description, uint32_t index, uint32_t list, uint32_t* outCount)
{
    const auto* draw = find(description, index);
    if (!draw || !outCount) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    auto count = std::size_t{};
    if (const auto* items = inputs(*draw, list)) count = items->size();
    else if (const auto* slots = materials(*draw, list)) count = slots->size();
    else if (const auto* maps = textures(*draw, list)) count = maps->size();
    else if (list == LIBERA_DRAW_LIST_SPRITE_ANIMATION) count = draw->spriteAnimation ? draw->spriteAnimation->values.size() : 0;
    else if (list == LIBERA_DRAW_LIST_MATERIAL_CUSTOM_SLOTS) count = draw->materialCustomSlots.size();
    else if (list == LIBERA_DRAW_LIST_RIBBON_POINTS) count = draw->ribbon ? draw->ribbon->points.size() : 0;
    else if (list == LIBERA_DRAW_LIST_RIBBON_PROGRAM) count = draw->ribbon ? draw->ribbon->program.size() : 0;
    else if (list == LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET)
        count = draw->gpuRenderGraph && draw->gpuRenderGraph->program ? draw->gpuRenderGraph->program->packet.size() : 0;
    else if (list == LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS) count = draw->gpuRenderGraph ? draw->gpuRenderGraph->inputs.size() : 0;
    else if (list == LIBERA_DRAW_LIST_MATERIAL_PARAMETERS) count = draw->materialParameters.blocks.size();
    else if (list == LIBERA_DRAW_LIST_RENDERER_VALUES) count = draw->project ? draw->project->values.size() : 0;
    else if (list > LIBERA_DRAW_LIST_RENDERER_VALUES) return LIBERA_INVALID_ARGUMENT;
    *outCount = static_cast<std::uint32_t>(count);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_material_parameter_constants(const LiberaMaterialParameterPass* pass,
    const LiberaMaterialParameterBlock* blocks, uint32_t blockCount, LiberaMaterialParameterConstants* constants)
{
    static_assert(sizeof(LiberaMaterialParameterConstants) == sizeof(liberafx::draw::MaterialParameterConstants));
    static_assert(LIBERA_MATERIAL_PARAMETER_MAX_BLOCKS == liberafx::draw::kLbMaxMaterialParameterBlocks);
    if (!pass || pass->structSize < sizeof(LiberaMaterialParameterPass) || !constants || blockCount > LIBERA_MATERIAL_PARAMETER_MAX_BLOCKS ||
        (blockCount != 0 && !blocks)) return LIBERA_INVALID_ARGUMENT;
    auto copies = std::array<liberafx::draw::MaterialParameterBlock, liberafx::draw::kLbMaxMaterialParameterBlocks>{};
    auto from = liberafx::draw::MaterialParameterPass{};
    for (auto index = 0u; index < blockCount; ++index)
    {
        if (blocks[index].channel != blocks[0].channel + index * 4) return LIBERA_INVALID_ARGUMENT;
        copies[index].offset = blocks[index].offset;
        std::copy_n(blocks[index].value, 4, copies[index].value);
        if (blocks[index].use == LIBERA_MATERIAL_PARAMETER_ANIMATION) from.animation = static_cast<std::int32_t>(index);
    }
    from.blocks = copies.data();
    from.blockCount = blockCount;
    from.firstChannel = blockCount != 0 ? blocks[0].channel : 0;
    from.colorOffset = pass->colorOffset;
    from.capacity = pass->particles;
    from.outputStride = pass->outputStride;
    from.parts = pass->parts;
    from.partMajor = pass->partMajor != 0;
    from.ordered = pass->ordered != 0;
    from.effectToHost = pass->effectToHost;
    from.effectToHostStride = 3;
    auto made = liberafx::draw::MaterialParameterConstants{};
    if (!liberafx::draw::materialParameterConstants(from, made)) return LIBERA_INVALID_ARGUMENT;
    std::memcpy(constants, &made, sizeof(made));
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_input(LiberaRenderDescriptionHandle description,
    uint32_t index, uint32_t list, uint32_t item, LiberaDrawInput* input)
{
    const auto* draw = find(description, index);
    const auto* items = draw ? inputs(*draw, list) : nullptr;
    if (!items || item >= items->size()) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    const auto& value = (*items)[item];
    auto full = LiberaDrawInput{};
    full.structSize = sizeof(full);
    full.width = value.width;
    full.sourceComponent = value.sourceComponent;
    full.hasSource = value.source ? 1u : 0u;
    if (value.source) std::memcpy(full.source, value.source->data(), 16);
    for (auto lane = 0u; lane < 4; ++lane) full.defaults[lane] = value.defaults[lane];
    full.parameterIndex = -1;
    if (value.parameter)
    {
        full.hasParameter = 1;
        full.parameterVector = value.parameter->vector ? 1u : 0u;
        full.parameterSlot = value.parameter->slot;
        full.parameterAssociation = value.parameter->association;
        full.parameterIndex = value.parameter->index;
    }
    return copyOut(full, input);
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_resource(LiberaRenderDescriptionHandle description,
    uint32_t index, uint32_t list, uint32_t item, LiberaDrawResource* resource)
{
    const auto* draw = find(description, index);
    if (!draw) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    auto full = LiberaDrawResource{};
    full.structSize = sizeof(full);
    full.index = -1;
    if (const auto* slots = materials(*draw, list))
    {
        if (item >= slots->size()) return LIBERA_INVALID_ARGUMENT;
        full.slot = (*slots)[item].slot;
    }
    else if (const auto* maps = textures(*draw, list))
    {
        if (item >= maps->size()) return LIBERA_INVALID_ARGUMENT;
        full.slot = (*maps)[item].slot;
        full.association = (*maps)[item].association;
        full.index = (*maps)[item].index;
    }
    else return LIBERA_INVALID_ARGUMENT;
    return copyOut(full, resource);
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_list_string(LiberaRenderDescriptionHandle description,
    uint32_t index, uint32_t list, uint32_t item, uint32_t part, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount)
{
    const auto* draw = find(description, index);
    if (!draw) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    if (const auto* items = inputs(*draw, list))
    {
        if (item >= items->size() || part > 1) return LIBERA_INVALID_ARGUMENT;
        const auto& value = (*items)[item];
        static const std::string empty;
        return copyText(part == 0 ? value.id : value.parameter ? value.parameter->name : empty, destination, capacity,
            outByteCount);
    }
    if (const auto* slots = materials(*draw, list))
    {
        if (item >= slots->size() || part != 0) return LIBERA_INVALID_ARGUMENT;
        return copyText((*slots)[item].path, destination, capacity, outByteCount);
    }
    if (const auto* maps = textures(*draw, list))
    {
        if (item >= maps->size() || part > 1) return LIBERA_INVALID_ARGUMENT;
        return copyText(part == 0 ? (*maps)[item].name : (*maps)[item].path, destination, capacity, outByteCount);
    }
    if (list == LIBERA_DRAW_LIST_MATERIAL_PARAMETERS && item < draw->materialParameters.names.size() && part == 0)
        return copyText(draw->materialParameters.names[item], destination, capacity, outByteCount);
    if (list == LIBERA_DRAW_LIST_RENDERER_VALUES && draw->project && item < draw->project->values.size() && part <= 1)
        return copyText(part == 0 ? draw->project->values[item].id : draw->project->values[item].text, destination, capacity,
            outByteCount);
    return LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_values(LiberaRenderDescriptionHandle description,
    uint32_t index, uint32_t list, void* destination, uint64_t capacity, uint64_t* outCount)
{
    const auto* draw = find(description, index);
    if (!draw) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    switch (list)
    {
    case LIBERA_DRAW_LIST_SPRITE_ANIMATION:
    {
        static const std::vector<double> none;
        const auto& values = draw->spriteAnimation ? draw->spriteAnimation->values : none;
        return copyBytes(values.data(), values.size(), sizeof(double), destination, capacity, outCount);
    }
    case LIBERA_DRAW_LIST_MATERIAL_CUSTOM_SLOTS:
        return copyBytes(draw->materialCustomSlots.data(), draw->materialCustomSlots.size(), sizeof(std::int32_t),
            destination, capacity, outCount);
    case LIBERA_DRAW_LIST_RIBBON_POINTS:
        if (!draw->ribbon) return copyBytes(nullptr, 0, 1, destination, capacity, outCount);
        return copyBytes(draw->ribbon->points.data(), draw->ribbon->points.size(), sizeof(LiberaRibbonPoint),
            destination, capacity, outCount);
    case LIBERA_DRAW_LIST_RIBBON_PROGRAM:
        if (!draw->ribbon) return copyBytes(nullptr, 0, 1, destination, capacity, outCount);
        return copyBytes(draw->ribbon->program.data(), draw->ribbon->program.size(), 1, destination, capacity, outCount);
    case LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET:
        if (!draw->gpuRenderGraph || !draw->gpuRenderGraph->program) return copyBytes(nullptr, 0, 1, destination, capacity, outCount);
        return copyBytes(draw->gpuRenderGraph->program->packet.data(), draw->gpuRenderGraph->program->packet.size(), 1,
            destination, capacity, outCount);
    case LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS:
    {
        // LiberaCpuSpriteGpuInput rows (liberafx/Renderer.h): source, index, offset, width.
        auto rows = std::vector<std::uint32_t>{};
        if (draw->gpuRenderGraph)
            for (const auto& input : draw->gpuRenderGraph->inputs)
                rows.insert(rows.end(), {static_cast<std::uint32_t>(input.source), input.index, input.offset, input.width});
        return copyBytes(rows.data(), rows.size() / 4, 4 * sizeof(std::uint32_t), destination, capacity, outCount);
    }
    case LIBERA_DRAW_LIST_MATERIAL_PARAMETERS: return liberafx::draw::detail::copyMaterialParameterBlocks(draw->materialParameters, destination, capacity, outCount);
    case LIBERA_DRAW_LIST_RENDERER_VALUES:
    {
        auto rows = std::vector<LiberaRendererValue>{};
        if (draw->project)
            for (const auto& value : draw->project->values)
                rows.push_back({static_cast<std::uint32_t>(value.type), value.width,
                    {value.value[0], value.value[1], value.value[2], value.value[3]}});
        return copyBytes(rows.data(), rows.size(), sizeof(LiberaRendererValue), destination, capacity, outCount);
    }
    default:
        return LIBERA_INVALID_ARGUMENT;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_ribbon(
    LiberaRenderDescriptionHandle description, uint32_t index, LiberaDrawRibbon* ribbon)
{
    const auto* draw = find(description, index);
    if (!draw || !draw->ribbon) return description ? LIBERA_INVALID_ARGUMENT : LIBERA_INVALID_HANDLE;
    const auto& definition = *draw->ribbon;
    auto full = LiberaDrawRibbon{};
    full.structSize = sizeof(full);
    full.history = definition.history ? 1u : 0u;
    full.particles = definition.particles ? 1u : 0u;
    full.crossRibbon = definition.crossRibbon ? 1u : 0u;
    full.loop = definition.loop ? 1u : 0u;
    full.capacity = definition.capacity;
    full.hasSourceDrawRows = definition.hasSourceDrawRows ? 1u : 0u;
    full.field = definition.field;
    full.maxAge = definition.maxAge;
    std::memcpy(full.source, definition.source.data(), 16);
    for (auto row = 0u; row < 4; ++row) std::memcpy(full.sourceDrawRows[row], definition.sourceDrawRows[row].data(), 16);
    full.options = definition.options;
    full.topology = definition.topologyDesc();
    return copyOut(full, ribbon);
}
#endif

// #146/#185 quality and LOD of draws (liberafx/engine/Renderer/LbDrawLevels.h).
LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_bands(LiberaRenderDescriptionHandle description,
    uint32_t tier, double* destination, uint64_t capacity, uint64_t* outCount, double* outHysteresis)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (tier >= liberafx::levels::kLbQualityTierCount || (!destination && capacity != 0)) return LIBERA_INVALID_ARGUMENT;
    const auto& levels = description->description.levels;
    const auto& bands = levels.bands[tier];
    if (outCount) *outCount = bands.size();
    if (outHysteresis) *outHysteresis = levels.hysteresis;
    if (capacity == 0 && !destination) return LIBERA_OK;
    if (capacity < bands.size()) return LIBERA_INSUFFICIENT_WORK;
    std::copy(bands.begin(), bands.end(), destination);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_level(LiberaRenderDescriptionHandle description,
    int32_t entry, uint32_t tier, int32_t band, uint8_t* outEnabled, uint8_t* outLimited)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (tier >= liberafx::levels::kLbQualityTierCount) return LIBERA_INVALID_ARGUMENT;
    const auto& levels = description->description.levels;
    if (outEnabled) *outEnabled = liberafx::levels::enabled(levels, entry, tier, band) ? 1 : 0;
    if (outLimited) *outLimited = liberafx::levels::limited(levels, entry, tier) ? 1 : 0;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_level_off_at(LiberaRenderDescriptionHandle description,
    int32_t entry, uint32_t* outFeatureLevels)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (!outFeatureLevels) return LIBERA_INVALID_ARGUMENT;
    const auto& entries = description->description.levels.entries;
    *outFeatureLevels = entry >= 0 && static_cast<std::size_t>(entry) < entries.size() ? entries[static_cast<std::size_t>(entry)].offAt : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_level_count(LiberaRenderDescriptionHandle description,
    uint32_t* outCount)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = static_cast<uint32_t>(description->description.levels.entries.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_default_tier(LiberaRenderDescriptionHandle description,
    uint32_t* outTier)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (!outTier) return LIBERA_INVALID_ARGUMENT;
    *outTier = description->description.levels.defaultTier;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_draw_levels_entry(LiberaRenderDescriptionHandle description,
    uint32_t index, int32_t* outEntry)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (!outEntry || index >= description->description.draws.size()) return LIBERA_INVALID_ARGUMENT;
    *outEntry = description->description.draws[index].target.levels;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_lod_transition(LiberaRenderDescriptionHandle description,
    double* outSeconds)
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (!outSeconds) return LIBERA_INVALID_ARGUMENT;
    *outSeconds = description->description.levels.transition;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_view_step(const double* bands, uint32_t count, double distance,
    double hysteresis, double deltaSeconds, double window, LiberaLodViewState* state, int32_t* outBand)
{
    if (!state || (!bands && count != 0) || count > liberafx::levels::kLbMaxLodBands) return LIBERA_INVALID_ARGUMENT;
    auto view = liberafx::levels::LodViewState{state->band, state->fromBand, state->elapsed};
    const auto band = liberafx::levels::stepView(view, bands, count, distance, hysteresis, deltaSeconds, window);
    state->band = view.band;
    state->fromBand = view.fromBand;
    state->elapsed = view.elapsed;
    if (outBand) *outBand = band;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_description_level_transition(LiberaRenderDescriptionHandle description,
    int32_t entry, uint32_t tier, const LiberaLodViewState* state, double window, uint8_t* outDrawn, double outFade[4])
{
    if (!description) return LIBERA_INVALID_HANDLE;
    if (!state || tier >= liberafx::levels::kLbQualityTierCount) return LIBERA_INVALID_ARGUMENT;
    const auto result = liberafx::levels::transition(description->description.levels, entry, tier,
        liberafx::levels::LodViewState{state->band, state->fromBand, state->elapsed}, window);
    if (outDrawn) *outDrawn = result.drawn ? 1 : 0;
    if (outFade)
    {
        outFade[0] = result.fade;
        outFade[1] = result.progress;
        outFade[2] = result.direction;
        outFade[3] = 0;
    }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_band_for(const double* bands, uint32_t count, double distance,
    int32_t previous, double hysteresis, int32_t* outBand)
{
    if (!outBand || (!bands && count != 0) || count > liberafx::levels::kLbMaxLodBands) return LIBERA_INVALID_ARGUMENT;
    *outBand = liberafx::levels::bandFor(bands, count, distance, previous, hysteresis);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_lod_fade_group(const double* fades, uint32_t count, uint32_t* outVariants,
    double* outValues, uint32_t* outCount)
{
    static_assert(LIBERA_LOD_MAX_FADE_VARIANTS == liberafx::levels::kLbMaxLodFadeVariants);
    if (!outCount || (count != 0 && (!fades || !outVariants)) || !outValues) return LIBERA_INVALID_ARGUMENT;
    auto variants = liberafx::levels::LodFadeVariants{};
    for (auto view = 0u; view < count; ++view) outVariants[view] = variants.add(view, fades + view * 3);
    for (auto variant = 0u; variant < variants.count(); ++variant)
    {
        double value[4];
        variants.value(variant, value);
        for (auto lane = 0; lane < 3; ++lane) outValues[variant * 3 + lane] = value[lane];
    }
    *outCount = variants.count();
    return LIBERA_OK;
}
