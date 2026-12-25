#include "LbCpuParticlesInternal.h"
#include "../Constraints/LbCpuParticleConstraints.h"
#include <atomic>
#include <new>

// #479 the edges of a Point Set, for the topologies that join points along them (rule Surface Edges).
namespace liberafx {
namespace cpu_particle_detail {
auto PointSetSource::surfaceEdges(std::shared_ptr<const point_set::SurfaceEdges>& output) noexcept -> Result
{
    output.reset();
    // A Constraint moves the points of a set of its own; who is joined comes from the points that it was given.
    const auto& from = constrained && constrained->input ? constrained->input : set;
    if (!from) return Result::Ok;
    if (!edges || !edgesOf || edgesOf->geometry() != from->geometry())
    {
        try
        {
            auto made = std::make_shared<point_set::SurfaceEdges>();
            if (const auto result = from->surfaceEdges(*made); result != Result::Ok) return result;
            static std::atomic<std::uint64_t> revisions{0};
            made->revision = revisions.fetch_add(1, std::memory_order_relaxed) + 1;
            edges = std::move(made);
            edgesOf = from;
        }
        catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    }
    output = edges;
    return Result::Ok;
}

auto PointSetLibrary::updateSurface(PointSetSource& source) const noexcept -> Result
{
    if (!source.topology || source.surface >= sources.size()) return Result::Ok;
    auto now = std::shared_ptr<const point_set::SurfaceEdges>{};
    if (const auto result = sources[source.surface]->surfaceEdges(now); result != Result::Ok) return result;
    if (!now || now == source.surfaceSet) return Result::Ok;
    const auto status = libera_ribbon_topology_set_surface(source.topology, now->edges.empty() ? nullptr : now->edges[0].data(),
        static_cast<std::uint32_t>(now->edges.size()), now->points, source.topologyKind == 2 ? 1u : 0u);
    if (status != LIBERA_OK) return status == LIBERA_OUT_OF_MEMORY ? Result::InsufficientWork : Result::InvalidArgument;
    source.surfaceSet = std::move(now);
    return Result::Ok;
}
}

Result CpuParticleWorld::surfaceEdges(std::size_t set, std::shared_ptr<const point_set::SurfaceEdges>& edges) const noexcept
{
    edges.reset();
    if (!impl_->pointSets || set >= impl_->pointSets->sources.size()) return Result::InvalidArgument;
    return impl_->pointSets->sources[set]->surfaceEdges(edges);
}
}
