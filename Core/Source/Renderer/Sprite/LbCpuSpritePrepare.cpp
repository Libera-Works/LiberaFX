#include "liberafx/engine/Renderer/LbCpuSpritePrepare.h"
#include <algorithm>
#include <new>
#include <vector>

namespace liberafx {
namespace cpu_sprite_prepare_detail {

constexpr std::uint32_t kReadParticles = 256;     // read and packed at once
constexpr std::uint32_t kReadCustom = 1024;       // and at most so many custom values,
constexpr std::uint32_t kMostCustom = 4096;       // or one particle's when it has more
constexpr std::uint32_t kPieceParticles = 8192;   // of one draw in one job at least; a multiple of kReadParticles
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
    double reach = -1;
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
    return draw.host && draw.program && draw.customSlots <= kMostCustom && (draw.count == 0 || draw.particles) &&
        (draw.count == 0 || draw.program->customStride == 0 || draw.custom) &&
        (extraSlots(draw) == 0 || (draw.materialSlots && draw.extras));
}

// Reads and packs count particles from offset on. The buffers are the caller's.
auto step(const CpuSpritePrepareDraw& draw, std::uint32_t offset, std::uint32_t count, RenderParticle* particles, double* custom,
    Piece& piece) noexcept -> Result
{
    auto written = std::size_t{};
    const auto complete = [&](Result result) { return result == Result::Ok && written != count ? Result::NotReady : result; };
    if (const auto result = complete(draw.host->cpuParticleReadRender(draw.scope, draw.systemId, offset, particles, count, written,
            draw.customSlots ? custom : nullptr, draw.customSlots)); result != Result::Ok) return result;
    float randoms[kReadParticles];
    if (draw.materials) {
        auto* values = draw.materials + offset;
        if (const auto result = complete(draw.host->cpuParticleReadMaterial(draw.scope, draw.systemId, offset, values, count,
                written, draw.materialSlots)); result != Result::Ok) return result;
        if (const auto extras = extraSlots(draw)) {
            if (const auto result = complete(draw.host->cpuParticleReadMaterialCustom(draw.scope, draw.systemId, offset,
                    draw.materialSlots + 16, extras, draw.extras + std::size_t{offset} * extras, count, written));
                result != Result::Ok) return result;
        }
        for (auto index = 0u; index < count; ++index) {
            randoms[index] = values[index].standard[3];
            values[index].color[0] = draw.localTime;
            values[index].color[1] = values[index].color[2] = values[index].color[3] = 1;
        }
    } else if (draw.materialRandoms) {
        if (const auto result = complete(draw.host->cpuParticleReadMaterialRandom(draw.scope, draw.systemId, offset, randoms, count,
                written)); result != Result::Ok) return result;
    }
    const auto stride = std::size_t{draw.program->customStride};
    if (const auto result = packCpuSpriteGpuParticles(*draw.program, particles, count, draw.customSlots ? custom : nullptr,
            draw.customSlots, draw.particles + offset * kLbCpuSpriteGpuParticleWords,
            stride ? draw.custom + offset * stride : nullptr, draw.materials || draw.materialRandoms ? randoms : nullptr); result != Result::Ok) return result;
    if (draw.bounds) extend(piece.positions, cpuSpriteGpuPositionBox(particles, count, draw.rows));
    if (draw.reaches)
        piece.reach = std::max(piece.reach, cpuSpriteGpuSizeReach(*draw.program, particles, count, draw.sizeScale, draw.lengthScale));
    return Result::Ok;
}

// CustomValues: the size of the buffer on the worker's stack.
template <std::uint32_t CustomValues> void run(Piece& piece) noexcept
{
    RenderParticle particles[kReadParticles];
    double custom[CustomValues];
    const auto& draw = *piece.draw;
    const auto most = draw.customSlots ? std::min(kReadParticles, CustomValues / draw.customSlots) : kReadParticles;
    for (auto offset = piece.first; offset < piece.end && piece.result == Result::Ok; offset += most)
        piece.result = step(draw, offset, std::min(most, piece.end - offset), particles, custom, piece);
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
            auto& piece = impl.pieces[index];
            piece.draw->customSlots <= kReadCustom ? run<kReadCustom>(piece) : run<kMostCustom>(piece);
        }
    }, impl_.get());
    for (const auto& piece : impl_->pieces) {
        auto& draw = *piece.draw;
        if (draw.result == Result::Ok) draw.result = piece.result;
        cpu_sprite_prepare_detail::extend(draw.positions, piece.positions);
        draw.reach = std::max(draw.reach, piece.reach);
    }
    impl_->pieces.clear(); // they point into the engine's data
}

auto CpuSpritePreparer::jobs() const noexcept -> std::size_t
{
    return impl_ && !impl_->starts.empty() ? impl_->starts.size() - 1 : 0;
}

} // namespace liberafx
