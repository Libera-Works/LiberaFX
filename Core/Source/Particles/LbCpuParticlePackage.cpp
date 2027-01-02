#include "LbCpuParticlesInternal.h"
#include "../Fields/LbWorldFieldSdf.h"
#include <algorithm>
#include <mutex>
#include <unordered_map>
#include "liberafx/engine/Math/LbNameId.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "LbCpuParticleBatchDecode.h"

namespace liberafx::cpu_particle_detail {
// #153: stage bytecode never changes after loading and a Program only reads it, so every CPU world of every host made
// from the same package shares one copy. Entries are weak: the bytes go away with the last world that holds them.
struct ProgramBytesTable final {
    std::mutex mutex;
    std::unordered_multimap<std::uint64_t, std::weak_ptr<const std::vector<std::uint8_t>>> entries;
    std::size_t sweepAt = 64;
};
ProgramBytesTable& programBytesTable()
{
    static auto* table = new ProgramBytesTable{}; // never destroyed: worlds may outlive static destruction
    return *table;
}
std::shared_ptr<const std::vector<std::uint8_t>> internProgramBytes(const std::uint8_t* bytes, std::size_t count)
{
    const auto hash = hashBytes(bytes, count);
    auto& table = programBytesTable();
    const auto lock = std::lock_guard<std::mutex>(table.mutex);
    const auto [begin, end] = table.entries.equal_range(hash);
    for (auto entry = begin; entry != end; ++entry)
        if (auto existing = entry->second.lock())
            if (existing->size() == count && (count == 0 || std::memcmp(existing->data(), bytes, count) == 0))
                return existing;
    auto created = std::make_shared<const std::vector<std::uint8_t>>(bytes, bytes + count);
    if (table.entries.size() >= table.sweepAt)
    {
        for (auto entry = table.entries.begin(); entry != table.entries.end();)
            entry = entry->second.expired() ? table.entries.erase(entry) : std::next(entry);
        table.sweepAt = std::max<std::size_t>(64, table.entries.size() * 2);
    }
    table.entries.emplace(hash, created);
    return created;
}
class Reader final {
public:
    Reader(const std::uint8_t* bytes, std::size_t count) : bytes_(bytes), left_(count) {}
    auto u8(std::uint8_t& value) noexcept -> bool
    {
        return copy(&value, 1);
    }
    auto u32(std::uint32_t& value) noexcept -> bool
    {
        if (left_ < 4)
        {
            return false;
        }
        value = std::uint32_t{bytes_[0]} | (std::uint32_t{bytes_[1]} << 8) |
            (std::uint32_t{bytes_[2]} << 16) | (std::uint32_t{bytes_[3]} << 24);
        bytes_ += 4;
        left_ -= 4;
        return true;
    }
    auto number(double& value) noexcept -> bool
    {
        auto bits = std::uint64_t{};
        if (left_ < 8)
        {
            return false;
        }
        for (auto index = 0u; index < 8; ++index)
        {
            bits |= std::uint64_t{bytes_[index]} << (index * 8);
        }
        std::memcpy(&value, &bits, sizeof(value));
        bytes_ += 8;
        left_ -= 8;
        return std::isfinite(value);
    }
    auto id(Id& value) noexcept -> bool
    {
        return copy(value.data(), value.size());
    }
    // #153: a stage program's bytecode, shared with every other world that holds the same bytes (internProgramBytes).
    auto sharedBlob(std::shared_ptr<const std::vector<std::uint8_t>>& out) -> bool
    {
        auto count = std::uint32_t{};
        if (!u32(count) || count > left_ || count > 64 * 1024 * 1024)
        {
            return false;
        }
        out = internProgramBytes(bytes_, count);
        bytes_ += count;
        left_ -= count;
        return true;
    }
    auto blob(std::vector<std::uint8_t>& out) -> bool
    {
        auto count = std::uint32_t{};
        if (!u32(count) || count > left_ || count > 64 * 1024 * 1024)
        {
            return false;
        }
        out.assign(bytes_, bytes_ + count);
        bytes_ += count;
        left_ -= count;
        return true;
    }
    auto remaining() const noexcept -> std::size_t
    {
        return left_;
    }
private:
    auto copy(void* out, std::size_t count) noexcept -> bool
    {
        if (left_ < count)
        {
            return false;
        }
        std::memcpy(out, bytes_, count);
        bytes_ += count;
        left_ -= count;
        return true;
    }
    const std::uint8_t* bytes_;
    std::size_t left_;
};

// Tags: u32 count (<= 64), then UTF-8 blobs (1..256 bytes) in [A-Za-z0-9_.].
static auto readTags(Reader& reader, world_field::TagList& tags) -> bool
{
    auto count = std::uint32_t{};
    if (!reader.u32(count) || count > 64) return false;
    tags.clear();
    for (auto index = 0u; index < count; ++index)
    {
        auto bytes = std::vector<std::uint8_t>{};
        if (!reader.blob(bytes) || bytes.empty() || bytes.size() > 256) return false;
        for (auto c : bytes)
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) return false;
        tags.add({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    }
    return true;
}

// v11 Field kinds (docs/design/field-kinds.md): u8 selfOnly, then by kind — Composite: u32 first, u32 step
// count (1..8), steps (u8 op, u32 b, u32 weight or kLbNoField, f64 blend); Procedural: u8 pattern, f64 frequency,
// u32 octaves, f64 speed, u32 seed, f64 end xyz, f64 falloff; Simulation: u8 solver, f64 cell, decay, diffusion,
// u32 source or kLbNoField. A selfOnly (Derived) collect then has f64 flow, f64 swirl (Curve Field, #105);
// selfOnly 1 of a Collect Libera Fluids (#455) is the row of a Fluid 2D / 3D: that one fluid, by its internal tag;
// selfOnly 2 is a Line Velocity Field (#350): the effect's own lines, a ribbon, and nothing more to read.
// Particle Field (#120, docs/design/field-kinds.md §10.6): u8 source (0 CPU, 1 GPU), u8 channel (0 density, 1 velocity,
// 2 attribute), u32 a CPU source's first custom channel, u8 its lanes (1-3, attribute only), f64 cell, f64 full density.
// A CPU source is found by its one internal tag; the grid (extent / cell) keeps to 64 cells an axis and 32768 in all.
static auto readGather(Reader& reader, world_field::Definition& field) -> bool
{
    auto source = std::uint8_t{}, channel = std::uint8_t{};
    if (!reader.u8(source) || source > 1 || !reader.u8(channel) || channel > 2 || !reader.u32(field.gatherAttribute) ||
        !reader.u8(field.gatherWidth) || (channel == 2) != (field.gatherWidth >= 1) || field.gatherWidth > 3 ||
        !reader.number(field.cell) || !reader.number(field.fullDensity) || !std::isfinite(field.fullDensity) ||
        field.fullDensity <= 0 || field.fullDensity > 1e6)
        return false;
    field.gatherSource = static_cast<world_field::GatherSource>(source);
    field.gatherChannel = channel;
    std::uint32_t dims[3];
    if (!particle_field::gridDims(field.extent.data(), field.cell, dims) || field.cell < 1e-3 || field.cell > 1e3) return false;
    if (field.gatherSource == world_field::GatherSource::Cpu)
        return field.queryTags.size() == 1 && field.queryTags.internalOnly() &&
            field.publishTags.empty();
    return field.queryTags.empty() && field.publishTags.empty();
}

// The numbers of a Field that nodes give (docs/design/field-inputs.md): u8 count, then u8 number (world_field::Number), u8 index (the
// step of a Composite, the shape of an SDF), the id of the node and the id of the card that the number is on.
static auto readLiveNumbers(Reader& reader, world_field::Definition& field) -> bool
{
    auto count = std::uint8_t{};
    if (!reader.u8(count)) return false;
    field.live.resize(count);
    for (auto& live : field.live)
    {
        auto number = std::uint8_t{};
        if (!reader.u8(number) || !reader.u8(live.index) || !reader.id(live.node) || !nonzero(live.node) || !reader.id(live.card)) return false;
        live.number = static_cast<world_field::Number>(number);
        if (!world_field::numberFits(field, live.number, live.index)) return false;
    }
    field.waiting = count != 0;
    return true;
}

static auto readFieldKind(Reader& reader, world_field::Definition& field, std::uint32_t kLbFieldCount) -> bool
{
    auto selfOnly = std::uint8_t{};
    if (!reader.u8(selfOnly) || selfOnly > 2 || (selfOnly && field.kind != world_field::Kind::CollectParticles &&
        (selfOnly != 1 || field.kind != world_field::Kind::CollectFluids))) return false;
    field.selfOnly = selfOnly != 0;
    field.lineVelocity = selfOnly == 2;
    if (field.lineVelocity) return field.shape == world_field::Shape::Ribbon;
    auto finite = [&](double& value, double low, double high) { return reader.number(value) && std::isfinite(value) && value >= low && value <= high; };
    if (field.selfOnly && (!finite(field.flow, -1e6, 1e6) || !finite(field.swirl, -1e6, 1e6))) return false;
    if (field.kind == world_field::Kind::Composite)
    {
        auto steps = std::uint32_t{};
        if (!reader.u32(field.first) || field.first >= kLbFieldCount || !reader.u32(steps) || steps < 1 ||
            steps > world_field::kLbMaxCompositeSteps) return false;
        field.steps.resize(steps);
        auto carries = 0;
        for (auto& step : field.steps)
        {
            auto op = std::uint8_t{}, by = std::uint8_t{};
            if (!reader.u8(op) || op > 5 || !reader.u8(by) || by > 2 || !reader.u32(step.b) || step.b >= kLbFieldCount || !reader.u32(step.weight) ||
                (step.weight != world_field::kLbNoField && step.weight >= kLbFieldCount) || !finite(step.blend, op == 5 ? 1e-3 : 0, op == 5 ? world_field::kLbMaxCarrySeconds : 1) || (op == 5 && ++carries > 1))
                return false;
            step.op = static_cast<world_field::CompositeOp>(op);
            step.by = static_cast<world_field::CompositeBy>(by);
        }
    }
    else if (field.kind == world_field::Kind::Procedural)
    {
        auto pattern = std::uint8_t{};
        if (!reader.u8(pattern) || pattern > 2 || !finite(field.frequency, 1e-6, 1e3) || !reader.u32(field.octaves) ||
            field.octaves < 1 || field.octaves > 8 || !finite(field.speed, -1e6, 1e6) || !reader.u32(field.seed) ||
            !finite(field.end[0], -1e6, 1e6) || !finite(field.end[1], -1e6, 1e6) || !finite(field.end[2], -1e6, 1e6) ||
            !finite(field.falloff, 1e-3, 64))
            return false;
        field.pattern = static_cast<world_field::Pattern>(pattern);
    }
    else if (field.kind == world_field::Kind::Simulation)
    {
        auto solver = std::uint8_t{};
        if (!reader.u8(solver) || solver > 2 || !finite(field.cell, 1e-3, 1e3) || !finite(field.decay, 0, 1e6) ||
            !finite(field.diffusion, 0, 1) || !reader.u32(field.source) ||
            (field.source != world_field::kLbNoField && field.source >= kLbFieldCount))
            return false;
        field.solver = static_cast<world_field::Solver>(solver);
        if (field.solver == world_field::Solver::Baked)
        {
            // u32 length + an LFBK Field Sequence: velocity (3) or velocity + density (4), cubic cells, <= 64 a side.
            auto bytes = std::vector<std::uint8_t>{};
            auto data = std::make_shared<bake::Data>();
            if (field.source != world_field::kLbNoField || !reader.blob(bytes) ||
                bake::read(bytes.data(), bytes.size(), *data) != Result::Ok) return false;
            const auto& header = data->header;
            if (header.kind != bake::Kind::FieldSequence || header.channels < 3 || header.cellsPerFrame() > 32768) return false;
            const auto cell = header.boxSize[0] / header.dims[0];
            for (auto axis = 0; axis < 3; ++axis)
                if (header.dims[axis] > 64 || !(cell > 0) || std::abs(header.boxSize[axis] / header.dims[axis] - cell) > cell * 1e-6)
                    return false;
            field.baked = std::move(data);
            return true;
        }
        auto cells = 1.0;
        for (auto axis = 0; axis < 3; ++axis) cells *= std::max(1.0, std::ceil(2 * field.extent[axis] / field.cell));
        if (cells > 32768) return false;
    }
    else if (field.kind == world_field::Kind::Gather)
        return readGather(reader, field);
    else if (field.kind == world_field::Kind::Sdf)
    {
        // SDF (#111, docs/design/sdf.md §3): u8 force mode, f64 hover, then the shapes; a Grid has its LFBK Sdf after its size.
        auto force = std::uint8_t{};
        auto count = std::uint32_t{};
        if (!reader.u8(force) || force > 3 || !finite(field.hover, -1e6, 1e6) || !reader.u32(count) || count < 1 ||
            count > world_field::kLbMaxSdfShapes)
            return false;
        field.sdfForce = static_cast<world_field::SdfForce>(force);
        field.sdfShapes.resize(count);
        auto cells = std::uint64_t{};
        for (auto& shape : field.sdfShapes)
        {
            auto op = std::uint8_t{}, primitive = std::uint8_t{};
            if (!reader.u8(op) || op > 5 || !reader.u8(primitive) || primitive > 5 || !finite(shape.smooth, 0, 1e6)) return false;
            shape.op = static_cast<world_field::SdfOp>(op);
            shape.primitive = static_cast<world_field::SdfPrimitive>(primitive);
            for (auto& value : shape.center)
                if (!finite(value, -1e6, 1e6)) return false;
            auto norm = 0.0;
            for (auto& value : shape.rotation)
            {
                if (!finite(value, -1, 1)) return false;
                norm += value * value;
            }
            if (std::abs(norm - 1) > 1e-3) return false;
            for (auto& value : shape.size)
                if (!finite(value, 0, 1e6)) return false;
            if (shape.primitive != world_field::SdfPrimitive::Grid) continue;
            auto bytes = std::vector<std::uint8_t>{};
            auto data = std::make_shared<bake::Data>();
            if (!reader.blob(bytes) || bake::read(bytes.data(), bytes.size(), *data) != Result::Ok) return false;
            const auto& header = data->header;
            if (header.kind != bake::Kind::Sdf || header.channels != 1 || header.frames != 1) return false;
            const auto cell = header.boxSize[0] / header.dims[0];
            for (auto axis = 0; axis < 3; ++axis)
                if (header.dims[axis] > world_field::kLbMaxSdfAxisCells || !(cell > 0) ||
                    std::abs(header.boxSize[axis] / header.dims[axis] - cell) > cell * 1e-6)
                    return false;
            cells += header.cellsPerFrame();
            if (cells > static_cast<std::uint64_t>(world_field::kLbMaxSdfCells)) return false;
            shape.gridKey = world_field::detail::sdfGridKey(*data);
            shape.grid = std::move(data);
        }
    }
    return true;
}

// Composite inputs and Simulation sources name other Fields: never themselves, a Composite never feeds a
// Composite (chains are flattened), and a Simulation never feeds a Simulation.
static auto fieldReferencesValid(const std::vector<world_field::Definition>& fields) -> bool
{
    auto leaf = [&](std::uint32_t index, std::size_t self) {
        return index < fields.size() && index != self && fields[index].kind != world_field::Kind::Composite;
    };
    for (std::size_t index = 0; index < fields.size(); ++index)
    {
        const auto& field = fields[index];
        if (field.kind == world_field::Kind::Composite)
        {
            if (!leaf(field.first, index)) return false;
            for (const auto& step : field.steps)
                if (!leaf(step.b, index) || (step.weight != world_field::kLbNoField && !leaf(step.weight, index))) return false;
        }
        if (field.kind == world_field::Kind::Simulation && field.source != world_field::kLbNoField &&
            (field.source == index || fields[field.source].kind == world_field::Kind::Simulation))
            return false;
    }
    return true;
}

// Local Fields (#120, docs/design/field-kinds.md §10): which rows of the Field table come from Local Field graphs,
// their node ids and how many scopes up their owner is (kLbLocalHidden: this scope cannot read it). A Local row never
// publishes (no tags, physics or lingering wind) and is one of the kinds a Local Field graph holds; a Composite
// combines only rows of its own side.
static auto readLocalFields(Reader& reader, std::vector<world_field::Definition>& fields) -> bool
{
    auto count = std::uint32_t{};
    if (!reader.u32(count) || count > fields.size()) return false;
    for (auto index = 0u; index < count; ++index)
    {
        auto row = std::uint32_t{};
        if (!reader.u32(row) || row >= fields.size()) return false;
        auto& field = fields[row];
        if (field.local || !reader.id(field.localId) || !nonzero(field.localId) || !reader.u8(field.localDepth)) return false;
        const auto kind = field.kind;
        const auto allowed = kind == world_field::Kind::PublishAttractor || kind == world_field::Kind::Composite ||
            kind == world_field::Kind::Procedural || kind == world_field::Kind::Sdf || kind == world_field::Kind::Gather ||
            ((kind == world_field::Kind::CollectParticles || kind == world_field::Kind::CollectFluids) && field.selfOnly);
        if (!allowed || !field.publishTags.empty() || field.physics || field.linger != 0) return false;
        field.local = true;
    }
    for (std::size_t index = 0; index < fields.size(); ++index)
    {
        const auto& field = fields[index];
        if (field.kind != world_field::Kind::Composite) continue;
        auto same = [&](std::uint32_t other) { return other == world_field::kLbNoField || fields[other].local == field.local; };
        if (!same(field.first)) return false;
        for (const auto& step : field.steps)
            if (!same(step.b) || !same(step.weight)) return false;
    }
    return true;
}

auto parse(const std::uint8_t* bytes, std::size_t count,
    std::vector<std::unique_ptr<SystemProgram>>& systems,
    std::vector<world_field::Definition>* worldFields, std::vector<std::uint8_t>* pointSetTable) -> Result
{
    auto reader = Reader(bytes, count);
    auto version = std::uint32_t{};
    auto systemCount = std::uint32_t{};
    if (!reader.u32(version) || version != formatVersions::kLbCpuParticlePackage || !reader.u32(systemCount) || systemCount > 1024)
    {
        return Result::InvalidBinary;
    }
    systems.reserve(systemCount);
    for (auto index = 0u; index < systemCount; ++index)
    {
        auto system = std::make_unique<SystemProgram>();
        auto reserved = 0.0; // 8 bytes that were the system's own warm-up (#419)
        if (!reader.id(system->id) || !nonzero(system->id) ||
            !reader.u32(system->capacity) || !system->capacity || system->capacity > 1000000 ||
            !reader.u32(system->authoredSeed) || !reader.u32(system->queueCapacity) ||
            !system->queueCapacity || system->queueCapacity > 1000000 ||
            !reader.number(system->rate) || system->rate < 0 ||
            !reader.u32(system->burst) || system->burst > system->capacity ||
            !reader.number(reserved) || reserved != 0 ||
            !reader.id(system->emissionSource) || !reader.u32(system->emissionComponent) ||
            system->emissionComponent > 3 ||
            !reader.u32(system->customCount) || system->customCount > 1000000)
        {
            return Result::InvalidBinary;
        }
        if ((!reader.id(system->rateSource) || !reader.u32(system->rateComponent) ||
            system->rateComponent > 3 || (nonzero(system->rateSource) && nonzero(system->emissionSource))))
        {
            return Result::InvalidBinary;
        }
        {
            // 0 / 1: whether emission can continue; 2: a Direct Draw item (no further emission, persistent).
            auto active = std::uint8_t{};
            // + 4 (#437): births are spread over the step; the Emitter Rates whose births these are follow.
            constexpr auto kLbSpread = std::uint8_t{4};
            constexpr auto kLbMaxRates = 256u;
            // + 8 (#465): particles stay until their scope ends; the part of the Lifetime where the Age stops follows last.
            constexpr auto kLbStays = std::uint8_t{8};
            if (!reader.u8(active) || active > 2 + kLbSpread + kLbStays) return Result::InvalidBinary;
            const auto stays = (active & kLbStays) != 0;
            active &= static_cast<std::uint8_t>(~kLbStays);
            system->spreadBirths = (active & kLbSpread) != 0;
            active &= static_cast<std::uint8_t>(~kLbSpread);
            auto rates = std::uint32_t{};
            if (active > 2 || (system->spreadBirths && (!reader.u32(rates) || rates > kLbMaxRates))) return Result::InvalidBinary;
            system->rateNodes.resize(rates);
            for (auto& node : system->rateNodes)
                if (!reader.id(node) || !nonzero(node)) return Result::InvalidBinary;
            if (stays)
            {
                auto part = 0.0;
                if (!reader.number(part) || !(part >= 0 && part <= 1) || active == 2) return Result::InvalidBinary;
                system->staysAt = std::min(static_cast<float>(part), kLbLongestStay);
            }
            system->emissionCanContinue = active == 1;
            system->persistent = active == 2;
        }
        for (const auto& previous : systems)
        {
            if (previous->id == system->id)
            {
                return Result::InvalidBinary;
            }
        }
        for (auto& stage : system->stages)
        {
            auto ioCount = std::uint32_t{};
            auto lanes = std::uint32_t{};
            if (!reader.id(stage.entry) || !reader.sharedBlob(stage.bytes) ||
                !reader.u32(ioCount) || ioCount > 256)
            {
                return Result::InvalidBinary;
            }
            stage.io.resize(ioCount);
            for (auto& io : stage.io)
            {
                if (!reader.u8(io.kind) || io.kind > 3 || !reader.u32(io.width) ||
                    (io.kind < 2 ? io.width < 1 || io.width > 4 : io.width != 0) ||
                    !reader.id(io.node) || !nonzero(io.node) ||
                    !reader.id(io.root) || !reader.u32(io.component) ||
                    io.component > 3 || io.component + io.width > 4)
                {
                    return Result::InvalidBinary;
                }
                io.stage = static_cast<std::uint32_t>(&stage - system->stages.data());
                if (!nonzero(io.root)) continue;
                if (io.kind == 0) io.input = system->inputCount++;
                if (io.kind == 1)
                {
                    io.pin = system->pinCount++;
                    io.lane = lanes;
                    lanes += io.width;
                }
            }
        }
        if (!readTags(reader, system->tags))
        {
            return Result::InvalidBinary;
        }
        // #92: the system's Draw Matrix rows, when connected; World Fields use them.
        {
            auto hasDraw = std::uint8_t{};
            if (!reader.u8(hasDraw) || hasDraw > 1) return Result::InvalidBinary;
            system->hasDrawRows = hasDraw != 0;
            if (system->hasDrawRows)
                for (auto& row : system->drawRowIds)
                    if (!reader.id(row) || !nonzero(row)) return Result::InvalidBinary;
        }
        // #127: the custom channels of Rotation (1) and Orientation (4), 0xffffffff when unused.
        {
            const auto none = SystemSettings::kNoRenderChannel;
            if (!reader.u32(system->rotationChannel) || !reader.u32(system->orientationChannel) ||
                (system->rotationChannel != none && system->rotationChannel >= system->customCount) ||
                (system->orientationChannel != none && (system->orientationChannel > system->customCount ||
                    system->customCount - system->orientationChannel < 4)))
                return Result::InvalidBinary;
        }
        // #469: the Constraints of the stage Connect, top to bottom (length 0: none).
        {
            if (!reader.blob(system->constraints)) return Result::InvalidBinary;
            if (!system->constraints.empty() && !ConstraintSolver{}.read(system->constraints.data(), system->constraints.size())) return Result::InvalidBinary;
        }
        systems.push_back(std::move(system));
    }
    auto fields = std::vector<world_field::Definition>{};
    {
        auto kLbFieldCount = std::uint32_t{};
        if (!reader.u32(kLbFieldCount) || kLbFieldCount > 256) return Result::InvalidBinary;
        fields.resize(kLbFieldCount);
        for (auto& field : fields)
        {
            auto kind = std::uint8_t{}, mode = std::uint8_t{}, excludeSelf = std::uint8_t{}, shape = std::uint8_t{};
            if (!reader.u8(kind) || kind < 1 || kind > 10 || !reader.u8(mode) || mode > 2 ||
                !readTags(reader, field.publishTags) || !readTags(reader, field.queryTags) ||
                !reader.number(field.radius) || !std::isfinite(field.radius) || field.radius <= 0 ||
                !reader.number(field.strength) || !std::isfinite(field.strength) ||
                !reader.u8(excludeSelf) || excludeSelf > 1 || !reader.u8(shape) || shape > 1 ||
                !reader.u32(field.maxSources) || field.maxSources < 1 || field.maxSources > 1000000 ||
                !reader.number(field.offset[0]) || !reader.number(field.offset[1]) || !reader.number(field.offset[2]) ||
                !std::isfinite(field.offset[0]) || !std::isfinite(field.offset[1]) || !std::isfinite(field.offset[2]))
            {
                return Result::InvalidBinary;
            }
            field.kind = static_cast<world_field::Kind>(kind);
            field.mode = static_cast<world_field::QueryMode>(mode);
            field.excludeSelf = excludeSelf != 0;
            field.shape = static_cast<world_field::Shape>(shape);
            {
                auto memory = std::uint8_t{};
                if (!reader.u8(memory) || memory > 1 || !reader.number(field.forget) || !std::isfinite(field.forget) ||
                    field.forget < 0 || field.forget > 1e6 || (memory && field.kind != world_field::Kind::CollectParticles))
                    return Result::InvalidBinary;
                field.memory = memory != 0;
            }
            {
                auto flags = std::uint8_t{};
                if (!reader.u8(flags) || flags > 1) return Result::InvalidBinary;
                field.gpu = (flags & 1) != 0;
            }
            {
                // §4.6 published Fields and readers' combine; W7a external shapes.
                auto publishShape = std::uint8_t{}, forceMode = std::uint8_t{}, timeShape = std::uint8_t{}, combine = std::uint8_t{},
                     physics = std::uint8_t{};
                auto finite3 = [&](std::array<double, 3>& v) {
                    return reader.number(v[0]) && reader.number(v[1]) && reader.number(v[2]) && std::isfinite(v[0]) &&
                        std::isfinite(v[1]) && std::isfinite(v[2]);
                };
                if (!reader.u8(publishShape) || publishShape > 2 || !finite3(field.extent) || field.extent[0] < 0 ||
                    field.extent[1] < 0 || field.extent[2] < 0 || !reader.u8(forceMode) || forceMode > 2 ||
                    !finite3(field.direction) || !reader.u8(timeShape) || timeShape > 2 || !reader.number(field.duration) ||
                    !std::isfinite(field.duration) || field.duration < 0 || field.duration > 1e6 || !reader.u8(combine) ||
                    combine > 2 || !reader.u8(physics) || physics > 1 || !reader.number(field.linger) ||
                    !std::isfinite(field.linger) || field.linger < 0 || field.linger > 1e6 ||
                    (field.linger > 0 && field.kind != world_field::Kind::PublishAttractor) ||
                    // #100: Collect External Shapes pushes out (0) or around the shape's axis (2, Vortex).
                    (field.kind == world_field::Kind::CollectExternal && forceMode == 1))
                    return Result::InvalidBinary;
                field.publishShape = static_cast<world_field::PublishShape>(publishShape);
                field.forceMode = static_cast<world_field::ForceMode>(forceMode);
                field.timeShape = static_cast<world_field::TimeShape>(timeShape);
                field.combine = static_cast<world_field::Combine>(combine);
                field.physics = physics != 0;
            }
            {
                // Primitive Field (docs/design/field-kinds.md): shell, growth and delay.
                if (!reader.number(field.shell) || !std::isfinite(field.shell) || field.shell < 0 || field.shell > 1e6 ||
                    !reader.number(field.growth) || !std::isfinite(field.growth) || std::abs(field.growth) > 1e6 ||
                    !reader.number(field.delay) || !std::isfinite(field.delay) || field.delay < 0 || field.delay > 1e6)
                    return Result::InvalidBinary;
                if (!readFieldKind(reader, field, kLbFieldCount) || !readLiveNumbers(reader, field)) return Result::InvalidBinary;
            }
        }
        if (!fieldReferencesValid(fields)) return Result::InvalidBinary;
    }
    // The scope's Point Set table (docs/design/point-sets-attributes.md), shared by its
    // CPU systems and GPU particles. Empty when the scope reads no Point Set.
    {
        auto table = std::vector<std::uint8_t>{};
        if (!reader.blob(table)) return Result::InvalidBinary;
        if (pointSetTable) *pointSetTable = std::move(table);
    }
    if (!readLocalFields(reader, fields)) return Result::InvalidBinary;
    if (worldFields) *worldFields = std::move(fields);
    return reader.remaining() == 0 ? Result::Ok : Result::InvalidBinary;
}

// #153: the descriptor table offers every built-in particle node (about 60 of 128 bytes each) so the stage programs
// can bind any of them, but a program uses a few. Once both stages are loaded, keep only the descriptors their
// bindings point at and the callbacks those descriptors (and the world's signal inputs, 0x36) use,
// and point the bindings and contexts at the compact copies. Values are copied unchanged, so evaluation is identical.
void SystemProgram::compactBindings()
{
    auto& stageTables = stages;
    const auto* first = descriptors.data();
    const auto* last = first + descriptors.size();
    auto usedDescriptor = std::vector<std::uint8_t>(descriptors.size(), 0);
    for (const auto& stage : stageTables)
        for (const auto& binding : stage.bindings)
            if (binding.descriptor >= first && binding.descriptor < last)
                usedDescriptor[static_cast<std::size_t>(binding.descriptor - first)] = 1;
    const auto* callbackFirst = callbacks.data();
    const auto* callbackLast = callbackFirst + callbacks.size();
    const auto callbackIndex = [&](const void* context) -> std::size_t {
        const auto* callback = static_cast<const Callback*>(context);
        return callback >= callbackFirst && callback < callbackLast ? static_cast<std::size_t>(callback - callbackFirst)
                                                                    : SIZE_MAX;
    };
    auto usedCallback = std::vector<std::uint8_t>(callbacks.size(), 0);
    for (auto index = std::size_t{}; index < callbacks.size(); ++index)
        if (callbacks[index].operation == 0x36) usedCallback[index] = 1;
    for (auto index = std::size_t{}; index < descriptors.size(); ++index)
        if (usedDescriptor[index])
            if (const auto callback = callbackIndex(descriptors[index].context); callback != SIZE_MAX)
                usedCallback[callback] = 1;
    auto keptCallbacks = std::vector<Callback>{};
    keptCallbacks.reserve(static_cast<std::size_t>(std::count(usedCallback.begin(), usedCallback.end(), 1)));
    auto callbackMap = std::vector<std::size_t>(callbacks.size(), SIZE_MAX);
    for (auto index = std::size_t{}; index < callbacks.size(); ++index)
        if (usedCallback[index])
        {
            callbackMap[index] = keptCallbacks.size();
            keptCallbacks.push_back(callbacks[index]);
        }
    auto keptDescriptors = std::vector<CustomNodeDescriptor>{};
    keptDescriptors.reserve(static_cast<std::size_t>(std::count(usedDescriptor.begin(), usedDescriptor.end(), 1)));
    auto descriptorMap = std::vector<std::size_t>(descriptors.size(), SIZE_MAX);
    for (auto index = std::size_t{}; index < descriptors.size(); ++index)
        if (usedDescriptor[index])
        {
            descriptorMap[index] = keptDescriptors.size();
            auto descriptor = descriptors[index];
            if (const auto callback = callbackIndex(descriptor.context); callback != SIZE_MAX)
                descriptor.context = &keptCallbacks[callbackMap[callback]];
            keptDescriptors.push_back(descriptor);
        }
    for (auto& stage : stageTables)
        for (auto& binding : stage.bindings)
            if (binding.descriptor >= first && binding.descriptor < last)
                binding.descriptor = &keptDescriptors[descriptorMap[static_cast<std::size_t>(binding.descriptor - first)]];
    // Moving a vector keeps its elements in place, so the pointers set above stay valid.
    callbacks = std::move(keptCallbacks);
    descriptors = std::move(keptDescriptors);
}

// #455: the Field row that a World Field node reads: input 1, a constant that the compiler writes. kLbNoField: not a constant.
static auto fieldRow(const Program& program, std::uint32_t node) noexcept -> std::uint32_t
{
    const auto view = vfx_runtime_detail::ProgramAccess::view(program);
    const auto record = view.node(node);
    if (record.code == vfx_runtime_detail::kLbNoInput) return world_field::kLbNoField;
    std::uint32_t words[UINT8_MAX + 1];
    auto count = std::uint8_t{};
    cpu_particle_batch_detail::operands(view, record, words, count);
    const auto source = count > 4 ? words[3 + 1] : 0u; // three words come before the inputs
    if ((source & vfx_runtime_detail::kLbConstantBit) == 0 || source == vfx_runtime_detail::kLbNoInput) return world_field::kLbNoField;
    const auto value = view.constantWord(source & ~vfx_runtime_detail::kLbConstantBit);
    return value >= 0 && value < 65536 ? static_cast<std::uint32_t>(value) : world_field::kLbNoField;
}

auto SystemProgram::buildTables(const CustomNodeDescriptor* registry, std::size_t registryCount) -> Result
{
    auto& stageTables = stages;
    for (auto i=0u; i<4; ++i) {
        auto& row=emitterRowIds[i];
        row=id;
        row[0]^=0x45u; row[1]^=0x4du; row[2]^=0x54u; row[3]^=static_cast<std::uint8_t>(0x30u+i);
    }
    auto inputSignalCount = std::size_t{};
    for (auto& stage : stageTables)
    {
        for (auto& io : stage.io)
            if (io.input != UINT32_MAX)
                io.emitterRow = static_cast<std::uint32_t>(std::find(emitterRowIds.begin(), emitterRowIds.end(), io.root) -
                    emitterRowIds.begin());
        inputSignalCount += std::count_if(stage.io.begin(), stage.io.end(), [](const auto& io) { return io.kind == 2; });
    }
    constexpr std::size_t kBuiltinCallbackReserve = 64;
    callbacks.reserve(kBuiltinCallbackReserve + inputSignalCount);
    descriptors.reserve(kBuiltinCallbackReserve + inputSignalCount + registryCount);
    auto add = [&](std::uint8_t operation, std::uint8_t width, bool signal,
        std::initializer_list<std::uint8_t> inputs, bool color)
    {
        callbacks.push_back({{}, operation, 0});
        auto descriptor = CustomNodeDescriptor{};
        auto operationTypeId = typeId(operation);
        std::copy(operationTypeId.begin(), operationTypeId.end(), descriptor.typeId);
        descriptor.abiVersion = 1;
        descriptor.execution = signal ? CustomExecution::Signal : CustomExecution::Parameter;
        descriptor.inputCount = static_cast<std::uint8_t>(inputs.size());
        std::copy(inputs.begin(), inputs.end(), descriptor.inputTypes);
        descriptor.outputCount = width != 0 ? 1 : 0;
        descriptor.outputTypes[0] = width;
        descriptor.outputIsColor[0] = !signal && color ? 1 : 0;
        descriptor.inputIsColor[0] = signal && color ? 1 : 0;
        descriptor.branchCount = signal ? 1 : 0;
        descriptor.function = System::invoke;
        descriptor.context = &callbacks.back();
        descriptors.push_back(descriptor);
    };
    add(5, 0, true, {}, false);
    for (auto operation = 0x10u; operation <= 0x18; ++operation)
    {
        auto width = static_cast<std::uint8_t>(operation < 0x12 ? 3 : operation == 0x12 ? 4 : operation == 0x13 ? 2 : 1);
        add(static_cast<std::uint8_t>(operation), width, false, {}, operation == 0x12);
    }
    add(0x19, 1, false, {1}, false);
    add(0x1A, 1, false, {1, 1, 1}, false);
    add(0x1B, 2, false, {1, 1, 1}, false);
    add(0x1C, 3, false, {1, 1, 1}, false);
    add(0x1D, 4, false, {1, 1, 1}, true);
    add(0x20, 0, true, {3}, false);
    add(0x21, 0, true, {3}, false);
    add(0x22, 0, true, {4}, true);
    add(0x23, 0, true, {2}, false);
    add(0x24, 0, true, {1}, false);
    add(0x25, 0, true, {3}, false);
    add(0x26, 0, true, {1}, false);
    add(0x27, 0, true, {1, 1}, false);
    // #152 Emit Event {the number of its name (#347), a constant that the compiler writes}.
    add(0x28, 0, true, {1}, false);
    // #152 Spawn Index.
    add(0x29, 1, false, {}, false);
    add(0x42, 3, false, {3, 3}, false);
    add(0x43, 3, false, {3, 1}, false);
    add(0x44, 3, false, {3, 1}, false);
    // 0x49 was one operation for the five nodes of a lifetime colour. It stays unused (#395): a program that has it is UnknownCustomNode.
    // Point Sets: sample {set, domain, index, stream}, read {location, attribute} by
    // width (2, 3, 4, color), count {set, domain}, Location read {slot} / write {slot, location}.
    add(0x90, 4, false, {1, 1, 1, 1}, false);
    add(0x92, 2, false, {4, 1}, false);
    add(0x93, 3, false, {4, 1}, false);
    add(0x94, 4, false, {4, 1}, false);
    add(0x95, 4, false, {4, 1}, true);
    add(0x96, 1, false, {1, 1}, false);
    add(0x97, 4, false, {1}, false);
    add(0x98, 0, true, {1, 4}, false);
    // #105 Curve Location {set, value, mode, duration}.
    add(0x99, 4, false, {1, 1, 1, 1}, false);
    // #116 The same with the number of the curve, for a set of several: {set, value, mode, duration, curve}.
    add(0x9b, 4, false, {1, 1, 1, 1, 1}, false);
    // #107 Read1 {location, attribute}: a Float user column.
    add(0x9a, 1, false, {4, 1}, false);
    add(0x5c, 4, false, {}, false);
    add(0x5d, 4, false, {}, false);
    add(0x5e, 4, false, {}, false);
    add(0x5f, 4, false, {}, false);
    add(0x60, 3, false, {}, false);
    add(0x67, 1, false, {1, 1, 1}, false);
    add(0x68, 3, false, {1, 1, 1}, false);
    add(0x69, 1, false, {1, 1, 1}, false);
    add(0x6A, 1, false, {1, 1, 1}, false);
    add(0x6B, 1, false, {1}, false);
    add(0x6C, 1, false, {1}, false);
    // Ribbon Field: selector, source system index, radius.
    add(0x70, 1, false, {1, 1}, false);
    add(0x72, 3, false, {1, 1}, false);
    add(0x75, 4, false, {1, 1}, true);
    // #523 Several values of one search {bits of the outputs, field, position, enabled} -> four numbers, three Vector3, a colour.
    // 0x77-0x79 were one value at a place that the graph gives. They stay unused: a program that has one is UnknownCustomNode.
    add(0x7A, 1, false, {1, 1, 3, 1}, false);
    descriptors.back().outputCount = 8;
    for (auto output = 0u; output < 8; ++output) descriptors.back().outputTypes[output] = output < 4 ? 1 : output < 7 ? 3 : 4;
    descriptors.back().outputIsColor[7] = 1;
    // #175 Collide Scene Depth {position, velocity, radius, bounce, friction, thickness} -> position, velocity, hit.
    add(0x76, 3, false, {3, 3, 1, 1, 1, 1}, false);
    descriptors.back().outputCount = 3;
    descriptors.back().outputTypes[1] = 3;
    descriptors.back().outputTypes[2] = 1;
    for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
    {
        for (auto& io : stageTables[stageIndex].io)
        {
            if (io.kind != 2)
            {
                continue;
            }
            callbacks.push_back({io.node, 0x36, stageIndex});
        }
    }
    // Project callbacks are resolved in stage scope as usual, not GPU-filtered.
    for (auto index = std::size_t{}; index < registryCount; ++index)
    {
        descriptors.push_back(registry[index]);
    }
    for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
    {
        auto& stage = stageTables[stageIndex];
        const auto& bytes = *stage.bytes;
        if (bytes.size() < 16 || std::memcmp(bytes.data(), "LFXB", 4) != 0 ||
            bytes[4] != formatVersions::kLbVfxProgram || bytes[5] != 0)
        {
            return Result::InvalidBinary;
        }
        auto count = std::uint32_t{};
        for (auto lane = 0u; lane < 4; ++lane)
        {
            count |= std::uint32_t{bytes[8 + lane]} << (lane * 8);
        }
        if (count > 10000)
        {
            return Result::InvalidBinary;
        }
        stage.bindings.resize(count);
        auto result = Program::load(bytes.data(), bytes.size(), descriptors.data(),
            descriptors.size(), stage.bindings.data(), stage.bindings.size(), stage.program);
        if (result != Result::Ok)
        {
            return result;
        }
        for (std::size_t node = 0; node < stage.bindings.size(); ++node)
        {
            const auto& binding = stage.bindings[node];
            // #264: a project custom node (from the registry, not a particle node) may keep state the engine shares:
            // the instance worlds of this system's template then advance one after another, not on several threads.
            if (binding.descriptor && binding.descriptor >= descriptors.data() &&
                binding.descriptor < descriptors.data() + descriptors.size() &&
                binding.descriptor->function != System::invoke && !traits.projectNode)
            {
                traits.projectNode = true;
                std::copy_n(binding.descriptor->typeId, 16, traits.projectNodeType.begin());
            }
            if (binding.descriptor && binding.descriptor->function == System::invoke && binding.descriptor->context)
            {
                const auto* callback = static_cast<const Callback*>(binding.descriptor->context);
                traits.usesEmitterMotion |= callback->operation >= 0x5c && callback->operation <= 0x60;
                if (stageIndex == 1 && callback->operation == 0x26)
                {
                    traits.customUpdateAge = true;
                }
                if ((callback->operation >= 0x1A && callback->operation <= 0x1D) || callback->operation == 0x6A)
                {
                    traits.usesReadById = true;
                }
                if (callback->operation >= 0x67 && callback->operation <= 0x69)
                {
                    traits.usesNeighbors = true;
                }
                if (callback->operation == 0x6B || callback->operation == 0x6C)
                {
                    // A spawning particle is never on the start-of-step
                    // path, so Spawn placement could only read absence.
                    if (stageIndex == 0)
                    {
                        return Result::UnsupportedBinary;
                    }
                    traits.usesPath = true;
                }
                if (callback->operation == 0x70 || callback->operation == 0x72 || callback->operation == 0x75 || callback->operation == 0x7A)
                {
                    traits.usesWorldField = true;
                    fieldRows.push_back(fieldRow(stage.program, static_cast<std::uint32_t>(node)));
                }
                if (callback->operation == 0x76)
                {
                    // The scene depth arrives through the World Field frame (EffectWorld).
                    traits.usesWorldField = true;
                    traits.usesSceneDepth = true;
                }
            }
        }
        auto alignment = stage.program.workAlignment();
        stage.workStride = std::max(alignment, (stage.program.workBytes() + alignment - 1) & ~(alignment - 1));
        // Unchanged constants can be read directly from the shared bytecode.
        // Only connected stage inputs need mutable parameter defaults per slot.
        const auto hasBoundInputs = std::any_of(stage.io.begin(), stage.io.end(),
            [](const auto& io) { return io.input != UINT32_MAX; });
        stage.defaultStride = hasBoundInputs ? stage.program.parameterValueCount() : 0;
        if (stage.workStride + stage.defaultStride * sizeof(double) + sizeof(Instance) > kLbMaxCpuSystemBytes)
            return Result::InsufficientWork;
    }
    compactBindings();
    return Result::Ok;
}

auto SystemProgram::load(const CustomNodeDescriptor* registry, std::size_t registryCount, bool enableBatching) -> Result
{
    if (const auto built = buildTables(registry, registryCount); built != Result::Ok) return built;
    if (enableBatching) buildBatches();
    else
        for (auto& stage : stages)
            stage.planFallback = nonzero(stage.entry) ? CpuBatchFallback::Disabled : CpuBatchFallback::NotRun;
    return Result::Ok;
}

auto System::initialize(std::shared_ptr<const SystemProgram> system, std::shared_ptr<SystemTables> group) -> Result
{
    if (!group)
    {
        group = std::make_shared<SystemTables>();
        group->owner = this;
        group->works.pins = system->pinCount;
        group->program = std::move(system);
        // The VMs of the first thread, here and not in the first step: a frame of a prepared host takes no memory.
        for (auto stage = 0u; stage < 2; ++stage)
            if (group->program->stages[stage].plans[0].enabled && !group->makeVm(stage, group->works.workers.front().vms[stage])) return Result::InsufficientWork;
    }
    joinTables(std::move(group));
    static_cast<ProgramTraits&>(*this) = program->traits;
    // The most this system may hold at full capacity: float columns (position, velocity, colour, size, life and the
    // custom channels), double age and start time, id, active flag and active index. The per-slot VMs are added once
    // the batches are decoded (#267): a stage the batch path runs keeps one shared VM, not one per slot.
    auto totalMemory = std::size_t{(13 + static_cast<std::size_t>(customCount)) * sizeof(float) + 2 * sizeof(double) +
        sizeof(std::uint64_t) + sizeof(std::uint8_t) + sizeof(std::uint32_t)} * capacity;
    if (totalMemory > kLbMaxCpuSystemBytes) return Result::InsufficientWork;
    boundInputs.resize(program->inputCount);
    // Only a Field uses them: one that gathers this system, or one that it reads (the scene depth too).
    if (program->hasDrawRows && (usesWorldField || !program->tags.empty())) drawRows = std::make_unique<DrawRows>();
    if (usesEmitterMotion) emitterMotion = std::make_unique<EmitterMotion>();
    if (program->spreadBirths) // #437
    {
        const auto& spawnInputs = program->stages[0].io;
        birthSpread = std::make_unique<BirthSpread>();
        birthSpread->placed = nonzero(program->emitterRowIds[0]) && std::any_of(spawnInputs.begin(), spawnInputs.end(),
            [](const Io& io) { return io.emitterRow != Io::kLbNoEmitterRow; });
        birthSpread->rates.indices.reserve(program->rateNodes.size()); // a frame allocates nothing
    }
    if (usesWorldField) fieldSpace = std::make_unique<FieldSpace>();
    // Nearby Particles snapshot: four position/id lanes plus up to four lazily
    // built grid levels (bucket starts at about four slots each and an order).
    constexpr std::size_t neighborBytesPerSlot = 4 * sizeof(double) + sizeof(std::uint32_t) * (4 + NeighborIndex::maximumLevels * 5);
    if (usesNeighbors)
    {
        if (totalMemory > kLbMaxCpuSystemBytes || neighborBytesPerSlot > (kLbMaxCpuSystemBytes - totalMemory) / capacity)
        {
            return Result::InsufficientWork;
        }
        totalMemory += neighborBytesPerSlot * capacity;
    }
    // Particle Path Position per slot: order, rank, segment begin/end,
    // captured ID, birth predecessor and segment distance (40 bytes).
    constexpr std::size_t pathBytesPerSlot = 4 * sizeof(std::uint32_t) + 2 * sizeof(std::uint64_t) + sizeof(double);
    if (usesPath)
    {
        if (totalMemory > kLbMaxCpuSystemBytes || pathBytesPerSlot > (kLbMaxCpuSystemBytes - totalMemory) / capacity)
        {
            return Result::InsufficientWork;
        }
        totalMemory += pathBytesPerSlot * capacity;
    }
    // A Constraint per slot: order, id/point pair, six position buffers, velocity, weight, tension, bound,
    // adjacency start, and eight links (incoming, state twice, two adjacency entries with a multiplier each).
    constexpr std::size_t constraintBytes = sizeof(std::uint32_t) + sizeof(std::pair<std::uint64_t, std::uint32_t>) +
        20 * sizeof(double) + 1 + sizeof(std::uint32_t) +
        8 * (sizeof(ConstraintLink) + 2 * sizeof(ConstraintLinkState) + 2 * (2 * sizeof(std::uint32_t) + sizeof(double)));
    if (!program->constraints.empty())
    {
        constraints = std::make_unique<ConstraintSolver>();
        if (!constraints->read(program->constraints.data(), program->constraints.size())) return Result::InvalidBinary;
        // And the particles at the start of the step and as a topology takes them.
        const auto constraintBytesPerSlot = constraintBytes * constraints->cards.size() + 2 * sizeof(CpuParticleSnapshot) + sizeof(std::uint32_t);
        if (totalMemory > kLbMaxCpuSystemBytes || constraintBytesPerSlot > (kLbMaxCpuSystemBytes - totalMemory) / capacity)
        {
            return Result::InsufficientWork;
        }
        totalMemory += constraintBytesPerSlot * capacity;
    }
    for (auto stage = 0u; stage < 2; ++stage) stages[stage].batched = plan(stage).enabled;
    if (const auto& update = plan(1); update.enabled)
    {
        particleData.conditions.assign(update.conditionNodes.size(), {});
        particleData.logical.assign(update.gateStates, {});
        particleData.clocks.assign(update.extra().clocks.size(), {});
    }
    // Slots (columns and per-slot VMs) are allocated as spawning needs them (reserveSlots).
    slotVms = !plan(0).enabled || !plan(1).enabled;
    // #151: a byte per slot for each Compare node of the batched Update that remembers its last condition.
    totalMemory += (std::uint64_t{particleData.conditions.size()} +
        (std::uint64_t{particleData.logical.size()} + particleData.clocks.size()) * sizeof(double)) * capacity;
    if (totalMemory > kLbMaxCpuSystemBytes) return Result::InsufficientWork;
    // #267: only the stages that keep a VM per slot (not batched) cost memory per slot.
    for (auto stageIndex = 0u; stageIndex < 2 && slotVms; ++stageIndex)
    {
        if (plan(stageIndex).enabled) continue;
        const auto& stage = program->stages[stageIndex];
        const auto perSlotVm = stage.workStride + stage.defaultStride * sizeof(double) + sizeof(Instance);
        if (totalMemory > kLbMaxCpuSystemBytes || perSlotVm > (kLbMaxCpuSystemBytes - totalMemory) / capacity)
        {
            return Result::InsufficientWork;
        }
        totalMemory += perSlotVm * capacity;
    }
    particleData.initialize(0, customCount);
    // #127: a new particle's Orientation is the identity quaternion (w = 1).
    if (orientationChannel != kNoRenderChannel) particleData.customDefaults[orientationChannel + 3] = 1;
    if (constraints)
    {
        if (const auto bound = constraints->bind(particleData, customCount, id, pointSets); bound != Result::Ok) return bound;
        for (auto& card : constraints->cards) card.core.recordBreaks = (eventPointKinds & kLbEventBroken) != 0;
        constraints->reserve(capacity);
        if (pointSets)
            for (auto& card : constraints->cards) pointSets->addMovingShapes(card.core.shapes);
    }
    if (usesReadById) readSnapshot = std::make_unique<ParticleSnapshot>();
    if (usesNeighbors)
    {
        neighborIndex = std::make_unique<NeighborIndex>();
        neighborIndex->reserve(capacity);
    }
    if (usesPath)
    {
        pathIndex = std::make_unique<PathIndex>();
        pathIndex->reserve(capacity);
    }
    // Queues only for what the system can produce or receive: a prepared host keeps many idle worlds, and
    // queueCapacity entries of every queue in every system of each one cost gigabytes (Unity exit stalled on the free).
    const auto publishes = std::any_of(program->stages.begin(), program->stages.end(), [](const StageTables& stage) {
        return std::any_of(stage.io.begin(), stage.io.end(), [](const Io& io) { return io.kind == 1 || io.kind == 3; });
    });
    const auto receives = std::any_of(program->callbacks.begin(), program->callbacks.end(),
                                      [](const Callback& callback) { return callback.operation == 0x36; });
    if (publishes || receives) queues = std::make_unique<EventQueues>();
    if (receives) queues->incoming.resize(queueCapacity);
    if (publishes)
    {
        queues->pins.resize(program->pinCount);
        for (const auto& stage : program->stages)
            for (const auto& io : stage.io)
                if (io.pin != UINT32_MAX)
                {
                    queues->pins[io.pin].io = &io;
                    queues->stride = std::max<std::size_t>(queues->stride, io.lane + io.width);
                }
    }
    return Result::Ok;
}
}
