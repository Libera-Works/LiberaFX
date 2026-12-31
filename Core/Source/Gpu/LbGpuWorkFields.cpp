// GPU particles as sources of Fields, as work lists (#82, #120, #574; GpuFieldReduce.lsl, GpuFieldGather.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <cmath>

namespace liberafx::gpu_work {
namespace gpu_work_detail {

struct FieldReduceConstants {
    std::uint32_t capacity, slotCount;
    float cell;
    std::uint32_t particleLayout;
};
struct FieldGatherConstants {
    float gridRows[3][4];
    std::uint32_t dims[4], source[4], layout[4];
    float scale[4];
};
static_assert(sizeof(FieldReduceConstants) == 16 && sizeof(FieldGatherConstants) == 112);

} // namespace gpu_work_detail

using namespace gpu_work_detail;

void addFieldReduce(Builder& builder, const FieldReduceInput& input, std::uint32_t particles, std::uint32_t cells)
{
    if (input.capacity == 0) return;
    constexpr auto module = Module::FieldReduce;
    const auto rows = given(builder, particles, module, 0), table = given(builder, cells, module, 1);
    addStep(builder, module, 0, Stage::None, {rows, table}, FieldReduceConstants{input.capacity, input.slots, input.cell, input.particleLayout}, input.capacity);
}

auto addFieldGather(Builder& builder, const FieldGatherInput& input, std::uint32_t particles) -> std::uint32_t
{
    if (input.particles == 0) return kLbUnbound;
    constexpr auto module = Module::FieldGather;
    auto constants = FieldGatherConstants{{}, {input.dims[0], input.dims[1], input.dims[2], input.dims[0] * input.dims[1] * input.dims[2]},
        {input.particles, input.channel, 0, 0}, {input.customOffset, input.customWidth, 0, input.particleLayout}, {input.cell, 0, 0, 0}};
    std::memcpy(constants.gridRows, input.gridRows, sizeof constants.gridRows);
    const auto rows = given(builder, particles, module, 0), cells = made(builder, 4, input.words, module, 1);
    const auto bound = bind(builder, {rows, cells});
    const auto values = append(builder.data, &constants, sizeof constants);
    addDispatch(builder, module, 0, Stage::None, 0, bound, values, sizeof constants, groupsFor(input.words));
    addDispatch(builder, module, 1, Stage::None, 1, bound, values, sizeof constants, groupsFor(input.particles));
    return cells;
}

} // namespace liberafx::gpu_work

// ---- What the CPU reads of them (LbGpuSource.h) ----

namespace liberafx::gpu {

void decodePoints(const std::uint32_t* words, std::uint32_t slots, double cell, std::vector<double>& points, std::vector<std::uint64_t>& ids)
{
    points.clear();
    ids.clear();
    for (auto slot = 0u; slot < slots; ++slot)
    {
        const auto* entry = words + pointsWords(slot);
        if (entry[0] == 0 || entry[1] == 0) continue;
        const auto key = entry[0] - 1; // ten bits an axis, the cell of the origin at 512
        const auto count = static_cast<double>(entry[1]);
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto place = static_cast<double>(key >> 10 * axis & 1023u) - 512;
            points.push_back((place + (static_cast<double>(entry[2 + axis]) + 0.5 * count) / (count * 1024.0)) * cell);
        }
        ids.push_back(key);
    }
}

auto loneReadbacks() -> const std::shared_ptr<Readbacks>&
{
    static const auto tags = std::make_shared<Readbacks>();
    return tags;
}

struct GpuSource::Private final
{
    GpuSourceKind kind;
    std::shared_ptr<Readbacks> tags;
    std::size_t words;
};

GpuSource::GpuSource(const Private& from) : kind_(from.kind), readback_(Readback::create(from.tags, from.words * 4)) {}

namespace gpu_source_detail {
auto numbers(const std::vector<std::string>& tags) -> std::vector<NameId>
{
    auto out = std::vector<NameId>{};
    out.reserve(tags.size());
    for (const auto& tag : tags) out.push_back(sharedName(tag));
    return out;
}

// Zero when the grid is too large for a source.
auto cellsOf(const std::uint32_t* dims, std::uint32_t axis, std::uint32_t all) noexcept -> std::uint32_t
{
    for (auto index = 0; index < 3; ++index)
        if (dims[index] < 1 || dims[index] > axis) return 0;
    const auto cells = dims[0] * dims[1] * dims[2];
    return cells <= all ? cells : 0;
}
} // namespace gpu_source_detail

auto GpuSource::points(std::shared_ptr<Readbacks> tags, const gpu_payload::FieldSource& from) -> std::shared_ptr<GpuSource>
{
    if (!tags || from.tags.empty() || from.tags.size() > 64 || from.slots == 0 || from.slots > 1u << 20 || !(from.cell > 0) || !std::isfinite(from.cell)) return {};
    auto made = std::make_shared<GpuSource>(Private{GpuSourceKind::Points, std::move(tags), pointsWords(from.slots)});
    made->tags_ = gpu_source_detail::numbers(from.tags);
    made->cell_ = from.cell;
    made->slots_ = from.slots;
    made->points_.reserve(std::size_t{from.slots} * 3);
    made->ids_.reserve(from.slots);
    return made;
}

auto GpuSource::fluidGrid(std::shared_ptr<Readbacks> tags, const gpu_payload::FluidField& from) -> std::shared_ptr<GpuSource>
{
    const auto cells = gpu_source_detail::cellsOf(from.grid.dims, particle_field::kLbMaxAxisCells, particle_field::kLbMaxCells);
    if (!tags || from.tags.empty() || from.tags.size() > 64 || cells == 0) return {};
    auto made = std::make_shared<GpuSource>(Private{GpuSourceKind::FluidGrid, std::move(tags), std::size_t{cells} * 4});
    made->tags_ = gpu_source_detail::numbers(from.tags);
    made->grid_ = from.grid;
    made->gpuGrid_ = from.gpuGrid;
    return made;
}

auto GpuSource::particleGrid(std::shared_ptr<Readbacks> tags, const gpu_payload::ParticleField& from) -> std::shared_ptr<GpuSource>
{
    const auto cells = gpu_source_detail::cellsOf(from.dims.data(), particle_field::kLbMaxAxisCells, particle_field::kLbMaxCells);
    if (!tags || cells == 0 || !(from.cell > 0) || !std::isfinite(from.cell)) return {};
    auto made = std::make_shared<GpuSource>(Private{GpuSourceKind::ParticleGrid, std::move(tags), std::size_t{cells} * particle_field::kLbWordsPerCell});
    made->field_ = from;
    made->cell_ = from.cell;
    return made;
}

auto GpuSource::pointSet(std::shared_ptr<Readbacks> tags, const gpu_payload::PointSetPublish& from) -> std::shared_ptr<GpuSource>
{
    if (!tags || from.regionWords < gpu_point_set::kLbRegionHeaderWords) return {};
    auto made = std::make_shared<GpuSource>(Private{GpuSourceKind::PointSet, std::move(tags), from.regionWords});
    made->set_ = from;
    made->slots_ = from.slots;
    return made;
}

auto GpuSource::place(const double matrix[16]) noexcept -> bool
{
    for (auto index = 0; index < 16; ++index)
        if (!std::isfinite(matrix[index])) return false;
    std::copy_n(matrix, 16, matrix_.begin());
    return true;
}

void GpuSource::forget()
{
    readback_->forget();
    if (kind_ == GpuSourceKind::PointSet) clear_.store(true);
}

auto GpuSource::fastest() const -> float
{
    const auto bytes = kind_ == GpuSourceKind::FluidGrid ? readback_->newest() : std::vector<std::uint8_t>{};
    auto most = 0.0f;
    for (auto at = std::size_t{}; at + 16 <= bytes.size(); at += 16)
    {
        float cell[4];
        std::memcpy(cell, bytes.data() + at, sizeof cell);
        most = std::max(most, std::sqrt(cell[0] * cell[0] + cell[1] * cell[1] + cell[2] * cell[2]));
    }
    return most;
}

auto GpuSource::ask(const ReadbackStamp& matrix) -> std::uint32_t
{
    const auto tag = readback_->ask((readers() & kLbFluidReadByCpu) != 0, matrix);
    const auto free = std::find(taken_.begin(), taken_.end(), 0u);
    if (free != taken_.end()) *free = tag;
    return tag;
}

void GpuSource::lose(std::uint32_t tag)
{
    std::replace(taken_.begin(), taken_.end(), tag, 0u);
    readback_->lose(tag);
}

void GpuSource::beginList() noexcept
{
    taken_.fill(0);
    cleared_ = false;
}

void GpuSource::undoList()
{
    for (const auto tag : taken_) readback_->lose(tag); // of 0: nothing
    if (cleared_) clear_.store(true);
    beginList();
}

void GpuSource::addPoints(gpu_work::Builder& builder, std::uint32_t particles, std::uint32_t capacity, std::uint32_t particleLayout)
{
    const auto tag = kind_ == GpuSourceKind::Points ? ask() : 0;
    if (tag == 0) return;
    if (capacity == 0) return lose(tag);
    // The table is the list's own: zeros before, read back after.
    using namespace gpu_work::gpu_work_detail;
    const auto table = made(builder, 4, pointsWords(slots_), gpu_work::Module::FieldReduce, 1);
    builder.resources[table].clear = 1;
    auto input = gpu_work::FieldReduceInput{};
    input.capacity = capacity;
    input.slots = slots_;
    input.cell = static_cast<float>(cell_);
    input.particleLayout = particleLayout;
    gpu_work::addFieldReduce(builder, input, particles, gpu_work::inList(table));
    builder.readbacks.push_back({static_cast<std::uint32_t>(builder.dispatches.size()), table, pointsWords(slots_) * 4, tag});
}

auto GpuSource::reads(std::uint32_t particleLayout) const noexcept -> bool
{
    return kind_ == GpuSourceKind::ParticleGrid && field_.channel <= 2 &&
        (field_.channel != 2 || validGpuNamedWord(field_.customOffset, field_.customWidth, particleLayout));
}

void GpuSource::addGrid(gpu_work::Builder& builder, std::uint32_t particles, std::uint32_t capacity, std::uint32_t particleLayout)
{
    const auto tag = kind_ == GpuSourceKind::ParticleGrid ? ask() : 0;
    if (tag == 0) return;
    auto input = gpu_work::FieldGatherInput{};
    input.particles = std::min(capacity, particle_field::kLbMaxParticles);
    input.words = static_cast<std::uint32_t>(readback_->bytes() / 4);
    input.particleLayout = particleLayout;
    input.channel = field_.channel;
    input.customOffset = field_.customOffset;
    input.customWidth = field_.customWidth;
    std::copy_n(field_.dims.data(), 3, input.dims);
    input.cell = static_cast<float>(cell_);
    {
        const auto guard = std::lock_guard<std::mutex>(rowsLock_);
        std::memcpy(input.gridRows, gridRows_.data(), sizeof input.gridRows);
    }
    const auto cells = gpu_work::addFieldGather(builder, input, particles);
    if (cells == gpu_work::kLbUnbound) return lose(tag);
    builder.readbacks.push_back({static_cast<std::uint32_t>(builder.dispatches.size()), cells, input.words * 4, tag});
}

} // namespace liberafx::gpu
