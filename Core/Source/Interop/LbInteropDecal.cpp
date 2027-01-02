// #574 the boxes of a Decal Renderer through the C ABI (liberafx/renderer/Decal.h).
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbDecalBox.h"

#include <algorithm>

namespace {

namespace decal = liberafx::decal;

template <class Real>
auto boxes(const Real* values, const LiberaDecalRows& rows, LiberaDecalBox* out) noexcept -> uint32_t
{
    auto count = 0u;
    for (auto row = 0u; row < rows.count; ++row)
    {
        auto made = decal::Box{};
        if (!decal::box(values + std::size_t{row} * rows.stride, rows.slots, made, rows.plain != 0)) continue;
        auto& to = out[count++];
        std::copy(made.rows.begin(), made.rows.end(), to.box);
        std::copy(made.color.begin(), made.color.end(), to.color);
        to.row = row;
        to.reserved = 0;
    }
    return count;
}

} // namespace

LiberaResult LIBERA_INTEROP_CALL libera_decal_boxes(const LiberaDecalRows* rows, LiberaDecalBox* outBoxes, uint32_t* outCount)
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = 0;
    if (!rows || rows->structSize < sizeof(LiberaDecalRows)) return LIBERA_INVALID_ARGUMENT;
    if (rows->count == 0) return LIBERA_OK;
    if (!outBoxes || !rows->rows64 == !rows->rows32) return LIBERA_INVALID_ARGUMENT;
    for (auto slot = 0u; slot < decal::SlotCount; ++slot)
    {
        const auto width = slot == decal::Colour ? 4u : 3u;
        if (rows->slots[slot] < 0 || rows->stride < width || static_cast<uint32_t>(rows->slots[slot]) > rows->stride - width) return LIBERA_INVALID_ARGUMENT;
    }
    *outCount = rows->rows64 ? boxes(rows->rows64, *rows, outBoxes) : boxes(rows->rows32, *rows, outBoxes);
    return LIBERA_OK;
}

int32_t LIBERA_INTEROP_CALL libera_decal_sort_order(int32_t globalOrder, uint32_t order)
{
    return decal::sortOrder(globalOrder, order);
}
