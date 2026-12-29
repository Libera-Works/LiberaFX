#include "liberafx/engine/Renderer/LbCpuSpritePrepare.h"
#include <algorithm>
#include <new>
#include <vector>

namespace liberafx {
namespace cpu_sprite_prepare_detail {

constexpr std::uint32_t kPieceParticles = 8192;   // of one draw in one job at least
constexpr std::uint64_t kDrawWork = 32;           // what a draw costs without particles, in particles
constexpr std::uint64_t kSmallestWork = 1024;     // of a job: handing out less costs more than it saves
constexpr std::uint64_t kJobsPerLane = 4;

// The particles [first, end) of a draw.
struct Piece final {
    CpuSpritePrepareDraw* draw = nullptr;
    std::uint32_t first = 0;
    std::uint32_t end = 0;
    Result result = Result::Ok;
    CpuSpriteGpuBox positions;
    double diagonal = -1;
};

// As one pass over the particles: the first of equal values stays.
void extend(CpuSpriteGpuBox& box, const CpuSpriteGpuBox& next) noexcept
{
    if (!next.valid) return;
    for (auto axis = 0; axis < 3; ++axis) {
        box.min[axis] = box.valid ? std::min(box.min[axis], next.min[axis]) : next.min[axis];
        box.max[axis] = box.valid ? std::max(box.max[axis], next.max[axis]) : next.max[axis];
    }
    box.valid = true;
}

auto extraSlots(const CpuSpritePrepareDraw& draw) noexcept -> std::uint32_t
{
    return draw.materials && draw.materialSlotCount > 16 ? draw.materialSlotCount - 16 : 0;
}

auto usable(const CpuSpritePrepareDraw& draw) noexcept -> bool
{
    return draw.host && draw.program && (draw.count == 0 || draw.particles) &&
        (draw.count == 0 || draw.program->customStride == 0 || draw.custom) &&
        (extraSlots(draw) == 0 || (draw.materialSlots && draw.extras));
}

void run(Piece& piece) noexcept
{
    const auto& draw = *piece.draw;
    const auto offset = std::size_t{piece.first};
    const auto count = std::size_t{piece.end - piece.first};
    auto written = std::size_t{};
    const auto complete = [&](Result result) {
        piece.result = result == Result::Ok && written != count ? Result::NotReady : result;
        return piece.result == Result::Ok;
    };
    auto upload = CpuSpriteUpload{};
    upload.program = draw.program;
    upload.customSlots = draw.customSlots;
    upload.particles = draw.particles + offset * gpu::gpuParticleWords(draw.program->particleLayout);
    if (const auto stride = std::size_t{draw.program->customStride}) upload.custom = draw.custom + offset * stride;
    upload.materialRandoms = draw.materials || draw.materialRandoms;
    if (draw.bounds) {
        upload.rows = draw.rows;
        upload.box = &piece.positions;
    }
    if (draw.reaches) upload.diagonal = &piece.diagonal;
    if (!complete(draw.host->cpuParticleReadSprites(draw.scope, draw.systemId, offset, count, upload, written)) || !draw.materials) return;
    auto* values = draw.materials + offset;
    if (!complete(draw.host->cpuParticleReadMaterial(draw.scope, draw.systemId, offset, values, count, written, draw.materialSlots))) return;
    if (const auto extras = extraSlots(draw))
        if (!complete(draw.host->cpuParticleReadMaterialCustom(draw.scope, draw.systemId, offset, draw.materialSlots + 16, extras,
                draw.extras + offset * extras, count, written))) return;
    for (auto index = std::size_t{}; index < count; ++index) {
        values[index].color[0] = draw.localTime;
        values[index].color[1] = values[index].color[2] = values[index].color[3] = 1;
    }
}

} // namespace cpu_sprite_prepare_detail

struct CpuSpritePreparer::Impl final {
    std::vector<cpu_sprite_prepare_detail::Piece> pieces;
    std::vector<std::size_t> starts; // the first piece of each job, then the number of pieces

    void cut(std::uint32_t lanes, CpuSpritePrepareDraw* draws, std::size_t count);
};

void CpuSpritePreparer::Impl::cut(std::uint32_t lanes, CpuSpritePrepareDraw* draws, std::size_t count)
{
    using namespace cpu_sprite_prepare_detail;
    auto total = std::uint64_t{};
    for (auto index = std::size_t{}; index < count; ++index) {
        auto& draw = draws[index];
        draw.positions = {};
        draw.reach = -1;
        draw.result = usable(draw) ? Result::Ok : Result::InvalidArgument;
        if (draw.result != Result::Ok) continue;
        total += kDrawWork + draw.count;
        for (auto first = std::uint32_t{}; first < draw.count;) {
            const auto end = first + std::min(kPieceParticles, draw.count - first);
            pieces.push_back({&draw, first, end});
            first = end;
        }
    }
    const auto work = std::max(kSmallestWork, total / (kJobsPerLane * std::max(lanes, 1u)) + 1);
    auto open = work; // the first piece starts a job
    for (auto index = std::size_t{}; index < pieces.size(); ++index) {
        if (open >= work) {
            starts.push_back(index);
            open = 0;
        }
        open += (pieces[index].first == 0 ? kDrawWork : 0) + (pieces[index].end - pieces[index].first);
    }
    starts.push_back(pieces.size());
}

CpuSpritePreparer::CpuSpritePreparer() noexcept : impl_(new (std::nothrow) Impl) {}
CpuSpritePreparer::~CpuSpritePreparer() = default;

void CpuSpritePreparer::prepare(const Threads& threads, CpuSpritePrepareDraw* draws, std::size_t count) noexcept
{
    if (!draws) return;
    if (impl_) impl_->starts.clear();
    try {
        if (!impl_) throw std::bad_alloc{};
        impl_->cut(threads.parallel() ? threads.lanes : 1, draws, count);
    } catch (...) { // no memory for the tables
        for (auto index = std::size_t{}; index < count; ++index) draws[index].result = Result::InsufficientWork;
        if (impl_) impl_->pieces.clear();
        if (impl_) impl_->starts.clear();
        return;
    }
    parallelFor(threads, static_cast<std::uint32_t>(jobs()), [](void* context, std::uint32_t job) noexcept {
        auto& impl = *static_cast<Impl*>(context);
        using namespace cpu_sprite_prepare_detail;
        for (auto index = impl.starts[job]; index < impl.starts[job + 1]; ++index) {
            run(impl.pieces[index]);
        }
    }, impl_.get());
    for (const auto& piece : impl_->pieces) {
        auto& draw = *piece.draw;
        if (draw.result == Result::Ok) draw.result = piece.result;
        cpu_sprite_prepare_detail::extend(draw.positions, piece.positions);
        // A piece at a time: the reach grows with the diagonal.
        if (draw.reaches)
            draw.reach = std::max(draw.reach, cpuSpriteGpuDiagonalReach(*draw.program, piece.diagonal, draw.sizeScale, draw.lengthScale));
    }
    impl_->pieces.clear(); // they point into the engine's data
}

auto CpuSpritePreparer::jobs() const noexcept -> std::size_t
{
    return impl_ && !impl_->starts.empty() ? impl_->starts.size() - 1 : 0;
}

} // namespace liberafx
