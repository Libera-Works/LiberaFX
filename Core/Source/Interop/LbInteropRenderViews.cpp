// #139 Render View rules and the World Field consumer matrix through the C ABI (liberafx/Renderer.h).
#include "LbInteropInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRenderViews.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"

#include <string_view>

namespace interop_render_views_detail {

auto text(const char* data, uint64_t length, std::string_view& out) -> bool
{
    if (length && !data) return false;
    if (length > SIZE_MAX) return false;
    out = std::string_view(data ? data : "", static_cast<std::size_t>(length));
    return true;
}

} // namespace interop_render_views_detail
using namespace interop_render_views_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_render_view_valid_name(const char* name, uint64_t length, uint32_t* outValid)
{
    auto value = std::string_view{};
    if (!outValid || !text(name, length, value)) return LIBERA_INVALID_ARGUMENT;
    *outValid = liberafx::render_views::validName(value) ? 1u : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_view_camera_draws(const char* scopeView, uint64_t scopeViewLength,
    const char* cameraViews, uint64_t cameraViewsLength, uint32_t* outDraws)
{
    auto scope = std::string_view{}, camera = std::string_view{};
    if (!outDraws || !text(scopeView, scopeViewLength, scope) || !text(cameraViews, cameraViewsLength, camera))
        return LIBERA_INVALID_ARGUMENT;
    *outDraws = liberafx::render_views::cameraDraws(scope, camera) ? 1u : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_view_camera_names(const char* cameraViews, uint64_t cameraViewsLength,
    uint64_t* names, uint32_t capacity, uint32_t* count)
{
    auto camera = std::string_view{};
    if (!count || (capacity && !names) || !text(cameraViews, cameraViewsLength, camera)) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    return liberafx::interop_detail::guarded([&]() -> LiberaResult
    {
        auto ids = liberafx::render_views::cameraNames(camera);
        if (ids.empty()) ids.push_back(liberafx::NameId{liberafx::render_views::kLbGame});
        *count = static_cast<uint32_t>(ids.size());
        if (ids.size() > capacity) return LIBERA_INSUFFICIENT_WORK;
        for (auto i = std::size_t{}; i < ids.size(); ++i) names[i] = ids[i].value;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_render_view_stereo_centre(const double left[16], const double right[16],
    double out[16])
{
    return liberafx::interop_detail::toLiberaResult(liberafx::render_views::stereoCentre(left, right, out));
}

LiberaResult LIBERA_INTEROP_CALL libera_render_view_same(const double a[16], const double aProjection[4],
    const double b[16], const double bProjection[4], double tolerance, uint32_t* outSame)
{
    if (!a || !aProjection || !b || !bProjection || !outSame) return LIBERA_INVALID_ARGUMENT;
    *outSame = liberafx::render_views::sameView(a, aProjection, b, bProjection, tolerance) ? 1u : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_world_field_set_consumer_matrix(uint32_t* words, uint32_t wordCount,
    const double matrix[16])
{
    return liberafx::world_field_pack::setConsumerMatrix(words, wordCount, matrix) ? LIBERA_OK
                                                                                     : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL libera_world_field_fluid_grids(const uint32_t* words, uint32_t wordCount,
    LiberaWorldFieldFluidGrid* grids, uint32_t capacity, uint32_t* outCount, uint32_t* blockWords)
{
    namespace pack = liberafx::world_field_pack;
    if (!outCount || !blockWords || (capacity != 0 && !grids) || (wordCount != 0 && !words)) return LIBERA_INVALID_ARGUMENT;
    *outCount = pack::fluidGridCount(words, wordCount);
    *blockWords = static_cast<uint32_t>(pack::blockWords(words, wordCount));
    for (auto index = 0u; index < *outCount && index < capacity; ++index)
    {
        auto grid = pack::FluidGridRead{};
        if (!pack::fluidGrid(words, wordCount, index, grid)) return LIBERA_INVALID_ARGUMENT;
        grids[index] = {grid.grid, grid.header, grid.cells, grid.cellCount, grid.otherEffect ? 1u : 0u};
    }
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_world_field_place_fluid_grid(uint32_t* words, uint32_t wordCount, uint32_t index,
    const double domainToEffect[16], const double boxMin[3], const double boxSize[3], const uint32_t dims[3])
{
    return liberafx::world_field_pack::placeFluidGrid(words, wordCount, index, domainToEffect, boxMin, boxSize, dims)
        ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

} // extern "C"
