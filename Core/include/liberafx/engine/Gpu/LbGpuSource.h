// What the CPU reads of a GPU particle system or a fluid (#82, #120, #140, Fluid Field; docs/design/foundation-2.md, row 5 of the survey): its
// coarse cells, the grid of a Particle Field, the coarse grid of a fluid, a Point Set. Core decides when it is wanted, records it, reads what
// came back and hands it to the host. The engine makes a source for each system and entry of its package, places it, puts it into its lists and
// lets go of it when the system's instance is gone; that also takes it out of the host.
//
// Who owns what on which thread:
//   the thread of the host    place, SpawnableHost::addGpuSource and publishGpuSources: the decoded points, the registrations
//   the thread of the lists   addPoints, addGrid, addPointSet, askGrid
//   any thread                Readbacks::give, forget, readers, takeLost, counts; the last shared_ptr may go on any thread
//   between the first two     what the source shall do (atomics) and the rows of the grid (a lock)
#pragma once

#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/engine/Gpu/LbReadbacks.h"
#include "liberafx/engine/Math/LbSharedName.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {
class SpawnableHost;
}

namespace liberafx::gpu {

// The tags of the hosts that no effect world advances: one table for the process.
LIBERA_RUNTIME_CORE_API auto loneReadbacks() -> const std::shared_ptr<Readbacks>&;

// Points: a system or a Fluid 3D as points of a World Field, one for each cell that has particles.
enum class GpuSourceKind : std::uint32_t { Points = 0, FluidGrid = 1, ParticleGrid = 2, PointSet = 3 };

inline constexpr std::uint32_t kLbPointsHeadWords = 4, kLbPointsSlotWords = 5; // of the table of cells (GpuFieldReduce.lsl)
constexpr auto pointsWords(std::uint32_t slots) noexcept -> std::uint32_t { return kLbPointsHeadWords + slots * kLbPointsSlotWords; }
// The table that came back: one point for each used cell, the mean of its particles, three numbers in the space of the simulation, and the cell's
// number. slots comes from the source, not from the table.
LIBERA_RUNTIME_CORE_API void decodePoints(const std::uint32_t* words, std::uint32_t slots, double cell, std::vector<double>& points,
    std::vector<std::uint64_t>& ids);

class LIBERA_RUNTIME_CORE_API GpuSource final
{
public:
    // Null: the numbers of the description are not usable. The description is only read here.
    static auto points(std::shared_ptr<Readbacks> tags, const gpu_payload::FieldSource& from) -> std::shared_ptr<GpuSource>;
    static auto fluidGrid(std::shared_ptr<Readbacks> tags, const gpu_payload::FluidField& from) -> std::shared_ptr<GpuSource>;
    static auto particleGrid(std::shared_ptr<Readbacks> tags, const gpu_payload::ParticleField& from) -> std::shared_ptr<GpuSource>;
    static auto pointSet(std::shared_ptr<Readbacks> tags, const gpu_payload::PointSetPublish& from) -> std::shared_ptr<GpuSource>;

    [[nodiscard]] auto kind() const noexcept -> GpuSourceKind { return kind_; }

    // Simulation or domain space to effect world, row-major, for column vectors: before a publish whenever it has moved. False: not finite.
    auto place(const double matrix[16]) noexcept -> bool;
    [[nodiscard]] auto placed() const noexcept -> const std::array<double, 16>& { return matrix_; }

    // Any thread. The system begins anew: what is on its way is dropped, and a Point Set is empty before its next points.
    void forget();
    // gpu::kLbFluidReadByCpu and kLbFluidReadByGpu: who read it in the last advance. A stopped system: nobody.
    [[nodiscard]] auto readers() const noexcept -> std::uint32_t { return readers_.load(std::memory_order_relaxed); }
    // Of a fluid that keeps its grid on the GPU for other effects (SpawnableHost::setFluidGrid); 0 before its first publish.
    [[nodiscard]] auto gridId() const noexcept -> std::uint32_t { return gridId_.load(std::memory_order_relaxed); }
    auto takeLost() -> bool { return readback_->takeLost(); }
    [[nodiscard]] auto counts() const -> Readback::Counts { return readback_->counts(); }
    // Tests: the speed of the fastest cell of the grid of a fluid that came last, m/s.
    [[nodiscard]] auto fastest() const -> float;

    // The thread of the lists, once a step. They add nothing while nobody reads. particles: external, as in the functions of LbGpuWork.h.
    void addPoints(gpu_work::Builder& builder, std::uint32_t particles, std::uint32_t capacity, std::uint32_t particleLayout);
    void addGrid(gpu_work::Builder& builder, std::uint32_t particles, std::uint32_t capacity, std::uint32_t particleLayout);
    // The snapshot is made in any case, as the readers on the GPU take it. last: only the last step of a frame is read back. While the system is
    // stopped the region is cleared once, and nothing else.
    void addPointSet(gpu_work::Builder& builder, const gpu_work::PointSetParticlesBuffers& buffers, std::uint32_t particleLayout, bool last);
    void addPointSet(gpu_work::Builder& builder, const gpu_work::PointSetTopologyBuffers& buffers, bool last);
    // For the step of a fluid, which writes the entry itself. The tag, or 0: leave it out. matrix comes back with the grid.
    auto ask(const ReadbackStamp& matrix = {}) -> std::uint32_t;
    void lose(std::uint32_t tag);
    // For a maker whose list can still fail after a source was in it (libera_gpu_work_make). undoList: nobody will see this list, so the tags that it
    // took since beginList are lost, and a region that it cleared is still to be cleared.
    void beginList() noexcept;
    void undoList();

    // Whether particles with these rows have what a Particle Field gathers.
    [[nodiscard]] auto reads(std::uint32_t particleLayout) const noexcept -> bool;
    [[nodiscard]] auto slots() const noexcept -> std::uint32_t { return slots_; }
    [[nodiscard]] auto cell() const noexcept -> double { return cell_; }

    struct Private;
    GpuSource(const Private& from);

private:
    friend class liberafx::SpawnableHost;

    // The host has let go of it: nobody reads it any more.
    void disconnect() noexcept { readers_.store(0, std::memory_order_relaxed); }
    auto clearRegion(gpu_work::Builder& builder, std::uint32_t region) -> bool;
    void readRegion(gpu_work::Builder& builder, std::uint32_t region, bool last);

    // Of the description.
    const GpuSourceKind kind_;
    std::vector<NameId> tags_;
    double cell_ = 0;
    std::uint32_t slots_ = 0;
    gpu_payload::ParticleField field_{};
    FluidFieldGrid grid_{}, gpuGrid_{};
    gpu_payload::PointSetPublish set_{};
    std::shared_ptr<Readback> readback_;

    // Written by the thread of the host for the others.
    std::atomic<std::uint32_t> readers_{0}, gridId_{0};
    std::atomic<bool> stopped_{false}, clear_{false};
    std::mutex rowsLock_;
    std::array<float, 12> gridRows_{};

    // The thread of the lists: what the list that is being made took. No more tags than a read-back has on their way.
    std::array<std::uint32_t, kLbReadbackSlots> taken_{};
    bool cleared_ = false;

    // The thread of the host.
    std::array<double, 16> matrix_{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::vector<double> points_;
    std::vector<std::uint64_t> ids_;
};

} // namespace liberafx::gpu
