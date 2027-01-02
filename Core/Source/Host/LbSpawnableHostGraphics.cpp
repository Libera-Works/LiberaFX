// What a host has for the graphics card: the frame of its GPU systems (LbGpuFrame.h), and, for a run without a graphics device (#390), what
// the CPU side of an effect would read from the GPU.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"
#include "liberafx/engine/Gpu/LbGpuFrame.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"
#include "liberafx/engine/Host/LbEffectMemory.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::noGraphicsWarning() const -> std::string
{
    auto particles = false, fluids = false, grids = false, points = false, depth = false;
    const auto world = [&](const CpuParticleWorld* cpu) {
        depth = depth || (cpu && cpu->usesSceneDepth());
        points = points || (cpu && cpu->readsGpuPointSets());
    };
    const auto scope = [&](const std::vector<std::uint8_t>& gpu, const std::vector<std::uint8_t>& render) {
        if (gpu.empty()) return;
        auto payload = gpu_payload::ScopePayload{};
        const auto source = gpu_payload::ScopeSource{gpu.data(), gpu.size(), render.data(), render.size()};
        if (gpu_payload::readGpuPayload(source, payload) != Result::Ok) return; // nothing of it runs here
        for (const auto& program : payload.programs)
        {
            particles = particles || program.fieldSource;
            grids = grids || !program.particleFields.empty();
        }
        for (const auto& fluid : payload.fluids2D) fluids = fluids || !fluid.field.tags.empty();
        for (const auto& fluid : payload.fluids3D)
        {
            particles = particles || fluid.fieldSource;
            fluids = fluids || !fluid.field.tags.empty();
        }
    };
    const auto& data = package();
    scope(data.rootGpuBlock, data.rootRenderConfiguration);
    for (const auto& entry : data.templates) scope(entry.gpuBlock, entry.renderConfiguration);
    world(impl_->cpuParticles.get());
    for (const auto& state : impl_->templates) world(state->cpuDescriptorWorld.get());
    auto text = std::string{};
    const auto add = [&](bool used, const char* name) {
        if (used) text += (text.empty() ? "" : ", ") + std::string{name};
    };
    add(particles, "World Field of GPU particles or Fluid 3D");
    add(fluids, "Fluid Field");
    add(grids, "Particle Field of GPU particles");
    add(points, "Point Set of GPU particles");
    add(depth, "Scene Depth");
    if (text.empty()) return text;
    text = "There is no graphics device, so these values from the GPU stay empty: " + text + ".";
    auto names = std::vector<std::string>{};
    const auto output = [&](std::uint8_t kind, const std::string& name) {
        const auto sent = kind == static_cast<std::uint8_t>(NamedIoKind::OutputSignal) || kind == static_cast<std::uint8_t>(NamedIoKind::OutputProperty);
        if (sent && !name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    };
    for (const auto& port : data.gameIoPorts) output(port.kind, port.name);
    for (const auto& state : impl_->templates)
    {
        auto port = ProgramGameIoPort{};
        for (auto index = std::size_t{}; state->program.gameIoPort(index, port); ++index) output(port.kind, port.name);
    }
    if (names.empty()) return text;
    text += " An output that depends on them sends 0 or \"no hit\". The outputs of this effect: ";
    for (const auto& name : names) text += (&name == &names.front() ? "" : ", ") + name;
    return text + ".";
}


// ---- The frame of the GPU systems (docs/design/foundation-2.md section 2.2, step F2) ----

namespace spawnable_host_detail {
// The computer has none left: not the limit of an effect. The text itself may find no room.
void outOfMemory(const char* what, std::string_view effect, std::string* why) noexcept
{
    if (!why) return;
    try
    {
        *why = std::string("The computer has no memory left for ") + what;
        if (!effect.empty()) *why += " '" + std::string(effect) + "'";
        *why += ". Close other programs, or play fewer effects at once.";
    }
    catch (const std::bad_alloc&) { why->clear(); }
}

// A call that the engine must not make: said as well, or a wrong plugin draws nothing and nobody knows why.
static auto wrongCall(const char* text, Result result, std::string* why) noexcept -> Result
{
    if (!why) return result;
    try { *why = text; }
    catch (const std::bad_alloc&) { why->clear(); }
    return result;
}
} // namespace spawnable_host_detail

// What an engine let go of counts no longer. The order of the others stays. hold: they stay alive until the frame is made.
void SpawnableHost::Impl::sweepGpuSystems(bool hold) noexcept
{
    auto kept = std::size_t{};
    for (auto index = std::size_t{}; index < gpuSystems.size(); ++index)
    {
        auto& entry = gpuSystems[index];
        auto held = entry.system.lock();
        if (!held)
        {
            graphicsMemory->release(entry.bytes);
            continue;
        }
        if (hold) entry.held = std::move(held);
        if (kept != index) gpuSystems[kept] = std::move(entry);
        ++kept;
    }
    gpuSystems.resize(kept);
}

auto SpawnableHost::addGpuSystem(const std::shared_ptr<gpu::GpuSystem>& system, const SpawnableScope& scope, std::string_view effect, std::string* why) -> Result
{
    auto& host = *impl_;
    if (why) why->clear();
    if (!system || !validScope(scope)) return wrongCall("A GPU system needs a program of its payload and a scope that can be.", Result::InvalidArgument, why);
    if (host.operationActive) return wrongCall("A GPU system cannot be added inside an advance.", Result::Busy, why);
    const auto* own = &host.packageData.rootGpuBlock;
    if (scope.kind == SpawnableScopeKind::Instance)
    {
        const auto state = host.findTemplate(scope.containerId);
        if (!state || !host.findInstance(*state, scope.instanceId)) return wrongCall("The scope of the GPU system is over.", Result::InvalidHandle, why);
        own = &state->data->gpuBlock;
    }
    if (const auto& from = *system->payload_; from.package)
    {
        // Mostly the same object. Another plan of the same package is as good.
        const auto& block = from.scope ? from.package->templates[from.scope - 1].gpuBlock : from.package->rootGpuBlock;
        if (&block != own && block != *own) return wrongCall("The payload of the GPU system is that of another scope or effect.", Result::InvalidArgument, why);
    }
    for (const auto& known : host.gpuSystems)
        if (known.system.lock() == system) return wrongCall("The effect has this GPU system already.", Result::InvalidArgument, why);
    try
    {
        if (!fitsEffectMemory(host.graphicsMemory->held(), system->bytes())) host.sweepGpuSystems(false);
        if (!fitsEffectMemory(host.graphicsMemory->held(), system->bytes()))
        {
            if (why) *why = effectMemoryRefusal(effect, host.graphicsMemory->held(), system->bytes());
            return Result::InsufficientWork;
        }
        auto entry = Impl::GpuSystemEntry{};
        entry.system = system;
        entry.scope = scope;
        entry.bytes = system->bytes();
        entry.order = system->order_;
        const auto place = std::upper_bound(host.gpuSystems.begin(), host.gpuSystems.end(), entry.order,
            [](std::uint32_t order, const Impl::GpuSystemEntry& other) { return order < other.order; });
        host.gpuSystems.insert(place, std::move(entry));
    }
    catch (const std::bad_alloc&)
    {
        outOfMemory("a GPU system of the effect", effect, why);
        return Result::InsufficientWork;
    }
    host.graphicsMemory->add(system->bytes());
    return Result::Ok;
}

auto SpawnableHost::takeGraphicsMemory(std::uint64_t bytes, std::uint64_t resource, std::string_view effect, std::string* why) -> EffectMemoryShare
{
    auto& host = *impl_;
    if (why) why->clear();
    auto share = EffectMemoryShare::take(host.graphicsMemory, bytes, resource);
    if (share) return share;
    host.sweepGpuSystems(false); // what an engine let go of counts no longer
    share = EffectMemoryShare::take(host.graphicsMemory, bytes, resource);
    if (!share && why) *why = effectMemoryRefusal(effect, host.graphicsMemory->held(), bytes);
    return share;
}

auto SpawnableHost::graphicsMemory() const noexcept -> std::uint64_t
{
    impl_->sweepGpuSystems(false);
    return impl_->graphicsMemory->held();
}

// One host's part of a frame.
struct SpawnableHost::Impl::GpuFrameMaker final {
    static constexpr std::int64_t kLbNow = -1; // not a recorded step: the values as they are
    using Entry = GpuSystemEntry;

    SpawnableHost& api;
    Impl& host;
    gpu::GpuFrames::Frame& frame;
    const LiberaGpuFrameInput& input;
    std::string* why;
    double now = host.rootScope.age;
    std::uint32_t steps = api.fixedStepInfo().stepsLastAdvance; // recorded: of a fixed step or an Effect Warmup
    bool fixed = host.packageData.fixedStepRate != 0;
    bool blends = fixed && api.renderInterpolation();
    // Where this host begins in the frame.
    const std::size_t firstSystem = frame.systems.size(), firstStep = frame.steps.size(), firstView = frame.views.size();
    static constexpr std::uint32_t kLbNone = 0xffffffffu;
    std::uint32_t rootIndex = kLbNone;

    auto fail(const char* what, const Entry& entry, Result result = Result::InvalidArgument) -> Result
    {
        if (!why) return result;
        static constexpr char digits[] = "0123456789abcdef";
        *why = std::string(what) + " GPU system ";
        for (const auto byte : entry.held->node())
        {
            *why += digits[byte >> 4];
            *why += digits[byte & 15];
        }
        return result;
    }

    auto read(const Entry& entry, const gpu_payload::Id& node, std::int64_t step, double out[4], std::uint8_t& width) const -> bool
    {
        const auto result = step >= 0 ? api.fixedStepValue(entry.scope, node.data(), static_cast<std::uint32_t>(step), out, width) :
            entry.scope.kind == SpawnableScopeKind::Effect ? api.rootValue(node.data(), out, width) :
            api.childValue(entry.scope.containerId, entry.scope.instanceId, node.data(), out, width);
        return result == Result::Ok;
    }

    template <typename Number, std::size_t Count>
    auto readRows(const Entry& entry, const std::array<gpu_payload::Id, Count>& nodes, std::int64_t step, Number* out) const -> bool
    {
        for (const auto& node : nodes)
        {
            double row[4]{};
            auto width = std::uint8_t{};
            if (!read(entry, node, step, row, width) || width != 4) return false;
            for (const auto value : row)
            {
                if (!std::isfinite(static_cast<float>(value))) return false;
                *out++ = static_cast<Number>(value);
            }
        }
        return true;
    }

    auto start(const Entry& entry) const -> double
    {
        if (entry.scope.kind == SpawnableScopeKind::Effect) return 0;
        const auto state = host.findTemplate(entry.scope.containerId);
        const auto instance = state ? host.findInstance(*state, entry.scope.instanceId) : nullptr;
        return instance ? instance->start : now;
    }

    // #515: GpuSystem::now_.until is the time of the system's scope, which is behind the host's after a pause.
    auto ownTime(const Entry& entry, double at) const noexcept -> double { return PausedGroups::contentTime(host.pauseOf(entry.scope), at); }
    auto until(const Entry& entry) const noexcept -> double
    {
        const auto own = entry.held->now_.until;
        const auto* const pause = own < 0 ? nullptr : host.pauseOf(entry.scope);
        return pause ? host.pauses->hostTime(pause->scopeTag, own) : own;
    }

    // Its scope in the frame; a scope is written once, with the first of its systems.
    auto scopeOf(const Entry& entry) -> std::uint32_t
    {
        const auto root = entry.scope.kind == SpawnableScopeKind::Effect;
        const auto state = root ? nullptr : host.findTemplate(entry.scope.containerId);
        const auto instance = state ? host.findInstance(*state, entry.scope.instanceId) : nullptr;
        const auto over = root ? host.rootScope.forced : !instance;
        if (root && rootIndex != kLbNone) return rootIndex;
        if (instance && instance->gpuFrame == host.gpuFrames) return instance->gpuFrameScope;
        auto record = LiberaGpuFrameScope{};
        std::copy_n(entry.scope.containerId, 16, record.containerId);
        record.instanceId = root ? 0 : entry.scope.instanceId;
        record.views = static_cast<std::uint32_t>(firstView);
        record.viewCount = std::max(input.cameraCount, 1u);
        const auto finish = api.finishState();
        record.finishTime = finish.shaderTime();
        record.finishProgress = finish.shaderProgress();
        auto clock = ScopeClock{};
        if (!over && api.scopeClock(entry.scope, clock) == Result::Ok)
        {
            clock.shared(record.clock);
            record.time = static_cast<float>(clock.age);
        }
        // #515: what has come to rest is drawn as its last step left it, not between two steps.
        record.blend = !blends ? -1.0f : api.scopePause(entry.scope).picture != 0 ? 1.0f : static_cast<float>(api.renderBlend());
        const auto given = api.hostQuality();
        if (given.availability == HostQualityAvailability::Known) record.qualityTier = static_cast<std::uint32_t>(given.tier) + 1u;
        record.over = over ? 1u : 0u;
        frame.scopes.push_back(record);
        const auto index = static_cast<std::uint32_t>(frame.scopes.size() - 1);
        if (root) rootIndex = index;
        if (instance)
        {
            instance->gpuFrame = host.gpuFrames;
            instance->gpuFrameScope = index;
        }
        return index;
    }

    // What drawing needs, from the values as they are now; a stopped system and one without a step have it, too.
    auto system(Entry& entry) -> Result
    {
        auto& gpu = *entry.held;
        const auto scope = scopeOf(entry);
        entry.index = static_cast<std::uint32_t>(frame.systems.size());
        auto record = LiberaGpuFrameSystem{};
        record.user = gpu.user_;
        record.kind = static_cast<std::uint32_t>(gpu.kind_);
        record.scope = scope;
        std::copy(gpu::kLbGpuIdentityRows.begin(), gpu::kLbGpuIdentityRows.end(), record.draw);
        record.topologies = static_cast<std::uint32_t>(frame.topologies.size());
        const auto over = frame.scopes[scope].over != 0;
        record.time = static_cast<float>(std::max(0.0, now - start(entry)));
        if (!over && *gpu.drawMatrix_ && !readRows(entry, **gpu.drawMatrix_, kLbNow, record.draw))
            return fail("The Draw Matrix is not four rows of finite numbers.", entry);
        if (gpu.program_)
            for (const auto& draw : gpu.program_->topologyDraws)
            {
                auto topology = LiberaGpuFrameTopology{};
                topology.width = draw.width;
                std::copy(draw.tint.begin(), draw.tint.end(), topology.tint);
                double own[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                if (!over && draw.drawMatrix && !readRows(entry, *draw.drawMatrix, kLbNow, own))
                    return fail("The Draw Matrix of a ribbon is not four rows of finite numbers.", entry);
                if (!over && draw.look) // #562
                {
                    double width[4]{}, tint[4]{};
                    auto lanes = std::uint8_t{}, colours = std::uint8_t{};
                    if (!read(entry, (*draw.look)[0], kLbNow, width, lanes) || !read(entry, (*draw.look)[1], kLbNow, tint, colours) || lanes != 1 ||
                        colours != 4 || !(width[0] >= 0) || !std::isfinite(static_cast<float>(width[0])) ||
                        !std::all_of(tint, tint + 4, [](double value) { return std::isfinite(static_cast<float>(value)); }))
                        return fail("The Width of a ribbon needs a number of 0 or more, and its Tint finite numbers.", entry);
                    topology.width = static_cast<float>(width[0]);
                    for (auto lane = 0u; lane < 4u; ++lane) topology.tint[lane] = static_cast<float>(tint[lane]);
                }
                for (auto row = 0u; row < 3u; ++row)
                    for (auto column = 0u; column < 4u; ++column)
                    {
                        auto value = column == 3 ? own[row * 4 + 3] : 0.0;
                        for (auto k = 0u; k < 3u; ++k)
                            value += own[row * 4 + k] * (draw.direct ? (k == column ? 1.0 : 0.0) : double{record.draw[k * 4 + column]}); // #286
                        topology.pointsToEffect[row * 4 + column] = static_cast<float>(value);
                    }
                frame.topologies.push_back(topology);
            }
        record.topologyCount = static_cast<std::uint32_t>(frame.topologies.size()) - record.topologies;
        const auto stopped = !over && api.gpuSystemStopped(entry.scope.kind == SpawnableScopeKind::Effect ? nullptr : entry.scope.containerId, gpu.node().data());
        if (stopped || over) record.flags |= LIBERA_GPU_FRAME_STOPPED;
        if (stopped && !gpu.now_.stopped) record.flags |= LIBERA_GPU_FRAME_CLEAR;
        frame.systems.push_back(record);
        // #231: its particles go once, its time and the count of its births go on. Neither the time nor its bursts are made up for.
        if (stopped)
        {
            if (!gpu.now_.stopped) gpu.now_.births.stop();
            gpu.now_.emitter.reset(); // the way of the emitter during the stop is nobody's: a birth that inherits its speed would shoot away
            gpu.now_.until = ownTime(entry, now);
        }
        gpu.now_.stopped = stopped;
        return stopped && gpu.program_ ? bursts(entry, kLbNow, false) : Result::Ok;
    }

    auto bursts(Entry& entry, std::int64_t step, bool keep) -> Result
    {
        const auto& trigger = entry.held->program_->burstTrigger;
        if (!trigger) return Result::Ok;
        double count[4]{}, each[4]{};
        auto width = std::uint8_t{};
        if (!read(entry, trigger->countNode, step, count, width) || width < 1 || !read(entry, trigger->valueNode, step, each, width) || width < 1)
            return fail("The bursts could not be read.", entry);
        const auto births = api.gpuBirths(true, container(entry), trigger->valueNode.data(), each[0]);
        entry.held->burst(count[0], births, keep);
        return Result::Ok;
    }

    static auto container(const Entry& entry) noexcept -> const std::uint8_t*
    {
        return entry.scope.kind == SpawnableScopeKind::Effect ? nullptr : entry.scope.containerId;
    }

    // What the system does in the step (Entry::ran, runs); a frame without recorded steps is one step up to now.
    auto plan(Entry& entry, std::int64_t step) -> Result
    {
        auto& gpu = *entry.held;
        entry.ran = {};
        entry.runs = false;
        if (input.onlyDraw || (frame.systems[entry.index].flags & LIBERA_GPU_FRAME_STOPPED) != 0) return Result::Ok;
        if (step >= 0)
        {
            if (const auto result = api.gpuStep(entry.scope, static_cast<std::uint32_t>(step), entry.ran); result != Result::Ok)
                return fail("A step of the advance could not be read.", entry, result);
            entry.ran.runs = entry.ran.runs && entry.ran.time > until(entry) && (gpu.program_ || entry.ran.fluids);
            if (!entry.ran.runs) return Result::Ok;
        }
        else
        {
            const auto began = start(entry);
            // One that is new steps as far as its scope moved in this advance. Between two fixed steps nothing moves.
            const auto last = until(entry);
            const auto moved = fixed ? 0.0 : last < 0 ? std::min(host.frameDelta, now - began) : now - std::max(last, began);
            entry.ran = {now, std::max(moved, 0.0), 0, true, false, true};
            auto window = host::EmissionWindow{};
            if (const auto result = host::scopeEmissionWindow(api, entry.scope, now - entry.ran.delta, began, now, window); result != Result::Ok)
                return fail("The end of the emission could not be read.", entry, result);
            entry.ran.emissionOpen = window.open;
            entry.ran.emissionSeconds = window.seconds;
        }
        entry.runs = gpu.runs(entry.ran.delta);
        return Result::Ok;
    }

    auto words(Entry& entry, std::int64_t step, LiberaGpuFrameStep& out) -> Result
    {
        const std::uint32_t* from = nullptr;
        auto count = std::size_t{};
        if (!entry.held->readsFields_) return Result::Ok;
        const auto result = api.worldFieldGpuData(entry.scope, step, from, count);
        if (result != Result::Ok && result != Result::InvalidHandle) return fail("The World Fields could not be read.", entry, result);
        if (result != Result::Ok || count == 0) return Result::Ok;
        if (entry.words != from) // steps with the same Fields share them
        {
            const auto first = frame.words.size();
            frame.words.insert(frame.words.end(), from, from + count);
            auto* block = frame.words.data() + first;
            // #92: particles read them in their simulation space. A fluid stands in effect space already.
            double matrix[16]{};
            for (auto lane = 0u; lane < 16u; ++lane)
                matrix[lane] = entry.held->program_ ? frame.systems[entry.index].draw[lane] : gpu::kLbGpuIdentityRows[lane];
            // The numbers are finite (readRows), so without an inverse it is scaled to nothing, which is a way to hide it: it steps on.
            if (!world_field_pack::setConsumerMatrix(block, count, matrix)) world_field_pack::hideFields(block, count);
            const auto tail = count > point_set::kLbGpuTailWord ? block[point_set::kLbGpuTailWord] : 0u;
            entry.words = from;
            entry.wordsAt = {static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(count),
                tail != 0 && tail < count ? tail : static_cast<std::uint32_t>(count), static_cast<std::uint32_t>(world_field_pack::blockWords(block, count))};
        }
        out.worldFields = entry.wordsAt[0];
        out.worldFieldWords = entry.wordsAt[1];
        out.worldFieldUpload = entry.wordsAt[2];
        out.values.worldFieldWords = entry.wordsAt[3]; // #455: with the places of the grids
        return Result::Ok;
    }

    auto step(Entry& entry, std::int64_t number, std::uint32_t round) -> Result
    {
        auto& gpu = *entry.held;
        const auto& ran = entry.ran;
        auto rate = 0.0;
        if (gpu.program_)
        {
            // Bursts of a pause wait for its next step; what waits when the emission ends is dropped.
            if (!ran.emissionOpen) gpu.now_.births.clearBurst();
            else if (const auto result = bursts(entry, number, true); result != Result::Ok) return result;
            if (ran.emissionOpen && gpu.program_->dynamicSpawnRate)
            {
                double value[4]{};
                auto width = std::uint8_t{};
                if (!read(entry, gpu.program_->spawnRateSource, number, value, width) || gpu.program_->spawnRateComponent >= width)
                    return fail("The Spawn Rate could not be read.", entry);
                rate = api.gpuBirths(false, container(entry), gpu.program_->spawnRateSource.data(), value[gpu.program_->spawnRateComponent]);
            }
            else if (ran.emissionOpen) rate = gpu.program_->spawnRate.value_or(0);
        }
        if (!entry.runs) return Result::Ok;
        auto record = LiberaGpuFrameStep{};
        record.system = entry.index;
        record.round = round;
        if (gpu.publishes_) record.flags |= LIBERA_GPU_FRAME_SNAPSHOT;
        auto& values = record.values;
        values.structSize = sizeof values;
        values.deltaTime = static_cast<float>(ran.delta);
        values.time = static_cast<float>(std::max(0.0, ran.time - start(entry)));
        values.qualityTier = frame.scopes[frame.systems[entry.index].scope].qualityTier;
        if (const auto result = words(entry, number, record); result != Result::Ok) return result;
        if (!gpu.program_) values.emitterSeed = scopeSeed(entry); // #399: of the points that its water throws
        else if (const auto result = particles(entry, number, rate, record); result != Result::Ok) return result;
        frame.steps.push_back(record);
        ++frame.systems[entry.index].stepCount;
        gpu.now_.until = ownTime(entry, ran.time);
        return Result::Ok;
    }

    auto particles(Entry& entry, std::int64_t number, double rate, LiberaGpuFrameStep& record) -> Result
    {
        auto& gpu = *entry.held;
        const auto& program = *gpu.program_;
        auto& values = record.values;
        std::copy(gpu::kLbGpuIdentityRows.begin(), gpu::kLbGpuIdentityRows.end(), values.emitterRows);
        if (program.emitterMatrix && !readRows(entry, *program.emitterMatrix, number, values.emitterRows))
            return fail("The Emitter Matrix is not four rows of finite numbers.", entry);
        if (gpu.now_.births.frame() == 0) gpu.now_.seed = api.systemSeed(program.nodeId.data(), scopeSeed(entry)); // the game may set it until it plays
        auto born = gpu_spawn::SpawnStep{};
        if (api.impl_->options.rehearsal && gpu.now_.births.frame() == 0) gpu.now_.births.addBurst(kLbRehearsalBirths, program.capacity);
        if (!gpu.now_.births.step(program.capacity, rate, std::min(entry.ran.delta, entry.ran.emissionSeconds), born))
            return fail("The Spawn Rate is not usable.", entry);
        values.capacity = program.capacity;
        values.spawnStart = born.start;
        values.spawnCount = born.count;
        values.spawnTotal = born.bornBefore;
        values.emitterSeed = gpu.now_.seed;
        values.remembers = gpu.remembers_;
        values.clearEvents = gpu.records_ ? 1u : 0u; // the snapshot of this round has read those before
        record.constraintTotal = born.constraintTotal;
        if (program.eventSpawn)
        {
            // #212: once for each snapshot. #290: after Finish the root takes none; a Spawnable instance is not ended by it.
            const auto snapshots = entry.eventsOf ? entry.eventsOf->now_.snapshots : 0;
            const auto ended = entry.scope.kind == SpawnableScopeKind::Effect && api.finishState().requested;
            values.eventSpawn = 1;
            values.takeEvents = snapshots != gpu.now_.taken && !ended ? 1u : 0u;
            gpu.now_.taken = snapshots;
        }

        record.mappings = static_cast<std::uint32_t>(frame.mappings.size());
        frame.mappings.resize(frame.mappings.size() + gpu::kLbGpuFieldMappingRowCount * 4);
        const auto rows = [&](std::uint32_t row) { return frame.mappings.data() + record.mappings + row * 4; };
        if (program.discontinuity)
        {
            if (!readRows(entry, *program.discontinuity, number, rows(gpu::kLbGpuDiscontinuityRow)))
                return fail("The Owner Discontinuity is not six rows of finite numbers.", entry);
        }
        else
            std::copy(gpu::kLbGpuIdentityRows.begin(), gpu::kLbGpuIdentityRows.end(), rows(gpu::kLbGpuDiscontinuityRow + 2));
        const auto before = gpu.now_.emitter;
        gpu.now_.emitter.advance(values.emitterRows);
        std::copy(gpu.now_.emitter.rows.begin(), gpu.now_.emitter.rows.end(), rows(gpu::kLbGpuEmitterDeltaRow));
        spawnDelta(before, gpu.now_.emitter, std::exchange(gpu.now_.rested, false) ? 0 : entry.ran.wayShare, rows(gpu::kLbGpuSpawnDeltaRow));
        (void)api.gpuBirthSpread(entry.scope, program.nodeId.data(), static_cast<std::uint32_t>(std::max<std::int64_t>(number, 0)), rows(gpu::kLbGpuBirthRow));
        return Result::Ok;
    }

    // The Emitter Delta that Spawn reads: that of Update, or the part of it that belongs to the time of the step (#632).
    static void spawnDelta(const gpu::LbGpuEmitterDelta& before, const gpu::LbGpuEmitterDelta& now, double share, float* rows) noexcept
    {
        std::copy(now.rows.begin(), now.rows.end(), rows);
        if (share == 1) return;
        auto from = birth_spread::Matrix{}, to = birth_spread::Matrix{};
        std::copy(before.previous.begin(), before.previous.end(), from.begin());
        std::copy(now.previous.begin(), now.previous.end(), to.begin());
        const auto delta = birth_spread::lastPart(from, to, before.hasPrevious ? share : 0);
        std::transform(delta.matrix.begin(), delta.matrix.end(), rows, [](double value) { return static_cast<float>(value); });
        std::transform(delta.position.begin(), delta.position.end(), rows + 16, [](double value) { return static_cast<float>(value); });
    }

    auto scopeSeed(const Entry& entry) const -> std::uint32_t
    {
        if (entry.scope.kind == SpawnableScopeKind::Effect) return api.instanceSeed();
        const auto state = host.findTemplate(entry.scope.containerId);
        const auto instance = state ? host.findInstance(*state, entry.scope.instanceId) : nullptr;
        return instance ? instance->seed : 0;
    }

    static auto sameScope(const SpawnableScope& left, const SpawnableScope& right) noexcept -> bool
    {
        return left.kind == right.kind &&
            (left.kind == SpawnableScopeKind::Effect || (left.instanceId == right.instanceId && std::memcmp(left.containerId, right.containerId, 16) == 0));
    }

    // The first system that fits, or null. It is looked for where it was in the last frame, so a frame like that one searches nothing.
    template <typename Fits>
    auto find(std::uint32_t& last, Fits&& fits) const -> Entry*
    {
        if (last < host.gpuSystems.size() && fits(host.gpuSystems[last])) return &host.gpuSystems[last];
        for (auto index = std::size_t{}; index < host.gpuSystems.size(); ++index)
            if (fits(host.gpuSystems[index]))
            {
                last = static_cast<std::uint32_t>(index);
                return &host.gpuSystems[index];
            }
        return nullptr;
    }

    // Which system of its scope publishes the events that it is born of.
    void findEvents(Entry& entry) const
    {
        const auto& gpu = *entry.held;
        entry.eventsOf = nullptr;
        if (!gpu.program_ || !gpu.program_->eventSpawn) return;
        const auto set = gpu.program_->eventSpawn->set;
        const auto* other = find(entry.lastEvents, [&](const Entry& each) {
            const auto& from = *each.held;
            if (!from.publishes_ || !sameScope(each.scope, entry.scope)) return false;
            if (from.program_)
                return std::any_of(from.program_->pointSetPublishes.begin(), from.program_->pointSetPublishes.end(),
                    [&](const auto& publish) { return publish.set == set; });
            const auto& events = from.payload_->fluids3D[from.index_].surfaceEvents;
            return std::any_of(events.begin(), events.end(), [&](const auto& publish) { return publish.publish.set == set; });
        });
        if (other) entry.eventsOf = other->held.get();
    }

    // The sources of particle systems stand where the system is drawn. Where the domain of a fluid stands is made by the engine still (F7).
    void place(GpuSourceEntry& entry) const
    {
        const auto source = entry.source.lock();
        const auto* of = source ? find(entry.lastSystem, [&](const Entry& each) { return sameScope(each.scope, entry.scope) && each.held->node() == entry.node; })
                                : nullptr;
        if (!of || !of->held->program_) return;
        double matrix[16]{};
        std::copy_n(frame.systems[of->index].draw, 16, matrix);
        (void)source->place(matrix); // finite: readRows
    }

    auto round(std::int64_t number) -> Result
    {
        const auto index = static_cast<std::uint32_t>(std::max<std::int64_t>(number, 0));
        // The snapshots of a round come before all its steps, so who publishes is known first.
        for (auto& entry : host.gpuSystems)
        {
            if (const auto result = plan(entry, number); result != Result::Ok) return result;
            if (entry.runs && entry.held->publishes_) ++entry.held->now_.snapshots;
        }
        for (auto& entry : host.gpuSystems)
            if (entry.ran.runs)
                if (const auto result = step(entry, number, index); result != Result::Ok) return result;
        return Result::Ok;
    }

    auto make() -> Result
    {
        double effectOrigin[3]{};
        if (const auto result = api.origin(effectOrigin); result != Result::Ok) return wrongCall("The place of the effect could not be read.", result, why);
        for (auto index = 0u; index < std::max(input.cameraCount, 1u); ++index)
        {
            auto view = LiberaGpuFrameView{};
            (void)gpu::frameView(host.coordinateBasis, effectOrigin, index < input.cameraCount ? input.cameras + index : nullptr, view);
            frame.views.push_back(view);
        }
        for (auto& entry : host.gpuSystems)
        {
            entry.words = nullptr;
            if (const auto result = system(entry); result != Result::Ok) return result;
        }
        for (auto& entry : host.gpuSystems) findEvents(entry);
        if (steps == 0)
        {
            if (const auto result = round(kLbNow); result != Result::Ok) return result;
        }
        for (auto number = 0u; number < steps; ++number)
            if (const auto result = round(number); result != Result::Ok) return result;

        for (auto& source : host.gpuSources) place(source); // nothing fails any more
        for (auto& entry : host.gpuSystems) entry.runs = false; // here: its last step is found
        for (auto index = frame.steps.size(); index-- > firstStep;)
        {
            auto& entry = host.gpuSystems[frame.steps[index].system - firstSystem];
            if (std::exchange(entry.runs, true)) continue;
            frame.steps[index].flags |= LIBERA_GPU_FRAME_LAST | (blends && entry.held->program_ ? LIBERA_GPU_FRAME_COPY : 0); // #250
        }
        return Result::Ok;
    }
};

auto SpawnableHost::fillGpuFrame(gpu::GpuFrames& frames, const LiberaGpuFrameInput& input, std::string* why) -> Result
{
    auto& host = *impl_;
    if (why) why->clear();
    auto* const frame = frames.made();
    if (!frame) return wrongCall("No GPU frame is being made: begin one first.", Result::NotReady, why);
    if (input.structSize != sizeof input || input.reserved || input.cameraCount > LIBERA_GPU_FRAME_MOST_CAMERAS || (input.cameraCount != 0 && !input.cameras))
        return wrongCall("The input of the GPU frame has another size, a reserved value, too many cameras or none where it counts some.", Result::InvalidArgument, why);
    if (host.operationActive) return wrongCall("A GPU frame cannot be made inside an advance.", Result::Busy, why);
    host.sweepGpuSystems(true);
    if (host.gpuSystems.empty()) return Result::Ok;
    const auto scopes = frame->scopes.size(), systems = frame->systems.size(), steps = frame->steps.size(), topologies = frame->topologies.size(),
               views = frame->views.size(), words = frame->words.size(), mappings = frame->mappings.size();
    ++host.gpuFrames;
    for (auto& entry : host.gpuSystems)
    {
        entry.held->now_.rested = entry.held->now_.rested || host.gpuRested;
        entry.held->before_ = entry.held->now_;
    }
    host.gpuRested = false;
    if (host.pauses) // #515
    {
        for (auto& entry : host.gpuSystems)
            if (const auto* const pause = host.pauseOf(entry.scope); pause && pause->gpuRested) entry.held->now_.rested = entry.held->before_.rested = true;
        for (auto& pause : host.pauses->entries) pause.gpuRested = false;
    }
    auto result = Result::Ok;
    try { result = Impl::GpuFrameMaker{*this, host, *frame, input, why}.make(); }
    catch (const std::bad_alloc&)
    {
        outOfMemory("the frame of the GPU systems", {}, why);
        result = Result::InsufficientWork;
    }
    for (auto& entry : host.gpuSystems)
    {
        if (result != Result::Ok) entry.held->now_ = entry.held->before_;
        entry.held.reset();
    }
    if (result != Result::Ok)
    {
        frame->scopes.resize(scopes);
        frame->systems.resize(systems);
        frame->steps.resize(steps);
        frame->topologies.resize(topologies);
        frame->views.resize(views);
        frame->words.resize(words);
        frame->mappings.resize(mappings);
    }
    return result;
}

} // namespace liberafx
