#include "LbCpuParticlesInternal.h"

namespace liberafx::cpu_particle_detail {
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
static auto readTags(Reader& reader, std::vector<std::string>& tags) -> bool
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
        tags.emplace_back(bytes.begin(), bytes.end());
    }
    return true;
}

auto parse(const std::uint8_t* bytes, std::size_t count,
    std::vector<std::unique_ptr<System>>& systems,
    std::vector<world_field::Definition>* worldFields) -> Result
{
    auto reader = Reader(bytes, count);
    auto version = std::uint32_t{};
    auto systemCount = std::uint32_t{};
    if (!reader.u32(version) || (version < 2 || version > 9) || !reader.u32(systemCount) || systemCount > 1024)
    {
        return Result::InvalidBinary;
    }
    systems.reserve(systemCount);
    for (auto index = 0u; index < systemCount; ++index)
    {
        auto system = std::make_unique<System>();
        if (!reader.id(system->id) || !nonzero(system->id) ||
            !reader.u32(system->capacity) || !system->capacity || system->capacity > 1000000 ||
            !reader.u32(system->seed) || !reader.u32(system->queueCapacity) ||
            !system->queueCapacity || system->queueCapacity > 1000000 ||
            !reader.number(system->rate) || system->rate < 0 ||
            !reader.u32(system->burst) || system->burst > system->capacity ||
            !reader.number(system->warmupTime) || system->warmupTime < 0 || system->warmupTime > 600 ||
            !reader.id(system->emissionSource) || !reader.u32(system->emissionComponent) ||
            system->emissionComponent > 3 ||
            !reader.u32(system->customCount) || system->customCount > 1000000)
        {
            return Result::InvalidBinary;
        }
        if (version >= 3 && (!reader.id(system->rateSource) || !reader.u32(system->rateComponent) ||
            system->rateComponent > 3 || (nonzero(system->rateSource) && nonzero(system->emissionSource))))
        {
            return Result::InvalidBinary;
        }
        if (version >= 4)
        {
            auto active = std::uint8_t{};
            if (!reader.u8(active) || active > 1) return Result::InvalidBinary;
            system->emissionCanContinue = active != 0;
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
            if (!reader.id(stage.entry) || !reader.blob(stage.bytes) ||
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
            }
        }
        if (!reader.blob(system->emitterDefinitionBytes) || system->emitterDefinitionBytes.size() > 4096)
        {
            return Result::InvalidBinary;
        }
        if (version >= 5 && !readTags(reader, system->tags))
        {
            return Result::InvalidBinary;
        }
        // v9 (#92): the system's Draw Matrix rows, when connected; World Fields use them.
        if (version >= 9)
        {
            auto hasDraw = std::uint8_t{};
            if (!reader.u8(hasDraw) || hasDraw > 1) return Result::InvalidBinary;
            system->hasDrawRows = hasDraw != 0;
            if (system->hasDrawRows)
                for (auto& row : system->drawRowIds)
                    if (!reader.id(row) || !nonzero(row)) return Result::InvalidBinary;
        }
        systems.push_back(std::move(system));
    }
    if (version >= 5)
    {
        auto fieldCount = std::uint32_t{};
        if (!reader.u32(fieldCount) || fieldCount > 256) return Result::InvalidBinary;
        auto fields = std::vector<world_field::Definition>(fieldCount);
        for (auto& field : fields)
        {
            auto kind = std::uint8_t{}, mode = std::uint8_t{}, excludeSelf = std::uint8_t{}, shape = std::uint8_t{};
            if (!reader.u8(kind) || kind < 1 || kind > 4 || !reader.u8(mode) || mode > 2 ||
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
            if (version >= 6)
            {
                auto memory = std::uint8_t{};
                if (!reader.u8(memory) || memory > 1 || !reader.number(field.forget) || !std::isfinite(field.forget) ||
                    field.forget < 0 || field.forget > 1e6 || (memory && field.kind != world_field::Kind::CollectParticles))
                    return Result::InvalidBinary;
                field.memory = memory != 0;
            }
            if (version >= 7)
            {
                auto flags = std::uint8_t{};
                if (!reader.u8(flags) || flags > 1) return Result::InvalidBinary;
                field.gpu = (flags & 1) != 0;
            }
            if (version >= 8)
            {
                // §4.6 published Fields and readers' combine; W7a external shapes.
                auto publishShape = std::uint8_t{}, forceMode = std::uint8_t{}, timeShape = std::uint8_t{}, combine = std::uint8_t{},
                     physics = std::uint8_t{};
                auto finite3 = [&](std::array<double, 3>& v) {
                    return reader.number(v[0]) && reader.number(v[1]) && reader.number(v[2]) && std::isfinite(v[0]) &&
                        std::isfinite(v[1]) && std::isfinite(v[2]);
                };
                if (!reader.u8(publishShape) || publishShape > 1 || !finite3(field.extent) || field.extent[0] < 0 ||
                    field.extent[1] < 0 || field.extent[2] < 0 || !reader.u8(forceMode) || forceMode > 2 ||
                    !finite3(field.direction) || !reader.u8(timeShape) || timeShape > 2 || !reader.number(field.duration) ||
                    !std::isfinite(field.duration) || field.duration < 0 || field.duration > 1e6 || !reader.u8(combine) ||
                    combine > 2 || !reader.u8(physics) || physics > 1 || !reader.number(field.linger) ||
                    !std::isfinite(field.linger) || field.linger < 0 || field.linger > 1e6 ||
                    (field.linger > 0 && field.kind != world_field::Kind::PublishAttractor))
                    return Result::InvalidBinary;
                field.publishShape = static_cast<world_field::PublishShape>(publishShape);
                field.forceMode = static_cast<world_field::ForceMode>(forceMode);
                field.timeShape = static_cast<world_field::TimeShape>(timeShape);
                field.combine = static_cast<world_field::Combine>(combine);
                field.physics = physics != 0;
            }
        }
        if (worldFields) *worldFields = std::move(fields);
    }
    return reader.remaining() == 0 ? Result::Ok : Result::InvalidBinary;
}

auto System::initialize(const CustomNodeDescriptor* registry, std::size_t registryCount, bool enableBatching) -> Result
{
    initialBurst=burst;
    triggeredBurst=0;
    hasPrevEmitterMatrix=false;
    prevEmitterMatrix={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    deltaEmitterMatrix={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    deltaEmitterPosition={};
    for (auto i=0u; i<4; ++i) {
        emitterRowIds[i]=id;
        emitterRowIds[i][0]^=0x45u; emitterRowIds[i][1]^=0x4du;
        emitterRowIds[i][2]^=0x54u; emitterRowIds[i][3]^=static_cast<std::uint8_t>(0x30u+i);
    }
    warmupRemaining=warmupTime;
    if (!emitterDefinitionBytes.empty()) {
        auto status = procedural_adapter::decode(emitterDefinitionBytes.data(), emitterDefinitionBytes.size(), emitterDefinition);
        if (status != LIBERA_OK || emitterDefinition.kind != 0) return Result::InvalidBinary;
        status = libera_procedural_model_create(&emitterDefinition.model, emitterDefinition.modifiers.data(),
            static_cast<std::uint32_t>(emitterDefinition.modifiers.size()), &emitterModel);
        if (status != LIBERA_OK) return static_cast<Result>(status);
        const auto result = refreshEmitter(0);
        if (result != Result::Ok) return result;
    }
    auto inputSignalCount = std::size_t{};
    for (auto& stage : stages)
    {
        inputSignalCount += std::count_if(stage.io.begin(), stage.io.end(), [](const auto& io) { return io.kind == 2; });
    }
    constexpr std::size_t kBuiltinCallbackReserve = 56;
    callbacks.reserve(kBuiltinCallbackReserve + inputSignalCount);
    descriptors.reserve(kBuiltinCallbackReserve + inputSignalCount + registryCount);
    auto add = [&](std::uint8_t operation, std::uint8_t width, bool signal,
        std::initializer_list<std::uint8_t> inputs, bool color)
    {
        callbacks.push_back({this, {}, operation, 0});
        auto descriptor = CustomNodeDescriptor{};
        auto operationTypeId = typeId(operation);
        std::copy(operationTypeId.begin(), operationTypeId.end(), descriptor.typeId);
        descriptor.abiVersion = 1;
        descriptor.execution = signal ? CustomExecution::Signal : CustomExecution::Parameter;
        descriptor.inputCount = static_cast<std::uint8_t>(inputs.size());
        std::copy(inputs.begin(), inputs.end(), descriptor.inputWidths);
        descriptor.outputWidth = width;
        descriptor.outputIsColor = !signal && color;
        descriptor.inputIsColor[0] = signal && color ? 1 : 0;
        descriptor.branchCount = signal ? 1 : 0;
        descriptor.function = invoke;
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
    add(0x42, 3, false, {3, 3}, false);
    add(0x43, 3, false, {3, 1}, false);
    add(0x44, 3, false, {3, 1}, false);
    add(0x45, 3, false, {1}, false);
    add(0x46, 3, false, {1}, false);
    add(0x47, 2, false, {1}, false);
    add(0x48, 4, false, {1}, true);
    add(0x49, 4, false, {1, 1, 1}, false);
    add(0x4A, 3, false, {1}, false);
    add(0x4B, 3, false, {1}, false);
    add(0x4C, 2, false, {1}, false);
    add(0x4D, 4, false, {1}, true);
    add(0x4E, 1, false, {}, false);
    add(0x4F, 1, false, {}, false);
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
    callbacks.push_back({this, burstSignalTypeId(), 0x37, 0});
    for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
    {
        for (auto& io : stages[stageIndex].io)
        {
            if (io.kind != 2)
            {
                continue;
            }
            callbacks.push_back({this, io.node, 0x36, stageIndex});
        }
    }
    // Project callbacks are resolved in stage scope as usual, not GPU-filtered.
    for (auto index = std::size_t{}; index < registryCount; ++index)
    {
        descriptors.push_back(registry[index]);
    }
    auto totalMemory = (std::size_t{((15 + static_cast<std::size_t>(customCount)) * sizeof(double) + sizeof(std::uint64_t) + sizeof(std::uint8_t))} + sizeof(ParticleVM)) * capacity;
    customUpdateAge = false;
    usesReadById = false;
    usesNeighbors = false;
    usesPath = false;
    for (auto stageIndex = 0u; stageIndex < 2; ++stageIndex)
    {
        auto& stage = stages[stageIndex];
        if (stage.bytes.size() < 16 || std::memcmp(stage.bytes.data(), "LFXB", 4) != 0 ||
            stage.bytes[4] != 11 || stage.bytes[5] != 0)
        {
            return Result::InvalidBinary;
        }
        auto count = std::uint32_t{};
        for (auto lane = 0u; lane < 4; ++lane)
        {
            count |= std::uint32_t{stage.bytes[8 + lane]} << (lane * 8);
        }
        if (count > 10000)
        {
            return Result::InvalidBinary;
        }
        stage.bindings.resize(count);
        auto result = Program::load(stage.bytes.data(), stage.bytes.size(), descriptors.data(),
            descriptors.size(), stage.bindings.data(), stage.bindings.size(), stage.program);
        if (result != Result::Ok)
        {
            return result;
        }
        for (const auto& binding : stage.bindings)
        {
            if (binding.descriptor && binding.descriptor->function == System::invoke && binding.descriptor->context)
            {
                const auto* callback = static_cast<const Callback*>(binding.descriptor->context);
                if (callback->system == this)
                {
                    if (stageIndex == 1 && callback->operation == 0x26)
                    {
                        customUpdateAge = true;
                    }
                    if ((callback->operation >= 0x1A && callback->operation <= 0x1D) || callback->operation == 0x6A)
                    {
                        usesReadById = true;
                    }
                    if (callback->operation >= 0x67 && callback->operation <= 0x69)
                    {
                        usesNeighbors = true;
                    }
                    if (callback->operation == 0x6B || callback->operation == 0x6C)
                    {
                        // A spawning particle is never on the start-of-step
                        // path, so Spawn placement could only read absence.
                        if (stageIndex == 0)
                        {
                            return Result::UnsupportedBinary;
                        }
                        usesPath = true;
                    }
                    if (callback->operation == 0x70 || callback->operation == 0x72)
                    {
                        usesWorldField = true;
                    }
                }
            }
        }
        auto alignment = stage.program.workAlignment();
        stage.workStride = std::max(alignment, (stage.program.workBytes() + alignment - 1) & ~(alignment - 1));
        // Unchanged constants can be read directly from the shared bytecode.
        // Only connected stage inputs need mutable parameter defaults per slot.
        const auto hasBoundInputs = std::any_of(stage.io.begin(), stage.io.end(), [](const auto& io) {
            return io.kind == 0 && nonzero(io.root);
        });
        stage.defaultStride = hasBoundInputs ? stage.program.parameterValueCount() : 0;
        auto perSlot = stage.workStride + stage.defaultStride * sizeof(double);
        if (totalMemory > 512 * 1024 * 1024 || perSlot > 512 * 1024 * 1024 ||
            perSlot > (512 * 1024 * 1024 - totalMemory) / capacity)
        {
            return Result::InsufficientWork;
        }
        totalMemory += perSlot * capacity;
    }
    // Nearby Particles snapshot: four position/id lanes plus up to four lazily
    // built grid levels (bucket starts at about four slots each and an order).
    constexpr std::size_t neighborBytesPerSlot = 4 * sizeof(double) + sizeof(std::uint32_t) * (4 + NeighborIndex::maximumLevels * 5);
    if (usesNeighbors)
    {
        if (totalMemory > 512 * 1024 * 1024 || neighborBytesPerSlot > (512 * 1024 * 1024 - totalMemory) / capacity)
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
        if (totalMemory > 512 * 1024 * 1024 || pathBytesPerSlot > (512 * 1024 * 1024 - totalMemory) / capacity)
        {
            return Result::InsufficientWork;
        }
        totalMemory += pathBytesPerSlot * capacity;
    }
    // Decode before allocating per-slot VM storage: isolated stages only need
    // one shared reference VM for ordered replay, not capacity copies.
    if (enableBatching) buildBatches();
    for (auto index=0u;index<2;++index) {
        if ((index==0 && sharedSpawn) || (index==1 && sharedUpdate)) continue;
        auto& stage=stages[index];
        stage.work.allocate(stage.workStride * capacity,stage.program.workAlignment());
        stage.defaults.allocate(stage.defaultStride * sizeof(double) * capacity,stage.program.defaultsAlignment());
    }
    particleData.initialize(capacity, customCount);
    if (usesNeighbors)
    {
        neighborIndex.reserve(capacity);
    }
    if (usesPath)
    {
        pathIndex.reserve(capacity);
    }
    if (!sharedSpawn || !sharedUpdate) instances = std::make_unique<ParticleVM[]>(capacity);
    activeIndices.resize(capacity);
    incoming.resize(queueCapacity);
    pending.resize(queueCapacity);
    delivery.resize(queueCapacity);
    events.resize(queueCapacity);
    return Result::Ok;
}
}
