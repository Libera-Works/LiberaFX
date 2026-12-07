#include "../LbInteropInternal.h"
#include "liberafx/LbRenderGraph.h"

#include <cstring>
#include <memory>
#include <new>

// The Render Graph through the C ABI (engines bound by P/Invoke, such as Unity). A handle is
// owned by its caller and used from one thread at a time, like RenderGraphEvaluator.
struct LibraRenderGraphObject final {
    std::shared_ptr<const liberafx::RenderGraphProgram> program;
    std::unique_ptr<liberafx::RenderGraphEvaluator> evaluator;
};

using namespace liberafx::interop_detail;

LibraResult LIBRA_INTEROP_CALL libra_render_graph_create(const uint8_t* bytes, uint64_t size, LibraRenderGraphHandle* out)
{
    if (!out) return LIBRA_INVALID_ARGUMENT;
    *out = nullptr;
    if (!bytes || size == 0 || size > 16u * 1024u * 1024u) return LIBRA_INVALID_ARGUMENT;
    try {
        auto graph = std::make_unique<LibraRenderGraphObject>();
        auto status = liberafx::RenderGraphProgram::load(bytes, static_cast<std::size_t>(size), graph->program);
        if (status == liberafx::Result::Ok) status = liberafx::RenderGraphEvaluator::create(graph->program, graph->evaluator);
        if (status != liberafx::Result::Ok) return toLibraResult(status);
        *out = graph.release();
        return LIBRA_OK;
    } catch (const std::bad_alloc&) {
        return LIBRA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBRA_INTERNAL_ERROR;
    }
}

LibraResult LIBRA_INTEROP_CALL libra_render_graph_destroy(LibraRenderGraphHandle graph)
{
    delete graph;
    return LIBRA_OK;
}

LibraResult LIBRA_INTEROP_CALL libra_render_graph_info(
    LibraRenderGraphHandle graph, uint32_t* stride, uint32_t* outputCount, uint32_t* customSlotCount)
{
    if (!graph || !stride || !outputCount || !customSlotCount) return LIBRA_INVALID_ARGUMENT;
    *stride = graph->program->stride();
    *outputCount = static_cast<uint32_t>(graph->program->outputCount());
    *customSlotCount = graph->program->customSlotCount();
    return LIBRA_OK;
}

LibraResult LIBRA_INTEROP_CALL libra_render_graph_output(LibraRenderGraphHandle graph, uint32_t index, LibraRenderGraphOutput* out)
{
    if (!graph || !out || index >= graph->program->outputCount()) return LIBRA_INVALID_ARGUMENT;
    const auto& output = *graph->program->output(index);
    std::memset(out, 0, sizeof(*out));
    std::memcpy(out->id, output.id, sizeof(out->id));
    out->id[sizeof(out->id) - 1] = 0;
    out->offset = output.offset;
    out->width = output.width;
    out->space = static_cast<uint32_t>(output.space);
    return LIBRA_OK;
}

LibraResult LIBRA_INTEROP_CALL libra_render_graph_set_view(LibraRenderGraphHandle graph, const double cameraToWorld[16])
{
    if (!graph || !cameraToWorld) return LIBRA_INVALID_ARGUMENT;
    return toLibraResult(graph->evaluator->setView(cameraToWorld));
}

LibraResult LIBRA_INTEROP_CALL libra_render_graph_set_context(LibraRenderGraphHandle graph, const double drawMatrix[16], double drawScale)
{
    if (!graph || !drawMatrix) return LIBRA_INVALID_ARGUMENT;
    return toLibraResult(graph->evaluator->setContext(drawMatrix, drawScale));
}

LibraResult LIBRA_INTEROP_CALL libra_render_graph_evaluate(LibraRenderGraphHandle graph, const LibraRenderParticle* particles,
    uint64_t count, const double* custom, uint64_t customStride, double* out)
{
    if (!graph || (count && (!particles || !out)) || count > 1000000u ||
        customStride < graph->program->customSlotCount() || (customStride && count && !custom)) return LIBRA_INVALID_ARGUMENT;
    static_assert(sizeof(liberafx::RenderParticle) == sizeof(LibraRenderParticle));
    return toLibraResult(graph->evaluator->evaluate(reinterpret_cast<const liberafx::RenderParticle*>(particles),
        static_cast<std::size_t>(count), custom, static_cast<std::size_t>(customStride), out));
}
