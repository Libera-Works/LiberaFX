// #574 step 8: liberafx/renderer/DrawBatches.h over liberafx/engine/Renderer/LbDrawBatches.h.
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbDrawBatches.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <new>
#include <vector>

static_assert(sizeof(LiberaDrawBatchMember) == 264 && offsetof(LiberaDrawBatchMember, unitsPerMetre) == 136, "LiberaDrawBatchMember is ABI");
static_assert(LIBERA_DRAW_BATCHES_MAXIMUM_MEMBERS == liberafx::draw_batches::kLbMaxMembers);
static_assert(sizeof(LiberaDrawBatchInput) == 32, "LiberaDrawBatchInput is ABI");
static_assert(sizeof(LiberaDrawBatch) == 96, "LiberaDrawBatch is ABI");
static_assert(sizeof(LiberaDrawBatchOutput) == (sizeof(void*) == 8 ? 72 : 48), "LiberaDrawBatchOutput is ABI");

struct LiberaDrawBatchesState final
{
    liberafx::draw_batches::DrawBatches state;
    std::vector<liberafx::draw_batches::Member> members;
    std::vector<LiberaDrawBatch> batches;
};

namespace interop_draw_batches_detail {

auto read(const LiberaDrawBatchInput* input, std::vector<liberafx::draw_batches::Member>& out) -> bool
{
    if (!input || input->structSize < sizeof(LiberaDrawBatchInput) || input->memberSize < sizeof(LiberaDrawBatchMember) ||
        input->memberSize % 8 != 0 ||
        input->memberCount > LIBERA_DRAW_BATCHES_MAXIMUM_MEMBERS || (input->flags & ~static_cast<uint32_t>(LIBERA_DRAW_BATCHES_LONE_DRAWS_ITSELF)) || (input->memberCount && !input->members))
        return false;
    out.resize(input->memberCount);
    for (auto index = std::size_t{}; index < out.size(); ++index)
    {
        const auto& from = *reinterpret_cast<const LiberaDrawBatchMember*>(
            reinterpret_cast<const std::byte*>(input->members) + index * input->memberSize);
        auto& to = out[index];
        to.draw = from.draw, to.serial = from.serial, to.chain = from.chain, to.material = from.material;
        to.view = from.view, to.shape = from.shape, to.owner = from.owner;
        to.order = from.order, to.group = from.group, to.priority = from.priority, to.variant = from.variant;
        to.drew = (from.flags & LIBERA_DRAW_BATCH_MEMBER_DREW) != 0;
        to.boxed = (from.flags & LIBERA_DRAW_BATCH_MEMBER_BOXED) != 0;
        std::copy_n(from.basis, 9, to.basis);
        std::copy_n(from.projection, 4, to.projection);
        to.unitsPerMetre = from.unitsPerMetre;
        std::copy_n(from.origin, 3, to.origin);
        std::copy_n(from.anchor, 3, to.anchor);
        std::copy_n(from.camera, 3, to.camera);
        std::copy_n(from.boxMin, 3, to.boxMin);
        std::copy_n(from.boxMax, 3, to.boxMax);
    }
    return true;
}

} // namespace interop_draw_batches_detail
using namespace interop_draw_batches_detail;

LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_create(LiberaDrawBatchesHandle* outBatches)
{
    if (!outBatches) return LIBERA_INVALID_ARGUMENT;
    *outBatches = nullptr;
    try { *outBatches = new LiberaDrawBatchesState{}; }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

void LIBERA_INTEROP_CALL libera_draw_batches_destroy(LiberaDrawBatchesHandle batches) { delete batches; }

LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_need_material(LiberaDrawBatchesHandle batches, const LiberaDrawBatchInput* input,
    uint8_t* needed, uint32_t* outCount)
{
    if (!batches) return LIBERA_INVALID_HANDLE;
    try
    {
        if (!read(input, batches->members) || (input->memberCount && !needed)) return LIBERA_INVALID_ARGUMENT;
        const auto count = batches->state.needsMaterial(batches->members.data(), batches->members.size(), needed);
        if (outCount) *outCount = static_cast<uint32_t>(count);
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_joins_at_once(LiberaDrawBatchesHandle batches, uint64_t chain, uint8_t* outJoins)
{
    if (!batches) return LIBERA_INVALID_HANDLE;
    if (!outJoins) return LIBERA_INVALID_ARGUMENT;
    try { *outJoins = batches->state.joinsAtOnce(chain) ? 1 : 0; }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_group(LiberaDrawBatchesHandle batches, const LiberaDrawBatchInput* input,
    LiberaDrawBatchOutput* output)
{
    if (!batches) return LIBERA_INVALID_HANDLE;
    if (!output || output->structSize < sizeof(LiberaDrawBatchOutput)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        if (!read(input, batches->members)) return LIBERA_INVALID_ARGUMENT;
        auto options = liberafx::draw_batches::Options{};
        options.loneDrawsItself = (input->flags & LIBERA_DRAW_BATCHES_LONE_DRAWS_ITSELF) != 0;
        const auto& state = batches->state;
        if (!batches->state.group(batches->members.data(), batches->members.size(), options)) return LIBERA_INVALID_ARGUMENT;
        batches->batches.clear();
        for (const auto& from : state.batches())
        {
            auto to = LiberaDrawBatch{};
            to.id = from.id, to.first = from.first, to.count = from.count;
            to.flags = (from.changed ? LIBERA_DRAW_BATCH_CHANGED : 0) | (from.boxed ? LIBERA_DRAW_BATCH_BOXED : 0);
            std::copy_n(from.anchor, 3, to.anchor);
            std::copy_n(from.boxMin, 3, to.boxMin);
            std::copy_n(from.boxMax, 3, to.boxMax);
            batches->batches.push_back(to);
        }
        output->batchSize = sizeof(LiberaDrawBatch);
        output->batches = batches->batches.data();
        output->order = state.order().data();
        output->offsets = state.offsets().data();
        output->lone = state.lone().data();
        output->released = state.released().data();
        output->hidden = state.hidden().data();
        output->batchCount = static_cast<uint32_t>(batches->batches.size());
        output->orderCount = static_cast<uint32_t>(state.order().size());
        output->releasedCount = static_cast<uint32_t>(state.released().size());
        output->hiddenCount = static_cast<uint32_t>(state.hidden().size());
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_failed(LiberaDrawBatchesHandle batches, uint64_t id)
{
    if (!batches) return LIBERA_INVALID_HANDLE;
    batches->state.failed(id);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_batches_clear(LiberaDrawBatchesHandle batches)
{
    if (!batches) return LIBERA_INVALID_HANDLE;
    batches->state.clear();
    return LIBERA_OK;
}
