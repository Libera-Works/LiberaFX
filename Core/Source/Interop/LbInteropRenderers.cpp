// #302 a project's own renderer through the C ABI (liberafx/renderer/Project.h): frames and the registry of an own engine.
#include "LbInteropInternal.h"
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRendererFrame.h"

#include <algorithm>
#include <deque>
#include <string>
#include <string_view>

struct LiberaRendererFrame final {
    std::thread::id owner = std::this_thread::get_id();
    std::unique_ptr<liberafx::draw::RendererFrame> frame;
};

using namespace liberafx::interop_detail;

namespace interop_renderers_detail {
using liberafx::RenderGraphSpace;
static_assert(LIBERA_RENDERER_SPACE_POSITION == static_cast<int>(RenderGraphSpace::Position) &&
    LIBERA_RENDERER_SPACE_DIRECTION == static_cast<int>(RenderGraphSpace::Direction) &&
    LIBERA_RENDERER_SPACE_VECTOR == static_cast<int>(RenderGraphSpace::Vector) &&
    LIBERA_RENDERER_SPACE_LENGTH == static_cast<int>(RenderGraphSpace::Length), "C renderer spaces follow Core's");

// Never moved or freed: found descriptors point at the names.
struct Record final {
    std::string name;
    LiberaRendererDescriptor descriptor{};
};
std::mutex rendererMutex;
std::deque<Record> records;

auto findRecord(std::string_view name) -> const Record*
{
    for (const auto& record : records)
        if (record.name == name) return &record;
    return nullptr;
}

template <class Function>
auto guardedRenderer(Function function) noexcept -> LiberaResult
{
    try {
        return function();
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

void describe(const liberafx::draw::RendererFrame& frame, LiberaRendererFrameInfo& info)
{
    auto full = LiberaRendererFrameInfo{};
    full.structSize = std::min<std::uint32_t>(info.structSize, sizeof(full));
    full.count = static_cast<std::uint32_t>(frame.count());
    full.columnCount = static_cast<std::uint32_t>(frame.columnCount());
    full.flags = (frame.hasCamera() ? LIBERA_RENDERER_FRAME_HAS_CAMERA : 0u) |
        (frame.hasBounds() ? LIBERA_RENDERER_FRAME_HAS_BOUNDS : 0u);
    std::copy(frame.origin().begin(), frame.origin().end(), full.origin);
    std::copy(frame.drawMatrix().begin(), frame.drawMatrix().end(), full.drawMatrix);
    if (frame.hasCamera())
    {
        std::copy(frame.camera().begin(), frame.camera().end(), full.camera);
        std::copy(frame.projection().begin(), frame.projection().end(), full.projection);
    }
    if (frame.hasBounds())
    {
        std::copy(frame.boundsMin().begin(), frame.boundsMin().end(), full.boundsMin);
        std::copy(frame.boundsMax().begin(), frame.boundsMax().end(), full.boundsMax);
    }
    full.ids = frame.ids();
    full.ages = frame.ages();
    full.lives = frame.lives();
    std::memcpy(&info, &full, full.structSize);
}
} // namespace interop_renderers_detail
using namespace interop_renderers_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_renderer_frame_create(LiberaRenderDescriptionHandle description, uint32_t draw,
    LiberaRendererFrameHandle* outFrame)
{
    if (!outFrame) return LIBERA_INVALID_ARGUMENT;
    *outFrame = nullptr;
    if (!description) return LIBERA_INVALID_HANDLE;
    if (draw >= description->description.draws.size()) return LIBERA_INVALID_ARGUMENT;
    return guardedRenderer([&]() -> LiberaResult {
        auto made = std::make_unique<LiberaRendererFrame>();
        const auto result = liberafx::draw::RendererFrame::create(description->description.draws[draw], made->frame);
        if (result == liberafx::Result::Ok) *outFrame = made.release();
        return toLiberaResult(result);
    });
}

void LIBERA_INTEROP_CALL libera_renderer_frame_destroy(LiberaRendererFrameHandle frame) { delete frame; }

LiberaResult LIBERA_INTEROP_CALL libera_renderer_frame_update(LiberaRendererFrameHandle frame, LiberaSpawnableHostHandle host,
    const LiberaAdapterScope* scope, const LiberaRendererView* view, LiberaRendererFrameInfo* info)
{
    if (!frame) return LIBERA_INVALID_HANDLE;
    if (frame->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (!info || info->structSize < 8) return LIBERA_INVALID_ARGUMENT;
    frame->frame->clear();
    const auto finish = [&](LiberaResult result) {
        describe(*frame->frame, *info);
        return result;
    };
    auto from = liberafx::SpawnableScope{};
    if (scope && (scope->reserved || !readSpawnableScope(scope->kind, scope->container, scope->instance, from)))
        return finish(LIBERA_INVALID_ARGUMENT);
    auto seen = liberafx::draw::RendererFrameView{};
    if (view)
    {
        if (view->structSize < sizeof(LiberaRendererView) || view->reserved) return finish(LIBERA_INVALID_ARGUMENT);
        seen = {view->camera, view->projection, view->owner};
    }
    return finish(guardedSpawnable(host, [&]() -> LiberaResult {
        return toLiberaResult(frame->frame->update(*findSpawnableHost(host), from, seen));
    }));
}

LiberaResult LIBERA_INTEROP_CALL libera_renderer_frame_column(LiberaRendererFrameHandle frame, uint32_t index,
    LiberaRendererColumn* column)
{
    if (!frame) return LIBERA_INVALID_HANDLE;
    if (frame->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    const auto* output = frame->frame->columnInfo(index);
    if (!output || !column || column->structSize < sizeof(LiberaRendererColumn)) return LIBERA_INVALID_ARGUMENT;
    *column = {sizeof(LiberaRendererColumn), output->width, static_cast<std::uint32_t>(output->space), 0, output->id,
        frame->frame->columnValues(index)};
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_renderers_register(const LiberaRendererDescriptor* descriptors, uint32_t count)
{
    if (!descriptors || !count) return LIBERA_INVALID_ARGUMENT;
    return guardedRenderer([&]() -> LiberaResult {
        constexpr std::uint8_t none[16]{};
        auto lock = std::lock_guard<std::mutex>(rendererMutex);
        for (auto index = 0u; index < count; ++index)
        {
            const auto& item = descriptors[index];
            if (item.structSize < sizeof(item) || item.reserved || !item.function || !item.name ||
                !liberafx::draw::validRendererName(item.name) || std::memcmp(item.typeId, none, 16) == 0)
                return LIBERA_INVALID_ARGUMENT;
            if (findRecord(item.name)) return LIBERA_BUSY;
            for (auto other = 0u; other < index; ++other)
                if (std::string_view(descriptors[other].name) == item.name) return LIBERA_BUSY;
        }
        const auto first = records.size();
        try {
            for (auto index = 0u; index < count; ++index)
            {
                auto& record = records.emplace_back();
                record.name = descriptors[index].name;
                record.descriptor = descriptors[index];
                record.descriptor.structSize = sizeof(LiberaRendererDescriptor);
                record.descriptor.name = record.name.c_str();
            }
        } catch (...) {
            while (records.size() > first) records.pop_back();
            throw;
        }
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_renderers_find(const char* name, uint64_t nameLength, const uint8_t typeId[16],
    LiberaRendererDescriptor* found)
{
    if (!name || !typeId || !found || found->structSize < sizeof(LiberaRendererDescriptor) ||
        nameLength > liberafx::draw::kLbMaxRendererNameBytes)
        return LIBERA_INVALID_ARGUMENT;
    *found = {};
    found->structSize = sizeof(LiberaRendererDescriptor);
    return guardedRenderer([&]() -> LiberaResult {
        auto lock = std::lock_guard<std::mutex>(rendererMutex);
        const auto* record = findRecord(std::string_view(name, static_cast<std::size_t>(nameLength)));
        if (!record) return LIBERA_NOT_READY;
        *found = record->descriptor;
        if (std::memcmp(record->descriptor.typeId, typeId, 16) == 0) return LIBERA_OK;
        found->function = nullptr;
        found->context = nullptr;
        return LIBERA_NOT_READY;
    });
}

} // extern "C"
