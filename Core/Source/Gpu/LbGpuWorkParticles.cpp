// A step of GPU particle systems as work lists (#574; docs/design/gpu-particles.md, gpu-children.md, gpu-event-spawn.md, GpuParticle.lsl).
#include "LbGpuWorkBuild.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"

namespace liberafx::gpu_work {
namespace gpu_work_detail {

enum ParticleKernel : std::uint32_t { SimulateKernel, ClearEventsKernel, PrepareSpawnKernel };
enum ParticleSlot : std::uint32_t { ParticlesSlot, RegistersSlot, InstructionsSlot, WorldFieldSlot, EventsSlot, FieldMappingsSlot,
    InstancesSlot, SamplerSlot, TextureSlot, SpawnStateSlot = TextureSlot + kLbStepTextures, ParticleSlots };
// In the order they run; the constraint solver may stand between Spawn and Update.
enum ParticleStepNumber : std::uint32_t { RememberStep, PrepareStep, SpawnStep, UpdateStep };

// GpuParticle.shader.json: the constants in its order.
struct ParticleConstants {
    std::uint32_t capacity, spawnStart, spawnCount;
    float deltaTime, time;
    std::uint32_t emitterSeed, spawnTotal, worldFieldWords, spawnRange, remember, qualityTier, particleBase;
    float emitterPosition[4], emitterRows[4][4];
};
static_assert(sizeof(ParticleConstants) == 128 && offsetof(ParticleConstants, emitterPosition) == 48);

// The rows of one slot of a batch (GpuParticle.lsl, Instances mode).
struct ParticleInstance {
    std::uint32_t spawnStart, spawnCount, spawnTotal, emitterSeed;
    float deltaTime, time;
    std::uint32_t qualityTier;
    float active;
    float emitterPosition[4], emitterRows[4][4];
    std::uint32_t fieldMappings, firstThread, reserved[2]; // firstThread: gpu_batch::assignSpawnThreads
};
static_assert(sizeof(ParticleInstance) == gpu_batch::kLbInstanceRows * 16);

constexpr auto kLbMappingBytes = std::size_t{gpu_batch::kLbFieldMappingRows} * 16;

// A step's births as a range of the ring: the shader reads it modulo the capacity, so ids run on across the wrap.
struct SpawnRange { std::uint32_t start = 0, count = 0; };
inline auto rangeOf(const ParticleStepInput& step, std::uint32_t capacity) noexcept -> SpawnRange
{
    const auto count = std::min(step.spawnCount, capacity);
    return {step.spawnStart % capacity, count}; // without births too: the place of a particle follows from it (#562)
}

// What Spawn and Update share. A buffer that the caller has not is one element of zeros.
struct ParticleBindings {
    std::uint32_t bound[ParticleSlots];

    ParticleBindings(Builder& builder, const ParticleStepBuffers& buffers)
    {
        constexpr auto module = Module::Particles;
        const auto standIn = [&](std::uint32_t stride, std::uint32_t count, std::uint32_t slot)
        {
            const auto index = made(builder, stride, count, module, slot);
            builder.resources[index].clear = 1;
            return index;
        };
        bound[ParticlesSlot] = given(builder, buffers.particles, module, ParticlesSlot);
        bound[RegistersSlot] = buffers.registers != kLbUnbound ? given(builder, buffers.registers, module, RegistersSlot) : kLbUnbound;
        bound[InstructionsSlot] = kLbUnbound;
        bound[WorldFieldSlot] = given(builder, buffers.worldFields, module, WorldFieldSlot);
        bound[EventsSlot] = buffers.events != kLbUnbound ? given(builder, buffers.events, module, EventsSlot)
            : standIn(gpu::kLbGpuParticleRowBytes, gpu::kLbGpuFullParticleRows, EventsSlot);
        bound[FieldMappingsSlot] = bound[InstancesSlot] = kLbUnbound;
        bound[SamplerSlot] = kLbUnbound;
        for (auto index = 0u; index < kLbStepTextures; ++index)
        {
            bound[TextureSlot + index] = given(builder, buffers.textures[index], module, TextureSlot + index);
            builder.resources[bound[TextureSlot + index]].kind = kLbTexture;
        }
        bound[SpawnStateSlot] = buffers.spawnState != kLbUnbound ? given(builder, buffers.spawnState, module, SpawnStateSlot)
            : standIn(4, gpu::event_spawn::kLbEventSpawnStateWords, SpawnStateSlot);
    }

    void add(Builder& builder, std::uint32_t kernel, std::uint32_t step, const ParticleConstants& constants, std::uint32_t groups) const
    {
        const auto first = static_cast<std::uint32_t>(builder.bindings.size());
        builder.bindings.insert(builder.bindings.end(), bound, bound + ParticleSlots);
        addDispatch(builder, Module::Particles, kernel, Stage::None, step, first, append(builder.data, &constants, sizeof constants), sizeof constants,
            groups);
    }

    // #562: what the packets read of other particles, before anything changes them. Both packets keep an attribute in the same word.
    void remember(Builder& builder, const ParticleStepBuffers& buffers, std::uint32_t stages, ParticleConstants constants, std::uint32_t groups)
    {
        constants.remember = 1;
        for (auto stage = 0u; stage < 2; ++stage)
        {
            if ((stages >> stage & 1u) == 0) continue;
            bound[InstructionsSlot] = given(builder, stage == 0 ? buffers.spawnProgram : buffers.updateProgram, Module::Particles, InstructionsSlot);
            add(builder, SimulateKernel, RememberStep, constants, groups);
        }
    }
};

// A buffer with its contents, which the caller writes. The pointer is good until the builder grows again.
inline auto filled(Builder& builder, std::uint32_t count, std::uint32_t slot, std::uint8_t*& contents) -> std::uint32_t
{
    const auto index = made(builder, 16, count, Module::Particles, slot);
    const auto offset = builder.data.size();
    builder.data.resize(offset + std::size_t{count} * 16);
    contents = builder.data.data() + offset;
    std::memset(contents, 0, std::size_t{count} * 16);
    builder.resources[index].dataOffset = static_cast<std::uint32_t>(offset);
    builder.resources[index].dataSize = count * 16;
    return index;
}

} // namespace gpu_work_detail

using namespace gpu_work_detail;

void addEventsClear(Builder& builder, std::uint32_t events, std::uint32_t copies)
{
    if (copies == 0) return;
    const auto first = static_cast<std::uint32_t>(builder.bindings.size());
    builder.bindings.insert(builder.bindings.end(), ParticleSlots, kLbUnbound);
    builder.bindings[first + EventsSlot] = given(builder, events, Module::Particles, EventsSlot);
    auto constants = ParticleConstants{};
    constants.capacity = (copies + 1) / 2; // the kernel clears two copies for each
    addDispatch(builder, Module::Particles, ClearEventsKernel, Stage::None, PrepareStep, first, append(builder.data, &constants, sizeof constants),
        sizeof constants, groupsFor(copies));
}

auto addParticleStep(Builder& builder, const ParticleStepInput& input, const ParticleStepBuffers& buffers, ParticleStepPart part) -> ParticleStepResources
{
    if (input.capacity == 0) return {};
    auto bindings = ParticleBindings(builder, buffers);
    auto& bound = bindings.bound;
    if (input.clearEvents != 0 && buffers.events != kLbUnbound) builder.resources[bound[EventsSlot]].clear = 1;
    if (buffers.fieldMappings != kLbUnbound) bound[FieldMappingsSlot] = given(builder, buffers.fieldMappings, Module::Particles, FieldMappingsSlot);
    else
    {
        std::uint8_t* rows = nullptr;
        bound[FieldMappingsSlot] = filled(builder, gpu_batch::kLbFieldMappingRows, FieldMappingsSlot, rows);
        if (input.fieldMappings) std::memcpy(rows, input.fieldMappings, kLbMappingBytes);
    }
    bound[InstancesSlot] = bound[FieldMappingsSlot]; // not read by one system
    const auto result = ParticleStepResources{bound[EventsSlot], bound[SpawnStateSlot], bound[FieldMappingsSlot]};

    const auto range = rangeOf(input, input.capacity);
    auto constants = ParticleConstants{input.capacity, range.start, range.count, input.deltaTime, input.time, input.emitterSeed, input.spawnTotal,
        input.worldFieldWords, 0, 0, input.qualityTier, input.particleBase, {}, {}};
    std::memcpy(constants.emitterPosition, input.emitterPosition, sizeof input.emitterPosition);
    std::memcpy(constants.emitterRows, input.emitterRows, sizeof input.emitterRows);
    const auto full = groupsFor(input.capacity); // one thread a slot
    if (part != ParticleStepPart::Update)
    {
        bindings.remember(builder, buffers, input.remembers, constants, full);
        bound[InstructionsSlot] = given(builder, buffers.spawnProgram, Module::Particles, InstructionsSlot);
        if (input.eventSpawn != 0)
        {
            // #212: the GPU decides the range; the host's count goes to the kernel that does, with the flag that takes the events.
            auto prepare = constants;
            prepare.spawnStart = input.spawnStart;
            prepare.spawnCount = input.spawnCount | (input.takeEvents != 0 ? gpu::event_spawn::kLbEventSpawnTakeEvents : 0u);
            bindings.add(builder, PrepareSpawnKernel, PrepareStep, prepare, 1);
            auto spawn = constants;
            spawn.spawnStart = input.spawnStart;
            spawn.spawnCount = gpu::event_spawn::kLbEventSpawnFromState;
            bindings.add(builder, SimulateKernel, SpawnStep, spawn, full);
        }
        else if (range.count != 0)
        {
            // #309: one thread a spawn.
            auto spawn = constants;
            if (input.spawnPerSlot == 0) spawn.spawnRange = gpu_batch::kLbSpawnRangePass;
            bindings.add(builder, SimulateKernel, SpawnStep, spawn,
                input.spawnPerSlot != 0 ? full : groupsFor(gpu_batch::spawnThreads(range.count, input.capacity)));
        }
    }
    if (part != ParticleStepPart::Spawn)
    {
        // #437: Update knows this step's births by the same range as Spawn, also by one that the GPU decided (#502).
        bound[InstructionsSlot] = given(builder, buffers.updateProgram, Module::Particles, InstructionsSlot);
        if (input.eventSpawn != 0)
        {
            constants.spawnStart = input.spawnStart % input.capacity;
            constants.spawnCount = gpu::event_spawn::kLbEventSpawnFromState;
        }
        bindings.add(builder, SimulateKernel, UpdateStep, constants, full);
    }
    return result;
}

void addParticleBatch(Builder& builder, const ParticleBatchInput& input, const ParticleStepBuffers& buffers)
{
    if (input.capacity == 0 || input.memberCount == 0 || !input.members) return;
    const auto first = input.members[0].slot;
    const auto slots = input.members[input.memberCount - 1].slot - first + 1;
    auto bindings = ParticleBindings(builder, buffers);
    auto& bound = bindings.bound;
    if (bound[RegistersSlot] == kLbUnbound)
        bound[RegistersSlot] = made(builder, 4, std::max(slots * input.capacity * input.registerWords, 1u), Module::Particles, RegistersSlot);

    // Spawn and Update read the same rows. A slot without a step keeps zeros, so the shader leaves it alone.
    std::uint8_t* contents = nullptr;
    bound[InstancesSlot] = filled(builder, slots * gpu_batch::kLbInstanceRows, InstancesSlot, contents);
    for (auto index = 0u; index < input.memberCount; ++index)
    {
        const auto& member = input.members[index];
        const auto slot = member.slot - first;
        const auto range = rangeOf(*member.step, input.capacity);
        auto row = ParticleInstance{range.start, range.count, member.step->spawnTotal, member.step->emitterSeed, member.step->deltaTime,
            member.step->time, member.step->qualityTier, 1.0f, {}, {}, slot * gpu_batch::kLbFieldMappingRows, 0, {}};
        std::memcpy(row.emitterPosition, member.step->emitterPosition, sizeof member.step->emitterPosition);
        std::memcpy(row.emitterRows, member.step->emitterRows, sizeof member.step->emitterRows);
        std::memcpy(contents + slot * sizeof row, &row, sizeof row);
    }
    const auto spawnThreads = gpu_batch::assignSpawnThreads(contents, slots, input.capacity);
    bound[FieldMappingsSlot] = filled(builder, slots * gpu_batch::kLbFieldMappingRows, FieldMappingsSlot, contents);
    for (auto index = 0u; index < input.memberCount; ++index)
        if (const auto* rows = input.members[index].step->fieldMappings)
            std::memcpy(contents + (input.members[index].slot - first) * kLbMappingBytes, rows, kLbMappingBytes);

    auto constants = ParticleConstants{};
    constants.capacity = input.capacity;
    constants.spawnStart = slots;
    constants.spawnCount = gpu_batch::kLbBatchedSpawnCount;
    constants.particleBase = first * input.capacity;
    const auto full = groupsFor(slots * input.capacity);
    bindings.remember(builder, buffers, input.members[0].step->remembers, constants, full); // one program: all read the same
    if (spawnThreads != 0)
    {
        auto spawn = constants;
        if (input.spawnPerSlot == 0) spawn.spawnRange = gpu_batch::kLbSpawnRangePass;
        bound[InstructionsSlot] = given(builder, buffers.spawnProgram, Module::Particles, InstructionsSlot);
        bindings.add(builder, SimulateKernel, SpawnStep, spawn, input.spawnPerSlot != 0 ? full : groupsFor(spawnThreads));
    }
    bound[InstructionsSlot] = given(builder, buffers.updateProgram, Module::Particles, InstructionsSlot);
    bindings.add(builder, SimulateKernel, UpdateStep, constants, full);
}

void PooledSteps::add(Builder& builder, const PooledWork* items, std::uint32_t count)
{
    order_.clear();
    chunks_.clear();
    for (auto index = 0u; index < count; ++index)
    {
        const auto& item = items[index];
        auto entry = gpu_batch::StepEntry{};
        entry.system = std::uint64_t{item.chunk} << 32 | item.slot; // a slot has one system
        entry.step = item.kind == static_cast<std::uint32_t>(PooledKind::Step);
        entry.place = {0, item.chunk, item.slot};
        std::copy_n(item.shows, kLbStepTextures, entry.textures.begin());
        order_.add(entry);
    }
    auto number = 0u;
    for (const auto& run : order_.plan())
    {
        const auto* entries = order_.entries().data() + run.first;
        const auto& first = items[entries[0]];
        const auto resources = builder.resources.size(), dispatches = builder.dispatches.size();
        builder.owner = first.owner;
        auto known = std::find_if(chunks_.begin(), chunks_.end(), [&](const Chunk& each) { return each.chunk == first.chunk; });
        if (known == chunks_.end()) known = chunks_.insert(chunks_.end(), {first.chunk, kLbUnbound, 0});
        if (first.kind != static_cast<std::uint32_t>(PooledKind::Step))
        {
            auto input = ParticleBlendInput{};
            input.capacity = first.step.capacity;
            input.particleBase = first.slot * first.step.capacity;
            input.particleLayout = first.particleLayout;
            input.alpha = first.kind == static_cast<std::uint32_t>(PooledKind::Blend) ? first.alpha : 1.0f;
            addParticleBlend(builder, input, first.buffers.particles, input.alpha < 1.0f ? first.previous : first.buffers.particles, first.drawn);
        }
        else
        {
            // One scratch for all steps of a chunk: they run one after the other.
            if (known->registers == kLbUnbound)
                known->registers = made(builder, 4, std::max(first.slots * first.step.capacity * first.registerWords, 1u), Module::Particles, RegistersSlot);
            auto buffers = first.buffers;
            buffers.registers = inList(known->registers);
            buffers.fieldMappings = kLbUnbound;
            if (run.batch)
            {
                members_.clear();
                for (auto index = 0u; index < run.count; ++index) members_.push_back({items[entries[index]].slot, &items[entries[index]].step});
                auto batch = ParticleBatchInput{};
                batch.capacity = first.step.capacity;
                batch.registerWords = first.registerWords;
                batch.spawnPerSlot = first.step.spawnPerSlot;
                batch.memberCount = run.count;
                batch.members = members_.data();
                addParticleBatch(builder, batch, buffers);
            }
            else
            {
                auto step = first.step;
                step.particleBase = first.slot * step.capacity;
                addParticleStep(builder, step, buffers);
            }
        }
        // Only steps make buffers, and only they count: a buffer keeps its name in a frame without a copy, above all the registers of the
        // first step, which are large.
        if (first.kind == static_cast<std::uint32_t>(PooledKind::Step))
        {
            for (auto index = resources; index < builder.resources.size(); ++index) builder.resources[index].number = known->made;
            ++known->made;
        }
        // Runs read what the ones before them wrote, so none shares a step with another.
        for (auto index = dispatches; index < builder.dispatches.size(); ++index) builder.dispatches[index].step += number * 8;
        ++number;
    }
}

} // namespace liberafx::gpu_work
