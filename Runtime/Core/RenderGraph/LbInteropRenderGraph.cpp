#include "../LbInteropInternal.h"
#include "liberafx/LbParticleSort.h"
#include "liberafx/LbRenderGraph.h"

#include <cstring>
#include <memory>
#include <new>

// The Render Graph through the C ABI (engines bound by P/Invoke, such as Unity). A handle is
// owned by its caller and used from one thread at a time, like RenderGraphEvaluator.
struct LiberaRenderGraphObject final {
    std::shared_ptr<const liberafx::RenderGraphProgram> program;
    std::unique_ptr<liberafx::RenderGraphEvaluator> evaluator;
};

using namespace liberafx::interop_detail;

LiberaResult LIBERA_INTEROP_CALL libera_render_graph_create(const uint8_t* bytes, uint64_t size, LiberaRenderGraphHandle* out)
{
    if (!out) return LIBERA_INVALID_ARGUMENT;
    *out = nullptr;
    if (!bytes || size == 0 || size > 16u * 1024u * 1024u) return LIBERA_INVALID_ARGUMENT;
    try {
        auto graph = std::make_unique<LiberaRenderGraphObject>();
        auto status = liberafx::RenderGraphProgram::load(bytes, static_cast<std::size_t>(size), graph->program);
        if (status == liberafx::Result::Ok) status = liberafx::RenderGraphEvaluator::create(graph->program, graph->evaluator);
        if (status != liberafx::Result::Ok) return toLiberaResult(status);
        *out = graph.release();
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_render_graph_destroy(LiberaRenderGraphHandle graph)
{
    delete graph;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_graph_info(
    LiberaRenderGraphHandle graph, uint32_t* stride, uint32_t* outputCount, uint32_t* customSlotCount)
{
    if (!graph || !stride || !outputCount || !customSlotCount) return LIBERA_INVALID_ARGUMENT;
    *stride = graph->program->stride();
    *outputCount = static_cast<uint32_t>(graph->program->outputCount());
    *customSlotCount = graph->program->customSlotCount();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_graph_output(LiberaRenderGraphHandle graph, uint32_t index, LiberaRenderGraphOutput* out)
{
    if (!graph || !out || index >= graph->program->outputCount()) return LIBERA_INVALID_ARGUMENT;
    const auto& output = *graph->program->output(index);
    std::memset(out, 0, sizeof(*out));
    std::memcpy(out->id, output.id, sizeof(out->id));
    out->id[sizeof(out->id) - 1] = 0;
    out->offset = output.offset;
    out->width = output.width;
    out->space = static_cast<uint32_t>(output.space);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_render_graph_set_view(LiberaRenderGraphHandle graph, const double cameraToWorld[16],
    const double projection[4])
{
    if (!graph || !cameraToWorld || !projection) return LIBERA_INVALID_ARGUMENT;
    return toLiberaResult(graph->evaluator->setView(cameraToWorld, projection));
}

LiberaResult LIBERA_INTEROP_CALL libera_render_graph_set_context(LiberaRenderGraphHandle graph, const double drawMatrix[16], double drawScale)
{
    if (!graph || !drawMatrix) return LIBERA_INVALID_ARGUMENT;
    return toLiberaResult(graph->evaluator->setContext(drawMatrix, drawScale));
}

LiberaResult LIBERA_INTEROP_CALL libera_render_graph_set_quality(LiberaRenderGraphHandle graph, uint8_t availability,
    uint8_t tier, uint8_t source, uint64_t frameSerial)
{
    if (!graph) return LIBERA_INVALID_ARGUMENT;
    const auto snapshot = liberafx::HostQualitySnapshot{static_cast<liberafx::HostQualityAvailability>(availability),
        static_cast<liberafx::HostQualityTier>(tier), static_cast<liberafx::HostQualitySource>(source), frameSerial};
    return toLiberaResult(graph->evaluator->setQuality(snapshot));
}

LiberaResult LIBERA_INTEROP_CALL libera_render_graph_evaluate(LiberaRenderGraphHandle graph, const LiberaRenderParticle* particles,
    uint64_t count, const double* custom, uint64_t customStride, double* out)
{
    if (!graph || (count && (!particles || !out)) || count > 1000000u ||
        customStride < graph->program->customSlotCount() || (customStride && count && !custom)) return LIBERA_INVALID_ARGUMENT;
    static_assert(sizeof(liberafx::RenderParticle) == sizeof(LiberaRenderParticle));
    return toLiberaResult(graph->evaluator->evaluate(reinterpret_cast<const liberafx::RenderParticle*>(particles),
        static_cast<std::size_t>(count), custom, static_cast<std::size_t>(customStride), out));
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_sort(uint32_t mode, const double cameraToWorld[16], const double* outputs,
    uint64_t stride, uint64_t positionOffset, const LiberaRenderParticle* particles, uint64_t count, float* keys,
    uint32_t* order)
{
    if (count > 1000000u || mode >= liberafx::kLbParticleSortModeCount) return LIBERA_INVALID_ARGUMENT;
    return toLiberaResult(liberafx::sortParticles(static_cast<liberafx::ParticleSortMode>(mode), cameraToWorld, outputs,
        static_cast<std::size_t>(stride), static_cast<std::size_t>(positionOffset),
        reinterpret_cast<const liberafx::RenderParticle*>(particles), static_cast<std::size_t>(count), keys, order));
}
