// The frame of a host's GPU systems (docs/design/foundation-2.md section 2.2, step F2; liberafx/engine/Gpu/LbGpuFrame.h). With the directory of the
// compiled packages: every effect plays, and each step has the values that the plugins worked out for themselves before (class Engine below is
// their code: the emission window, burst counters, births, Emitter Delta, discontinuity, World Fields, matrices). Without arguments: what needs no package.
#include "../CountingAllocator.h"
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"
#include "liberafx/engine/Gpu/LbGpuFrame.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/engine/Host/LbEffectMemory.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/PointSets/LbPointSet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace gpu_frame_tests {
using namespace liberafx;
using gpu_payload::ScopePayload;
constexpr float kLbIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

auto input(std::uint32_t onlyDraw = 0) -> LiberaGpuFrameInput { return {sizeof(LiberaGpuFrameInput), 0, nullptr, onlyDraw, 0}; }

// One frame of one host, handed to check and given back.
template <typename Check>
void frame(SpawnableHost& host, gpu::GpuFrames& frames, const LiberaGpuFrameInput& in, Check&& check)
{
    LIBERAFX_CHECK(frames.begin() == Result::Ok);
    auto why = std::string{};
    const auto result = host.fillGpuFrame(frames, in, &why);
    if (result != Result::Ok) std::fprintf(stderr, "%s\n", why.c_str());
    LIBERAFX_CHECK(result == Result::Ok && frames.end() == Result::Ok);
    const auto* made = frames.take();
    LIBERAFX_CHECK(made && made->structSize == sizeof(LiberaGpuFrame));
    check(*made);
    LIBERAFX_CHECK(frames.give(made, made->number));
}

// ---- As the engines did it ----

struct Counts final { int effects = 0, frames = 0, steps = 0, births = 0, words = 0, jumps = 0, spreads = 0, topologies = 0, fluids = 0, children = 0, events = 0, blends = 0, sources = 0, pushed2D = 0, pushed3D = 0, hidden = 0, rests = 0; };

class Engine final
{
public:
    SpawnableScope scope{};
    std::shared_ptr<gpu::GpuSystem> system;
    const gpu_payload::Program* program = nullptr;
    const gpu_payload::Id* node = nullptr;
    const std::optional<gpu_payload::MatrixRows>* drawMatrix = nullptr;
    double started = 0, previous = 0, until = -1, counter = 0, elapsed = 0;
    std::uint64_t user = 0;
    std::shared_ptr<gpu::GpuSource> source; // that the frame places
    std::uint32_t seed = 0;
    bool pushed = false; // a fluid: by a World Field
    bool hidden = false;
    gpu_spawn::SpawnClock births;
    gpu::LbGpuEmitterDelta delta;

    auto read(const SpawnableHost& host, const gpu_payload::Id& id, int step, double out[4], std::uint8_t& width) const -> Result
    {
        if (step >= 0) return host.fixedStepValue(scope, id.data(), static_cast<std::uint32_t>(step), out, width);
        return scope.kind == SpawnableScopeKind::Effect ? host.rootValue(id.data(), out, width) : host.childValue(scope.containerId, scope.instanceId, id.data(), out, width);
    }
    template <typename Rows>
    auto matrix(const SpawnableHost& host, const Rows& rows, int step) const -> std::vector<float>
    {
        auto out = std::vector<float>{};
        for (const auto& row : rows)
        {
            double value[4]{};
            auto width = std::uint8_t{};
            LIBERAFX_CHECK(read(host, row, step, value, width) == Result::Ok && width == 4);
            for (const auto lane : value) out.push_back(static_cast<float>(lane));
        }
        return out;
    }
    auto container() const { return scope.kind == SpawnableScopeKind::Effect ? nullptr : scope.containerId; }

    struct Step final {
        float delta = 0, time = 0;
        gpu_spawn::SpawnStep born{};
        std::vector<float> emitter{kLbIdentity, kLbIdentity + 16}, rows = std::vector<float>(gpu::kLbGpuFieldMappingRowCount * 4);
        std::vector<std::uint32_t> words;
        bool last = false;
    };

    auto frame(const SpawnableHost& host) -> std::vector<Step>
    {
        const auto now = host.timeSnapshot().effectTime;
        const auto count = static_cast<int>(host.fixedStepInfo().stepsLastAdvance);
        auto out = std::vector<Step>{};
        if (count == 0)
        {
            auto window = host::EmissionWindow{};
            LIBERAFX_CHECK(host::scopeEmissionWindow(host, scope, previous, started, now, window) == Result::Ok);
            one(host, -1, now - previous, std::min(now - previous, window.seconds), window.open, out);
        }
        for (auto index = 0; index < count; ++index)
        {
            auto ran = GpuStep{};
            LIBERAFX_CHECK(host.gpuStep(scope, static_cast<std::uint32_t>(index), ran) == Result::Ok);
            if (!ran.runs || ran.time <= until || (!program && !ran.fluids)) continue;
            one(host, index, ran.delta, ran.emissionSeconds, ran.emissionOpen, out);
        }
        previous = until = now;
        if (!out.empty()) out.back().last = true;
        return out;
    }

    void one(const SpawnableHost& host, int index, double seconds, double emits, bool open, std::vector<Step>& out)
    {
        auto rate = 0.0;
        if (program && open && program->burstTrigger)
        {
            double count[4]{}, each[4]{};
            auto width = std::uint8_t{};
            LIBERAFX_CHECK(read(host, program->burstTrigger->countNode, index, count, width) == Result::Ok);
            LIBERAFX_CHECK(read(host, program->burstTrigger->valueNode, index, each, width) == Result::Ok);
            const auto total = std::floor(count[0]), triggers = std::max(0.0, total - counter);
            const auto amount = triggers * std::floor(host.gpuBirths(true, container(), program->burstTrigger->valueNode.data(), each[0]));
            counter = total;
            if (amount > 0) births.addBurst(static_cast<std::uint32_t>(std::min(4294967295.0, amount)), program->capacity);
        }
        if (!open) births.clearBurst();
        if (program && open) rate = program->spawnRate.value_or(0);
        if (program && open && program->dynamicSpawnRate)
        {
            double value[4]{};
            auto width = std::uint8_t{};
            LIBERAFX_CHECK(read(host, program->spawnRateSource, index, value, width) == Result::Ok && program->spawnRateComponent < width);
            rate = host.gpuBirths(false, container(), program->spawnRateSource.data(), value[program->spawnRateComponent]);
        }
        if (program ? !births.runs(static_cast<float>(seconds)) : !(seconds > 0)) return;
        auto step = Step{};
        step.delta = static_cast<float>(seconds);
        elapsed += seconds;
        step.time = static_cast<float>(elapsed);
        const auto* drawn = drawMatrix && *drawMatrix ? &**drawMatrix : nullptr;
        const std::uint32_t* words = nullptr;
        auto size = std::size_t{};
        if ((program || pushed) && host.worldFieldGpuData(scope, index, words, size) == Result::Ok && size)
        {
            step.words.assign(words, words + size);
            double place[16]{};
            std::copy(kLbIdentity, kLbIdentity + 16, place);
            if (program && drawn)
            {
                const auto rows = matrix(host, *drawn, -1);
                std::copy(rows.begin(), rows.end(), place);
            }
            if (!world_field_pack::setConsumerMatrix(step.words.data(), size, place))
            {
                step.words[1] &= ~world_field_pack::kLbFieldCountMask; // scaled to nothing: no Field is there for it
                hidden = true;
            }
        }
        if (program)
        {
            LIBERAFX_CHECK(births.step(program->capacity, rate, std::min(emits, seconds), step.born));
            if (program->emitterMatrix) step.emitter = matrix(host, *program->emitterMatrix, index);
            if (program->discontinuity)
            {
                const auto rows = matrix(host, *program->discontinuity, index);
                std::copy(rows.begin(), rows.end(), step.rows.begin() + gpu::kLbGpuDiscontinuityRow * 4);
            }
            else
                std::copy(kLbIdentity, kLbIdentity + 16, step.rows.begin() + (gpu::kLbGpuDiscontinuityRow + 2) * 4);
            delta.advance(step.emitter.data());
            for (const auto row : {gpu::kLbGpuEmitterDeltaRow, gpu::kLbGpuSpawnDeltaRow}) std::copy(delta.rows.begin(), delta.rows.end(), step.rows.begin() + row * 4); // Update, Spawn
            (void)host.gpuBirthSpread(scope, node->data(), static_cast<std::uint32_t>(std::max(index, 0)), step.rows.data() + gpu::kLbGpuBirthRow * 4);
        }
        out.push_back(std::move(step));
    }
};

// ---- Every effect ----

struct Play final
{
    std::shared_ptr<const host::EffectPlan> plan;
    std::unique_ptr<SpawnableHost> host;
    gpu::GpuFrames frames;
    std::vector<Engine> systems;
    std::uint64_t user = 0, serial = 0;
    int number = 0;
    bool rested = false; // the owner went on during a Warmup of several advances (#630): the first step after it comes after a rest
    std::string name;
    std::vector<SpawnableScope> brief; // instances whose end must be among the same events

    void quality(std::uint8_t tier)
    {
        auto snapshot = HostQualitySnapshot{};
        snapshot.availability = HostQualityAvailability::Known;
        snapshot.tier = static_cast<HostQualityTier>(tier);
        snapshot.frameSerial = ++serial;
        LIBERAFX_CHECK(host->setHostQuality(snapshot) == Result::Ok);
    }

    void add(const SpawnableScope& scope, std::size_t index, double start, std::uint32_t seed)
    {
        auto payload = std::shared_ptr<const ScopePayload>{};
        if (plan->gpu(index, host->featureLevel(), payload) != Result::Ok || payload->empty()) return;
        const auto each = [&](gpu::GpuSystemKind kind, std::uint32_t at, const gpu_payload::Program* program, const gpu_payload::Id& node,
                              const std::optional<gpu_payload::MatrixRows>& drawMatrix, bool pushed) {
            auto made = Engine{};
            made.scope = scope;
            made.program = program;
            made.pushed = pushed;
            made.node = &node;
            made.drawMatrix = &drawMatrix;
            made.started = made.previous = start;
            made.seed = program ? host->systemSeed(node.data(), seed) : seed;
            made.system = gpu::GpuSystem::create(payload, kind, at, ++user);
            auto why = std::string{};
            const auto result = host->addGpuSystem(made.system, scope, name, &why);
            if (result == Result::InvalidHandle && scope.kind == SpawnableScopeKind::Instance) // it began and ended within the advance
            {
                --user;
                brief.push_back(scope);
                return;
            }
            if (result != Result::Ok) std::fprintf(stderr, "%s: %d %s\n", name.c_str(), static_cast<int>(result), why.c_str());
            LIBERAFX_CHECK(result == Result::Ok);
            made.user = user;
            if (program && program->fieldSource) made.source = gpu::GpuSource::points(gpu::loneReadbacks(), *program->fieldSource);
            else if (program && !program->particleFields.empty()) made.source = gpu::GpuSource::particleGrid(gpu::loneReadbacks(), program->particleFields[0]);
            if (made.source) LIBERAFX_CHECK(host->addGpuSource(made.source, scope, node.data()) == Result::Ok);
            systems.push_back(std::move(made));
        };
        for (auto at = 0u; at < payload->programs.size(); ++at)
            each(gpu::GpuSystemKind::Particles, at, &payload->programs[at], payload->programs[at].nodeId, payload->programs[at].drawMatrix, false);
        for (auto at = 0u; at < payload->fluids2D.size(); ++at)
            each(gpu::GpuSystemKind::Fluid2D, at, nullptr, payload->fluids2D[at].nodeId, payload->fluids2D[at].drawMatrix, payload->fluids2D[at].settings.pushedBy >= 0);
        for (auto at = 0u; at < payload->fluids3D.size(); ++at)
            each(gpu::GpuSystemKind::Fluid3D, at, nullptr, payload->fluids3D[at].nodeId, payload->fluids3D[at].drawMatrix,
                payload->fluids3D[at].settings.pushedBy >= 0 || payload->fluids3D[at].settings.filledBy >= 0);
        users.resize(static_cast<std::size_t>(user) + 1);
    }

    // The instances that began and ended in the advance.
    void events()
    {
        if (number == 1) add({}, 0, 0, host->instanceSeed());
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);)
        {
            if (event.instanceId == 0) continue;
            const auto same = [&](const Engine& each) {
                return each.scope.kind == SpawnableScopeKind::Instance && each.scope.instanceId == event.instanceId &&
                    std::memcmp(each.scope.containerId, event.containerId, 16) == 0;
            };
            if (event.kind == SpawnableHostEventKind::Destroy || event.kind == SpawnableHostEventKind::ForceTerminated)
            {
                systems.erase(std::remove_if(systems.begin(), systems.end(), same), systems.end());
                brief.erase(std::remove_if(brief.begin(), brief.end(), [&](const SpawnableScope& each) {
                    return each.instanceId == event.instanceId && std::memcmp(each.containerId, event.containerId, 16) == 0;
                }), brief.end());
            }
            if (event.kind != SpawnableHostEventKind::Spawn) continue;
            auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, event.instanceId};
            std::copy_n(event.containerId, 16, scope.containerId);
            const auto& templates = plan->package().templates;
            for (auto index = std::size_t{}; index < templates.size(); ++index)
                if (std::memcmp(templates[index].containerId.data(), event.containerId, 16) == 0) add(scope, index + 1, event.time, static_cast<std::uint32_t>(event.seed));
        }
        LIBERAFX_CHECK(brief.empty());
    }

    auto advance(double rate) -> bool
    {
        const auto result = host->advance(number / rate, number ? 1 / rate : 0);
        ++number;
        return result == Result::Ok;
    }

    std::vector<std::uint32_t> users; // user -> index of the frame's system
};

auto near(float left, float right, float by) -> bool { return std::abs(left - right) <= by * std::max(1.0f, std::abs(right)); }

void compare(Play& play, const LiberaGpuFrame& frame, Counts& counts)
{
    auto& host = *play.host;
    LIBERAFX_CHECK(frame.systemCount == play.systems.size());
    for (auto index = 0u; index < frame.systemCount; ++index)
    {
        play.users[static_cast<std::size_t>(frame.systems[index].user)] = index;
        if (index) LIBERAFX_CHECK(frame.systems[index - 1].kind != LIBERA_GPU_SYSTEM_PARTICLES || frame.systems[index].kind == LIBERA_GPU_SYSTEM_PARTICLES);
    }
    for (auto index = 1u; index < frame.stepCount; ++index) LIBERAFX_CHECK(frame.steps[index - 1].round <= frame.steps[index].round);
    for (auto& engine : play.systems)
    {
        const auto at = play.users[static_cast<std::size_t>(engine.user)];
        const auto& system = frame.systems[at];
        const auto& scope = frame.scopes[system.scope];
        LIBERAFX_CHECK(scope.over == 0 && scope.instanceId == (engine.scope.kind == SpawnableScopeKind::Effect ? 0 : engine.scope.instanceId));
        auto clock = ScopeClock{};
        LIBERAFX_CHECK(host.scopeClock(engine.scope, clock) == Result::Ok);
        float shared[5]{};
        clock.shared(shared);
        LIBERAFX_CHECK(std::memcmp(shared, scope.clock, sizeof shared) == 0 && scope.time == static_cast<float>(clock.age));
        LIBERAFX_CHECK(scope.finishTime == host.finishState().shaderTime() && scope.finishProgress == host.finishState().shaderProgress());
        const auto fixed = host.fixedStepInfo().stepSeconds > 0;
        LIBERAFX_CHECK(scope.blend == (fixed && host.renderInterpolation() ? static_cast<float>(host.renderBlend()) : -1.0f));
        counts.blends += scope.blend >= 0;
        counts.children += scope.instanceId != 0;

        auto draw = std::vector<float>(kLbIdentity, kLbIdentity + 16);
        if (*engine.drawMatrix) draw = engine.matrix(host, **engine.drawMatrix, -1);
        LIBERAFX_CHECK(std::memcmp(draw.data(), system.draw, sizeof system.draw) == 0);
        if (engine.source)
        {
            LIBERAFX_CHECK(std::equal(draw.begin(), draw.end(), engine.source->placed().begin(), [](float left, double right) { return left == right; }));
            counts.sources += !std::equal(draw.begin(), draw.end(), kLbIdentity);
        }
        if (engine.program)
        {
            LIBERAFX_CHECK(system.topologyCount == engine.program->topologyDraws.size());
            for (auto index = 0u; index < system.topologyCount; ++index)
            {
                const auto& from = engine.program->topologyDraws[index];
                const auto& made = frame.topologies[system.topologies + index];
                auto own = std::vector<float>(kLbIdentity, kLbIdentity + 16);
                if (from.drawMatrix) own = engine.matrix(host, *from.drawMatrix, -1);
                const auto* below = from.direct ? kLbIdentity : draw.data();
                for (auto row = 0u; row < 3; ++row)
                    for (auto column = 0u; column < 4; ++column)
                    {
                        auto value = 0.0f;
                        for (auto k = 0u; k < 4; ++k) value += own[row * 4 + k] * (k == 3 ? kLbIdentity[12 + column] : below[k * 4 + column]);
                        LIBERAFX_CHECK(near(made.pointsToEffect[row * 4 + column], value, 1e-5f));
                    }
                if (!from.look) LIBERAFX_CHECK(made.width == from.width && std::equal(from.tint.begin(), from.tint.end(), made.tint));
                ++counts.topologies;
            }
        }

        auto expected = engine.frame(host);
        if (play.rested && engine.program && !expected.empty())
        {
            const auto spawn = expected.front().rows.begin() + gpu::kLbGpuSpawnDeltaRow * 4; // none for Spawn
            std::copy(kLbIdentity, kLbIdentity + 16, spawn);
            std::fill_n(spawn + 16, 4, 0.0f);
            ++counts.rests;
        }
        auto next = std::size_t{};
        for (auto index = 0u; index < frame.stepCount; ++index)
        {
            const auto& step = frame.steps[index];
            if (step.system != at) continue;
            LIBERAFX_CHECK(next < expected.size());
            const auto& want = expected[next++];
            const auto& values = step.values;
            LIBERAFX_CHECK(values.structSize == sizeof values && values.deltaTime == want.delta && near(values.time, want.time, 1e-5f));
            LIBERAFX_CHECK(((step.flags & LIBERA_GPU_FRAME_LAST) != 0) == want.last);
            LIBERAFX_CHECK(((step.flags & LIBERA_GPU_FRAME_COPY) != 0) == (want.last && scope.blend >= 0 && engine.program));
            LIBERAFX_CHECK(step.worldFieldWords == want.words.size() && values.worldFieldWords >= step.worldFieldWords && step.worldFieldUpload <= step.worldFieldWords);
            if (step.worldFieldWords)
            {
                LIBERAFX_CHECK(std::uint64_t{step.worldFields} + step.worldFieldWords <= frame.wordCount);
                LIBERAFX_CHECK(std::memcmp(frame.words + step.worldFields, want.words.data(), want.words.size() * 4) == 0);
                LIBERAFX_CHECK(values.worldFieldWords == world_field_pack::blockWords(want.words.data(), want.words.size()));
                const auto tail = want.words[point_set::kLbGpuTailWord];
                LIBERAFX_CHECK(step.worldFieldUpload == (tail && tail < want.words.size() ? tail : want.words.size()));
                ++counts.words;
            }
            ++counts.steps;
            if (!engine.program)
            {
                ++counts.fluids;
                LIBERAFX_CHECK(!values.fieldMappings && values.emitterSeed == engine.seed);
                (system.kind == LIBERA_GPU_SYSTEM_FLUID2D ? counts.pushed2D : counts.pushed3D) += step.worldFieldWords != 0;
                continue;
            }
            LIBERAFX_CHECK(values.capacity == engine.program->capacity && values.emitterSeed == engine.seed);
            LIBERAFX_CHECK(values.spawnStart == want.born.start && values.spawnCount == want.born.count && values.spawnTotal == want.born.bornBefore);
            LIBERAFX_CHECK(step.constraintTotal == want.born.constraintTotal);
            LIBERAFX_CHECK(std::memcmp(values.emitterRows, want.emitter.data(), sizeof values.emitterRows) == 0);
            LIBERAFX_CHECK(values.fieldMappings == frame.mappings + step.mappings && std::uint64_t{step.mappings} + gpu::kLbGpuFieldMappingRowCount * 4 <= frame.mappingCount);
            if (std::memcmp(values.fieldMappings, want.rows.data(), want.rows.size() * 4) != 0)
            {
                for (auto value = std::size_t{}; value < want.rows.size(); ++value)
                    if (values.fieldMappings[value] != want.rows[value])
                        std::fprintf(stderr, "%s, advance %d, step %zu of %zu, row %zu.%zu: %g, not %g\n", play.name.c_str(), play.number, next, expected.size(), value / 4, value % 4, values.fieldMappings[value], want.rows[value]);
                LIBERAFX_CHECK(!"the rows of the step");
            }
            LIBERAFX_CHECK(values.eventSpawn == (engine.program->eventSpawn ? 1u : 0u));
            counts.births += static_cast<int>(want.born.count);
            counts.events += values.takeEvents != 0;
            counts.hidden += std::exchange(engine.hidden, false);
            counts.jumps += want.rows[gpu::kLbGpuDiscontinuityRow * 4] != 0;
            counts.spreads += std::any_of(want.rows.begin() + gpu::kLbGpuBirthRow * 4, want.rows.begin() + gpu::kLbGpuSpawnDeltaRow * 4, [](float value) { return value != 0; });
        }
        LIBERAFX_CHECK(next == expected.size() && system.stepCount == next);
        if (next) LIBERAFX_CHECK(near(system.time, expected.back().time, 1e-5f));
    }
    ++counts.frames;
}

auto readFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}

auto open(const std::filesystem::path& path, Play& play) -> bool
{
    const auto bytes = readFile(path);
    play.name = path.filename().string();
    if (host::processEffectPlans().get(bytes.data(), bytes.size(), play.plan) != Result::Ok) return false;
    auto options = SpawnableHostOptions{};
    if (SpawnableHost::create(play.plan, options, nullptr, 0, play.host) != Result::Ok) return false;
    play.quality(3);
    const double owner[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    (void)play.host->setOwnerMatrix(owner, 16); // some read none
    return true;
}

void everyEffect(const std::filesystem::path& directory)
{
    auto counts = Counts{};
    for (const auto& file : std::filesystem::recursive_directory_iterator(directory))
    {
        if (file.path().extension() != ".lfxp") continue;
        auto play = Play{};
        if (!open(file.path(), play)) continue;
        auto any = false;
        auto payload = std::shared_ptr<const ScopePayload>{};
        for (auto scope = std::size_t{}; scope < play.plan->scopes(); ++scope)
        {
            if (play.plan->gpu(scope, play.host->featureLevel(), payload) != Result::Ok) continue;
            any = any || !payload->empty();
            // The converter gives every program of an effect a rate, so no engine needs one of its own.
            for (const auto& program : payload->programs) LIBERAFX_CHECK(program.spawnRate || program.dynamicSpawnRate);
        }
        if (!any) continue;
        ++counts.effects;
        // 24 frames a second, so that a fixed step of 60 gives two and three steps; the owner moves and jumps.
        for (auto number = 0; number < 40; ++number)
        {
            const auto size = number >= 12 && number < 15 ? 0.0 : 1.0; // scaled to nothing for three frames, which hides it: the steps go on
            double owner[16] = {size, 0, 0, number * 0.1, 0, size, 0, number > 20 ? 50.0 : 0.0, 0, 0, size, 0, 0, 0, 0, 1};
            (void)play.host->setOwnerMatrix(owner, 16);
            const auto hidden = play.host->displayHidden();
            if (!play.advance(24)) break;
            play.rested = hidden && !play.host->displayHidden();
            play.events();
            if (play.host->rootFinished()) break;
            frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& made) { compare(play, made, counts); });
            if (number == 30) (void)play.host->finish();
        }
    }
    std::printf("%d effects, %d frames, %d steps (%d of fluids), %d births, %d with World Fields, %d jumps, %d spread, %d topologies, %d systems of "
                "instances, %d takes of events, %d blended, %d sources moved, %d and %d steps of pushed 2D and 3D fluids, %d hidden\n", counts.effects, counts.frames, counts.steps, counts.fluids, counts.births, counts.words,
        counts.jumps, counts.spreads, counts.topologies, counts.children, counts.events, counts.blends, counts.sources, counts.pushed2D, counts.pushed3D,
        counts.hidden);
    LIBERAFX_CHECK(counts.effects > 100 && counts.steps > 1000 && counts.births > 1000 && counts.words > 0 && counts.jumps > 0 && counts.spreads > 0 &&
        counts.topologies > 0 && counts.rests > 0 && counts.fluids > 0 && counts.children > 0 && counts.events > 0 && counts.blends > 0 && counts.pushed2D > 0 && counts.pushed3D > 0 && counts.hidden > 0);
}

// A 2D fluid that a World Field pushes gets the words of its scope, as many as the host has and with their values. One that none pushes gets
// none, also where its scope has some: its shader reads them behind pushedBy alone (LiberaFluidPush).
void fluidWords(const std::filesystem::path& directory)
{
    for (const auto pushed : {false, true})
    {
        auto play = Play{};
        LIBERAFX_CHECK(open(directory / (pushed ? "samples/FluidSmoke.lfxp" : "samples/GpuFluidVelocity.lfxp"), play));
        auto steps = 0;
        for (auto number = 0; number < 10; ++number)
        {
            LIBERAFX_CHECK(play.advance(30));
            play.events();
            LIBERAFX_CHECK(play.host->fixedStepInfo().stepsLastAdvance == 0);
            frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& made) {
                for (auto index = 0u; index < made.stepCount; ++index)
                {
                    const auto& step = made.steps[index];
                    const auto& system = made.systems[step.system];
                    if (system.kind != LIBERA_GPU_SYSTEM_FLUID2D) continue;
                    const auto engine = std::find_if(play.systems.begin(), play.systems.end(), [&](const Engine& each) { return each.user == system.user; });
                    LIBERAFX_CHECK(engine != play.systems.end() && engine->pushed == pushed);
                    const std::uint32_t* from = nullptr;
                    auto size = std::size_t{};
                    LIBERAFX_CHECK(play.host->worldFieldGpuData(engine->scope, -1, from, size) == Result::Ok && size > 32);
                    LIBERAFX_CHECK(step.worldFieldWords == (pushed ? size : 0));
                    ++steps;
                    if (!pushed) continue;
                    auto want = std::vector<std::uint32_t>(from, from + size);
                    double place[16]{};
                    std::copy(kLbIdentity, kLbIdentity + 16, place);
                    LIBERAFX_CHECK(want[1] > 0 && world_field_pack::setConsumerMatrix(want.data(), size, place));
                    LIBERAFX_CHECK(std::memcmp(made.words + step.worldFields, want.data(), size * 4) == 0);
                }
            });
        }
        LIBERAFX_CHECK(steps >= 9);
    }
}

// ---- Numbers that are known ----

auto readId(const std::filesystem::path& file, const std::string& role) -> gpu_payload::Id
{
    auto text = std::ifstream(file);
    for (auto name = std::string{}, digits = std::string{}; text >> name >> digits;)
        if (name == role)
        {
            digits.erase(std::remove(digits.begin(), digits.end(), '-'), digits.end());
            auto out = gpu_payload::Id{};
            for (auto index = 0u; index < 16; ++index) out[index] = static_cast<std::uint8_t>(std::stoul(digits.substr(index * 2, 2), nullptr, 16));
            return out;
        }
    LIBERAFX_CHECK(false);
    return {};
}

// 30 births a second and bursts of 5 and 3, in steps of 1/60 s: the same steps at every rate of frames.
void fixedSteps(const std::filesystem::path& directory)
{
    const auto node = readId(directory / "fixed-step/fixed-step.txt", "gpu");
    for (const auto rate : {30, 60, 144})
    {
        auto play = Play{};
        LIBERAFX_CHECK(open(directory / "fixed-step/fixed-step.lfxp", play));
        auto steps = 0, first = 0;
        auto born = std::uint32_t{};
        for (auto number = 0; number <= rate; ++number)
        {
            LIBERAFX_CHECK(play.advance(rate));
            play.events();
            frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& made) {
                for (auto index = 0u; index < made.stepCount; ++index)
                {
                    const auto& step = made.steps[index];
                    const auto& engine = play.systems[static_cast<std::size_t>(made.systems[step.system].user - 1)];
                    if (*engine.node != node) continue;
                    if (step.values.deltaTime == 0) // the start of the effect
                    {
                        LIBERAFX_CHECK(steps == 0 && ++first == 1 && step.values.spawnCount == 0);
                        continue;
                    }
                    ++steps;
                    born += step.values.spawnCount;
                    LIBERAFX_CHECK(near(step.values.deltaTime, 1 / 60.0f, 1e-6f) && near(step.values.time, steps / 60.0f, 1e-6f));
                    LIBERAFX_CHECK(born == static_cast<std::uint32_t>(steps / 2 + (steps >= 31 ? 5 : 0) + (steps >= 34 ? 3 : 0)));
                }
            });
        }
        LIBERAFX_CHECK(steps == 60 && first == 1);
    }
}

// Its quality tier stops a system: cleared once, no steps, and it does not make up for the time.
void stopped(const std::filesystem::path& directory)
{
    auto play = Play{};
    LIBERAFX_CHECK(open(directory / "wf/particles-stop-points.lfxp", play));
    auto seen = std::array<int, 3>{}; // frames that step, stop, clear
    auto before = std::uint32_t{};
    for (auto number = 0; number < 30; ++number)
    {
        play.quality(number >= 10 && number < 20 ? 0 : 3);
        LIBERAFX_CHECK(play.advance(30));
        play.events();
        frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& made) {
            LIBERAFX_CHECK(made.systemCount == 1);
            const auto& system = made.systems[0];
            const auto off = number >= 10 && number < 20;
            LIBERAFX_CHECK((system.flags & LIBERA_GPU_FRAME_STOPPED) == (off ? LIBERA_GPU_FRAME_STOPPED : 0u));
            LIBERAFX_CHECK((system.flags & LIBERA_GPU_FRAME_CLEAR) == (number == 10 ? LIBERA_GPU_FRAME_CLEAR : 0u));
            LIBERAFX_CHECK(system.stepCount == (off ? 0u : 1u) && near(system.time, number / 30.0f, 1e-6f));
            seen[0] += system.stepCount != 0, seen[1] += off, seen[2] += (system.flags & LIBERA_GPU_FRAME_CLEAR) != 0;
            if (off) return;
            const auto& values = made.steps[0].values;
            LIBERAFX_CHECK(values.qualityTier == 4 && near(values.time, number / 30.0f, 1e-6f));
            LIBERAFX_CHECK(values.deltaTime == static_cast<float>(number ? play.host->timeSnapshot().effectDelta : 0));
            LIBERAFX_CHECK(values.spawnTotal >= before);
            if (number == 20) LIBERAFX_CHECK(values.spawnStart == 0 && values.spawnTotal > 0); // the ring begins anew, the count goes on
            before = values.spawnTotal;
        });
    }
    LIBERAFX_CHECK(seen[0] == 20 && seen[1] == 10 && seen[2] == 1);
}

// A stop ends the way of the emitter, too: the first births after it do not inherit the speed of all that it moved meanwhile. The effect of one
// package with the stop of another.
void movedWhileStopped(const std::filesystem::path& directory)
{
    auto moving = Play{}, stopping = Play{};
    LIBERAFX_CHECK(open(directory / "emitter-delta/emitter-delta.lfxp", moving) && open(directory / "wf/particles-stop-points.lfxp", stopping));
    auto from = std::shared_ptr<const ScopePayload>{}, stops = from;
    LIBERAFX_CHECK(moving.plan->gpu(0, 0, from) == Result::Ok && stopping.plan->gpu(0, 0, stops) == Result::Ok);
    auto payload = std::make_shared<ScopePayload>(*from);
    LIBERAFX_CHECK(payload->programs.at(0).emitterMatrix);
    payload->package.reset();
    payload->programs[0].nodeId = stops->programs.at(0).nodeId;
    auto package = moving.plan->package();
    package.rootRenderConfiguration = stopping.plan->package().rootRenderConfiguration;
    LIBERAFX_CHECK(SpawnableHost::create(std::move(package), {}, moving.host) == Result::Ok);
    auto system = gpu::GpuSystem::create(payload, gpu::GpuSystemKind::Particles, 0, 0);
    auto usual = 0.0f;
    for (auto number = 0; number < 30; ++number)
    {
        const auto off = number >= 10 && number < 20;
        moving.quality(off ? 0 : 3);
        const double owner[16] = {1, 0, 0, number * 0.5, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        (void)moving.host->setOwnerMatrix(owner, 16);
        LIBERAFX_CHECK(moving.advance(30));
        if (number == 0) LIBERAFX_CHECK(moving.host->addGpuSystem(system, {}) == Result::Ok);
        frame(*moving.host, moving.frames, input(), [&](const LiberaGpuFrame& made) {
            LIBERAFX_CHECK(made.stepCount == (off ? 0u : 1u));
            if (off) return;
            const auto* delta = made.steps[0].values.fieldMappings + gpu::kLbGpuEmitterDeltaRow * 4;
            const auto way = std::abs(delta[16]) + std::abs(delta[17]) + std::abs(delta[18]);
            if (number == 9) usual = way;
            if (number == 20) LIBERAFX_CHECK(way == 0 && std::equal(kLbIdentity, kLbIdentity + 16, delta));
            if (number == 21) LIBERAFX_CHECK(usual > 0 && way > 0 && way < usual * 5);
        });
    }
}

// A rest of the effect: the owner went 5 m meanwhile. The particles that live follow it, so Update still has the way; the births have none, so
// Spawn has not. That holds for one step, and a frame in which nothing steps does not take it away.
void restedMeanwhile(const std::filesystem::path& directory)
{
    auto play = Play{};
    LIBERAFX_CHECK(open(directory / "emitter-delta/emitter-delta.lfxp", play));
    for (auto number = 0; number < 30; ++number)
    {
        const auto rests = number >= 10 && number < 20;
        LIBERAFX_CHECK(play.host->setTimeScale(rests ? 0 : 1) == Result::Ok);
        const double owner[16] = {1, 0, 0, number * 0.5, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        (void)play.host->setOwnerMatrix(owner, 16);
        LIBERAFX_CHECK(play.advance(30));
        play.events();
        auto seen = 0;
        const auto look = [&](const LiberaGpuFrame& made) {
            for (auto index = 0u; index < made.stepCount; ++index)
            {
                const auto* delta = made.steps[index].values.fieldMappings + gpu::kLbGpuEmitterDeltaRow * 4;
                const auto way = std::abs(delta[16]) + std::abs(delta[17]) + std::abs(delta[18]);
                const auto* born = made.steps[index].values.fieldMappings + gpu::kLbGpuSpawnDeltaRow * 4;
                LIBERAFX_CHECK(!rests);
                if (number == 20) LIBERAFX_CHECK(way > 4 && std::equal(kLbIdentity, kLbIdentity + 16, born) && std::all_of(born + 16, born + 20, [](float value) { return value == 0; }));
                else LIBERAFX_CHECK(std::equal(delta, delta + 20, born));
                ++seen;
            }
        };
        if (number == 20) frame(*play.host, play.frames, input(1), look);
        LIBERAFX_CHECK(seen == 0);
        frame(*play.host, play.frames, input(), look);
        LIBERAFX_CHECK((seen != 0) == !rests);
    }
}

// #632: a frame of a second has 4 fixed steps and drops the rest of its time. Each has a quarter of the way for Update, so that particles follow;
// Spawn has the way that the emitter goes in the time of one step.
void droppedTime(const std::filesystem::path& directory)
{
    auto play = Play{};
    LIBERAFX_CHECK(open(directory / "spread-births/stopped-births-fixed.lfxp", play));
    auto seen = 0;
    for (auto number = 0; number <= 20; ++number)
    {
        const auto last = number == 20;
        const auto moved = last ? 19 + 60 : number;
        const auto angle = moved * 0.02; // about Y
        const double owner[16] = {std::cos(angle), 0, std::sin(angle), moved * 0.5, 0, 1, 0, 0, -std::sin(angle), 0, std::cos(angle), 0, 0, 0, 0, 1};
        (void)play.host->setOwnerMatrix(owner, 16);
        LIBERAFX_CHECK(play.host->advance(moved / 60.0, number == 0 ? 0 : last ? 1 : 1 / 60.0) == Result::Ok);
        ++play.number;
        play.events();
        frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& made) {
            if (!last) return;
            for (auto index = 0u; index < made.stepCount; ++index, ++seen)
            {
                const auto* update = made.steps[index].values.fieldMappings + gpu::kLbGpuEmitterDeltaRow * 4;
                const auto* spawn = made.steps[index].values.fieldMappings + gpu::kLbGpuSpawnDeltaRow * 4;
                LIBERAFX_CHECK(std::abs(update[16] - 7.5f) < 1e-3f && std::abs(spawn[16] - 0.5f) < 1e-4f);
                LIBERAFX_CHECK(std::abs(update[2] - std::sin(0.3f)) < 1e-4f && std::abs(spawn[2] - std::sin(0.02f)) < 1e-5f && std::abs(spawn[0] - std::cos(0.02f)) < 1e-5f);
            }
        });
    }
    LIBERAFX_CHECK(seen == 2 * 4); // two GPU systems
}

// #630: a heavy Effect Warmup in parts gives the GPU the steps of one that runs at once, and then the same frames.
struct WarmStep final
{
    std::uint64_t user = 0;
    LiberaGpuWorkStepValues values{};
    std::vector<std::uint32_t> words;
    std::vector<float> rows;
};

void warmPlay(Play& play, const std::filesystem::path& file, double seconds, std::uint32_t fixedRate, std::uint64_t work)
{
    LIBERAFX_CHECK(open(file, play));
    auto package = play.plan->package();
    package.warmupTime = seconds;
    package.warmupRate = 60;
    package.fixedStepRate = static_cast<std::uint16_t>(fixedRate);
    package.fixedStepMaxSteps = fixedRate ? 4 : 0;
    auto options = SpawnableHostOptions{};
    options.warmupWorkPerAdvance = work;
    LIBERAFX_CHECK(SpawnableHost::create(std::move(package), options, play.host) == Result::Ok);
    play.quality(3);
    const double owner[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    (void)play.host->setOwnerMatrix(owner, 16);
}

void take(Play& play, std::vector<WarmStep>& out)
{
    frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& made) {
        for (auto index = 0u; index < made.stepCount; ++index)
        {
            const auto& step = made.steps[index];
            out.push_back({made.systems[step.system].user, step.values, {made.words + step.worldFields, made.words + step.worldFields + step.worldFieldWords}, {}});
            if (const auto* rows = std::exchange(out.back().values.fieldMappings, nullptr)) out.back().rows.assign(rows, rows + gpu::kLbGpuFieldMappingRowCount * 4);
        }
    });
}

auto warmedInParts(const std::filesystem::path& file, double seconds, std::uint32_t fixedRate, std::uint64_t work, NameId signal = {}) -> int
{
    auto whole = Play{}, parts = Play{};
    warmPlay(whole, file, seconds, fixedRate, 0);
    warmPlay(parts, file, seconds, fixedRate, work);
    auto once = std::vector<WarmStep>{}, pieces = once;
    LIBERAFX_CHECK(whole.advance(60) && !whole.host->displayHidden());
    whole.events();
    take(whole, once);
    if (signal != NameId{}) LIBERAFX_CHECK(whole.host->fireGameSignal(signal) == Result::Ok);
    auto frames = 0;
    for (auto hidden = true; hidden; ++frames)
    {
        LIBERAFX_CHECK(frames < 400 && parts.advance(60));
        hidden = parts.host->displayHidden();
        LIBERAFX_CHECK(std::abs(parts.host->timeSnapshot().realTime - frames / 60.0) < 1e-9);
        LIBERAFX_CHECK(!parts.host->budgetHidden() && !parts.host->hidden());
        parts.events();
        take(parts, pieces);
        if (signal != NameId{} && frames == 0) LIBERAFX_CHECK(hidden && parts.host->fireGameSignal(signal) == Result::Ok);
    }
    const auto same = [&](const char* when, bool any) {
        // The systems of a round do not wait for each other, and one that begins meanwhile has its place later: by system.
        for (auto* steps : {&once, &pieces}) std::stable_sort(steps->begin(), steps->end(), [](const auto& left, const auto& right) { return left.user < right.user; });
        auto equal = once.size() == pieces.size() && once.empty() != any;
        for (auto index = std::size_t{}; equal && index < once.size(); ++index)
            equal = once[index].user == pieces[index].user && once[index].words == pieces[index].words && once[index].rows == pieces[index].rows && std::memcmp(&once[index].values, &pieces[index].values, sizeof once[index].values) == 0;
        if (!equal) std::fprintf(stderr, "%s, %s: %zu steps at once, %zu in %d parts\n", file.filename().string().c_str(), when, once.size(), pieces.size(), frames);
        LIBERAFX_CHECK(equal);
        once.clear();
        pieces.clear();
    };
    same("the Warmup", true);
    for (auto number = 0; number < 30; ++number)
    {
        LIBERAFX_CHECK(whole.advance(60) && parts.advance(60) && !parts.host->displayHidden());
        LIBERAFX_CHECK(whole.host->timeSnapshot().effectTime == parts.host->timeSnapshot().effectTime);
        whole.events();
        parts.events();
        take(whole, once);
        take(parts, pieces);
        same("a frame after it", !once.empty()); // with a fixed step some frames have none
    }
    return frames;
}

void warmups(const std::filesystem::path& directory)
{
    const auto fountain = directory / "effect-node/warmup-gpu.lfxp", moving = directory / "emitter-delta/emitter-delta.lfxp";
    for (const auto rate : {0u, 30u})
    {
        LIBERAFX_CHECK(warmedInParts(fountain, 3.5, rate, kLbWarmupWork) == 1); // an ordinary one stays in one frame
        LIBERAFX_CHECK(warmedInParts(fountain, 3.5, rate, 1) > 100);
        const auto some = warmedInParts(fountain, 3.5, rate, 400'000);
        LIBERAFX_CHECK(some > 1 && some < 100);
    }
    // 1,200 steps, the most that there can be. Tests/Engines/effect_nodes.py plays it too and knows the number (PARTS).
    const auto longest = directory / "effect-node/warmup-gpu-long.lfxp";
    auto read = Play{};
    LIBERAFX_CHECK(open(longest, read));
    auto work = std::uint64_t{}, programs = work;
    for (auto scope = std::uint32_t{}; scope <= read.plan->package().templates.size(); ++scope)
    {
        auto payload = std::shared_ptr<const ScopePayload>{};
        if (read.plan->gpu(scope, 0, payload) != Result::Ok) continue;
        for (const auto& program : payload->programs) work += program.capacity + kLbWarmupProgramWork, ++programs;
    }
    LIBERAFX_CHECK(programs > 1);
    const auto each = kLbWarmupWork / work; // the steps of one advance
    const auto took = warmedInParts(longest, 20, 0, kLbWarmupWork);
    std::printf("warmup-gpu-long.lfxp: %d advances, %llu steps in each\n", took, static_cast<unsigned long long>(each));
    LIBERAFX_CHECK(static_cast<std::uint64_t>(took) == (1200 + each - 1) / each);
    // A Signal that the game sends right after Play comes when it is warm.
    auto sent = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
    {
        if (entry.path().extension() != ".lfxp") continue;
        auto play = Play{};
        if (!open(entry.path(), play)) continue;
        auto payload = std::shared_ptr<const ScopePayload>{};
        if (play.plan->gpu(0, 0, payload) != Result::Ok || payload->programs.empty() || !payload->fluids2D.empty() || !payload->fluids3D.empty()) continue;
        const auto& ports = play.plan->package().gameIoPorts;
        const auto port = std::find_if(ports.begin(), ports.end(), [](const auto& each) { return each.kind == static_cast<std::uint8_t>(NamedIoKind::InputSignal); });
        if (port == ports.end()) continue;
        auto probe = Play{};
        warmPlay(probe, entry.path(), 0.5, 0, 0);
        if (!probe.advance(60) || probe.host->rootFinished() || probe.host->fireGameSignal(NameId(port->name.c_str())) != Result::Ok) continue;
        LIBERAFX_CHECK(warmedInParts(entry.path(), 0.5, 0, 1, NameId(port->name.c_str())) > 10);
        ++sent;
    }
    std::printf("%d effects got a Signal before they were warm\n", sent);
    LIBERAFX_CHECK(sent > 0);
    // The owner goes on meanwhile: the Warmup is that of the place of the start, and the first frame that is seen is at the place of now.
    auto play = Play{};
    warmPlay(play, moving, 1, 0, 1);
    auto shown = false;
    for (auto number = 0; number < 90 && !shown; ++number)
    {
        const double owner[16] = {1, 0, 0, number * 0.5, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        (void)play.host->setOwnerMatrix(owner, 16);
        LIBERAFX_CHECK(play.advance(60));
        play.events();
        shown = !play.host->displayHidden();
        frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& made) {
            LIBERAFX_CHECK(made.stepCount != 0);
            const auto* delta = made.steps[0].values.fieldMappings + gpu::kLbGpuEmitterDeltaRow * 4;
            const auto way = std::abs(delta[16]) + std::abs(delta[17]) + std::abs(delta[18]);
            LIBERAFX_CHECK(shown ? way > 20 : way == 0);
            const auto* born = made.steps[0].values.fieldMappings + gpu::kLbGpuSpawnDeltaRow * 4; // the births have none of it
            LIBERAFX_CHECK(std::equal(kLbIdentity, kLbIdentity + 16, born) && std::all_of(born + 16, born + 20, [](float value) { return value == 0; }));
        });
    }
    LIBERAFX_CHECK(shown);
    // An Advance By is the game's own time: all that is left of the Warmup, and then its seconds.
    for (const auto rate : {0u, 30u})
    {
        auto by = Play{};
        warmPlay(by, fountain, 3.5, rate, 1);
        LIBERAFX_CHECK(by.advance(60) && by.host->displayHidden() && by.host->advanceBy(0.5) == Result::Ok && !by.host->displayHidden());
        const auto clock = by.host->timeSnapshot();
        LIBERAFX_CHECK(std::abs(clock.realTime - 0.5) < 1e-9 && std::abs(clock.effectTime - 4) < 1e-6);
        LIBERAFX_CHECK(by.host->fixedStepInfo().stepsLastAdvance == (rate ? 104u + 15u : 209u + 1u));
        LIBERAFX_CHECK(by.host->advance(0.75, 0.25) == Result::Ok && std::abs(by.host->timeSnapshot().realTime - 0.75) < 1e-9);
    }
    // The game ends it before it is warm.
    auto ended = Play{};
    warmPlay(ended, fountain, 3.5, 0, 1);
    LIBERAFX_CHECK(ended.advance(60) && ended.advance(60) && ended.host->displayHidden() && ended.host->stop() == Result::Ok);
    (void)ended.host->advance(2 / 60.0, 1 / 60.0);
    LIBERAFX_CHECK(!ended.host->displayHidden());
}

// ---- A payload made by hand ----

auto made(std::uint32_t capacity) -> std::shared_ptr<ScopePayload>
{
    auto payload = std::make_shared<ScopePayload>();
    auto from = gpu_payload::Program{};
    from.nodeId[0] = 1;
    from.capacity = capacity;
    from.particleLayout = gpu::gpuParticleLayout(0);
    from.spawnRate = 31;
    auto set = gpu_payload::PointSetPublish{};
    set.set = 7;
    set.events = 1;
    from.pointSetPublishes.push_back(set);
    auto to = gpu_payload::Program{};
    to.nodeId[0] = 2;
    to.capacity = capacity;
    to.particleLayout = from.particleLayout;
    to.eventSpawn = gpu_payload::EventSpawn{7, 2};
    to.burstTrigger = gpu_payload::BurstTrigger{scope_life_packages::id(5), scope_life_packages::id(6)};
    payload->programs = {to, from}; // who takes the events comes first
    return payload;
}

struct Hand final
{
    std::unique_ptr<SpawnableHost> host;
    std::shared_ptr<ScopePayload> payload = made(100);
    std::vector<std::shared_ptr<gpu::GpuSystem>> systems;
    gpu::GpuFrames frames;

    Hand()
    {
        auto data = scope_life_packages::single();
        data.parentBytecode = scope_life_packages::program({{5, 3}, {6, 4.75}}, {{42, scope_life_packages::id(77)}}); // three bursts of 4
        LIBERAFX_CHECK(SpawnableHost::create(std::move(data), {}, host) == Result::Ok);
    }
    auto add(std::uint32_t index, const SpawnableScope& scope = {}, std::string* why = nullptr) -> Result
    {
        auto system = gpu::GpuSystem::create(payload, gpu::GpuSystemKind::Particles, index, systems.size());
        LIBERAFX_CHECK(system);
        const auto result = host->addGpuSystem(system, scope, "Fire", why);
        if (result == Result::Ok) systems.push_back(std::move(system));
        return result;
    }
};

void bursts()
{
    auto play = Hand{};
    LIBERAFX_CHECK(play.host->advance(0, 0) == Result::Ok && play.add(0) == Result::Ok && play.add(1) == Result::Ok);
    auto same = play.systems[0];
    auto why = std::string{};
    LIBERAFX_CHECK(play.host->addGpuSystem(same, {}, {}, &why) == Result::InvalidArgument && why.find("already") != std::string::npos);
    LIBERAFX_CHECK(play.host->addGpuSystem(nullptr, {}, {}, &why) == Result::InvalidArgument && !why.empty());
    const auto step = [&](std::uint32_t steps, std::uint32_t births, std::uint32_t takes, std::uint32_t onlyDraw = 0) {
        frame(*play.host, play.frames, input(onlyDraw), [&](const LiberaGpuFrame& frame) {
            LIBERAFX_CHECK(frame.systemCount == 2 && frame.scopeCount == 1 && frame.viewCount == 1 && frame.stepCount == steps * 2);
            LIBERAFX_CHECK(std::memcmp(frame.views[0].view, kLbIdentity, sizeof kLbIdentity) == 0 && frame.views[0].projection[2] == 1);
            if (!steps) return;
            const auto &child = frame.steps[0], &parent = frame.steps[1];
            LIBERAFX_CHECK(child.values.spawnCount == births && child.values.eventSpawn == 1 && child.values.takeEvents == takes);
            LIBERAFX_CHECK(child.flags == LIBERA_GPU_FRAME_LAST && parent.flags == (LIBERA_GPU_FRAME_LAST | LIBERA_GPU_FRAME_SNAPSHOT));
            LIBERAFX_CHECK(parent.values.clearEvents == 1 && child.values.clearEvents == 0 && parent.values.eventSpawn == 0);
        });
    };
    step(0, 0, 0, 1); // only drawn: what waits for a step waits on
    step(1, 12, 1);
    step(0, 0, 0); // the same time again: a pause
    LIBERAFX_CHECK(play.host->advance(0.1, 0.1) == Result::Ok);
    step(1, 0, 1); // the counter stands
    // Two advances, one frame: nothing is lost.
    LIBERAFX_CHECK(play.host->advance(0.2, 0.1) == Result::Ok && play.host->advance(0.3, 0.1) == Result::Ok);
    frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& made) {
        LIBERAFX_CHECK(made.stepCount == 2 && near(made.steps[1].values.deltaTime, 0.2f, 1e-6f) && made.steps[1].values.spawnCount == 6);
    });
    // #290: after Finish the root takes no events and nothing is born.
    LIBERAFX_CHECK(play.host->finish() == Result::Ok && play.host->advance(0.4, 0.1) == Result::Ok);
    if (!play.host->rootFinished()) step(1, 0, 0);

    // Released: the next frame is without it.
    play.systems.erase(play.systems.begin());
    same.reset();
    frame(*play.host, play.frames, input(), [](const LiberaGpuFrame& frame) { LIBERAFX_CHECK(frame.systemCount == 1 && frame.systems[0].user == 1); });
}

// A child of 2 s: its time begins with it, and when it is gone the engine still holds its systems.
void children()
{
    auto play = Hand{};
    LIBERAFX_CHECK(play.host->advance(0, 0) == Result::Ok);
    auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, 1234};
    scope.containerId[15] = 42;
    LIBERAFX_CHECK(play.add(1, scope) == Result::InvalidHandle);
    for (auto event = SpawnableHostEvent{}; play.host->popEvent(event);)
        if (event.kind == SpawnableHostEventKind::Spawn && event.instanceId) scope.instanceId = event.instanceId;
    LIBERAFX_CHECK(scope.instanceId != 1234 && play.add(1, scope) == Result::Ok && play.add(1) == Result::Ok);
    auto over = 0;
    for (auto number = 0; number < 30; ++number)
    {
        if (number) LIBERAFX_CHECK(play.host->advance(number * 0.1, 0.1) == Result::Ok);
        frame(*play.host, play.frames, input(), [&](const LiberaGpuFrame& frame) {
            LIBERAFX_CHECK(frame.scopeCount == 2 && frame.systemCount == 2);
            const auto gone = frame.scopes[frame.systems[0].scope].over;
            over += gone;
            LIBERAFX_CHECK(frame.systems[0].stepCount == 1 - gone && frame.systems[1].stepCount == 1);
        });
    }
    LIBERAFX_CHECK(over >= 8 && over <= 11);
}

// Each part of a system that has buffers of its own: 10 particles, and the number by hand.
void countedParts()
{
    const auto system = [] {
        auto program = gpu_payload::Program{};
        program.capacity = 10;
        program.particleLayout = gpu::kLbGpuFullParticleLayout;
        return program;
    };
    constexpr auto kLbParticles = std::uint64_t{10 * 64};
    // A neighbour rule: 2 x 4 points a particle, 18 rows of history and one more, 16 counters, and two a particle for Shortest Path.
    for (const auto rule : {gpu_payload::TopologyRule::Spatial, gpu_payload::TopologyRule::Propagation, gpu_payload::TopologyRule::ShortestPath})
    {
        auto program = system();
        auto draw = gpu_payload::TopologyDraw{};
        draw.rule = rule;
        draw.maxNeighbors = 4;
        program.topologyDraws.push_back(draw);
        const auto shortest = rule == gpu_payload::TopologyRule::ShortestPath;
        const auto points = shortest ? 20 : 80, counters = shortest ? 36 : 16;
        LIBERAFX_CHECK(gpu::programBytes(program) == kLbParticles + points * 52 + 10 * 19 * 16 + counters * 4);
    }
    // A chain: one row of history and of state that nobody uses, 8 counters. With a Render Graph: its registers and results for each point.
    auto chain = system();
    chain.topologyDraws.emplace_back();
    LIBERAFX_CHECK(gpu::programBytes(chain) == kLbParticles + 10 * 52 + 64);
    chain.topologyDraws[0].renderGraph = gpu_payload::RenderProgram{};
    chain.topologyDraws[0].renderGraph->registers = 7;
    chain.topologyDraws[0].renderGraph->stride = 12;
    LIBERAFX_CHECK(gpu::programBytes(chain) == kLbParticles + 10 * 52 + 64 + 10 * 19 * 4);
    // Each renderer has a Render Graph of its own.
    auto drawn = system();
    drawn.renderers.resize(2);
    for (auto& renderer : drawn.renderers)
    {
        renderer.renderGraph.packet.resize(64);
        renderer.renderGraph.registers = 9;
        renderer.renderGraph.stride = 16;
    }
    LIBERAFX_CHECK(gpu::programBytes(drawn) == kLbParticles + 10 * 2 * (9 + 16) * 4);
    // A rule graph: two points a particle, its registers and results, two ranks a particle and their number.
    auto custom = system();
    custom.topologyDraws.emplace_back();
    custom.topologyDraws[0].rule = gpu_payload::TopologyRule::Custom;
    custom.topologyDraws[0].custom = gpu_payload::CustomTopology{};
    custom.topologyDraws[0].custom->packet.resize(64);
    custom.topologyDraws[0].custom->registers = 6;
    custom.topologyDraws[0].custom->stride = 3;
    LIBERAFX_CHECK(gpu::programBytes(custom) == kLbParticles + 20 * 52 + 64 + 10 * (6 + 3) * 4 + 21 * 4);
    // Two Constraints share the links (4 words and 9 a particle) and the solver's 5 rows; 3 shapes together.
    auto constrained = system();
    constrained.constraints.resize(2);
    constrained.constraints[0].shapeCount = 1;
    constrained.constraints[1].shapeCount = 2;
    LIBERAFX_CHECK(gpu::programBytes(constrained) == kLbParticles + (4 + 90) * 4 + 50 * 16 + 3 * 32);
    // Two sets of events and one of living particles: one buffer for the larger of the two.
    auto events = system();
    for (const auto& [kinds, slots] : {std::pair{1u, 20u}, std::pair{4u, 100u}, std::pair{0u, 500u}})
    {
        auto set = gpu_payload::PointSetPublish{};
        set.events = kinds;
        set.slots = slots;
        events.pointSetPublishes.push_back(set);
    }
    LIBERAFX_CHECK(gpu::programBytes(events) == kLbParticles + 100 * 64);
}

void admission()
{
    // The numbers of the plugins, worked out by hand.
    auto program = gpu_payload::Program{};
    program.capacity = 100;
    program.particleLayout = gpu::kLbGpuFullParticleLayout;
    program.kernels[0].registers = 3;
    program.kernels[1].registers = 5;
    program.kernels[0].packet.resize(64);
    program.kernels[1].packet.resize(96);
    auto bytes = std::uint64_t{100 * (64 + 5 * 4) + 160};
    LIBERAFX_CHECK(gpu::programBytes(program) == bytes);
    auto trail = gpu_payload::TopologyDraw{};
    trail.rule = gpu_payload::TopologyRule::Trail;
    trail.trailPoints = 8;
    trail.valueRows = 2;
    trail.subdivisions = 3;
    program.topologyDraws.push_back(trail);
    bytes += 2700 * (52 + 64) + 32 + 900 * (56 + 32) + 32 + 100 * (8 * 5 * 16 + 16);
    LIBERAFX_CHECK(gpu::programBytes(program) == bytes);
    program.fieldSource = gpu_payload::FieldSource{};
    program.fieldSource->slots = 1024;
    auto field = gpu_payload::ParticleField{};
    field.dims = {4, 5, 6};
    program.particleFields.push_back(field);
    auto set = gpu_payload::PointSetPublish{};
    set.regionWords = 10;
    set.scratchWords = 3;
    program.pointSetPublishes.push_back(set);
    bytes += (16 + 1024 * 20) * 4 + 120 * 64 + 43 * 4;
    LIBERAFX_CHECK(gpu::programBytes(program) == bytes);
    countedParts();
    auto fluid = gpu_payload::Fluid2D{};
    fluid.settings.width = 64;
    fluid.settings.height = 32;
    LIBERAFX_CHECK(gpu::fluidBytes(fluid) == 64 * 32 * 144);
    auto payload = ScopePayload{};
    payload.programs.push_back(program);
    payload.fluids2D.push_back(fluid);
    LIBERAFX_CHECK(gpu::scopeBytes(payload) == bytes + 64 * 32 * 144);

    auto why = std::string{};
    auto many = Hand{};
    LIBERAFX_CHECK(many.host->advance(0, 0) == Result::Ok);
    many.payload = made(10000);
    for (auto index = 0; index < 101; ++index) LIBERAFX_CHECK(many.add(1, {}, &why) == Result::Ok && why.empty()); // more than a million particles

    auto large = Hand{};
    LIBERAFX_CHECK(large.host->advance(0, 0) == Result::Ok);
    large.payload = made(1000);
    large.payload->programs[0].kernels[0].registers = 40000; // 160 MB
    for (auto index = 0; index < 3; ++index) LIBERAFX_CHECK(large.add(0) == Result::Ok);
    LIBERAFX_CHECK(large.add(0, {}, &why) == Result::InsufficientWork);
    LIBERAFX_CHECK(why == "The effect 'Fire' needs 153 MiB more graphics memory. It holds 458 MiB, and one effect may hold 512 MiB. Use smaller grids, lower "
                          "capacities or fewer instances at once.");
    LIBERAFX_CHECK(effectMemoryRefusal({}, 0, 1).rfind("The effect needs 1 MiB", 0) == 0);
    large.systems.pop_back(); // what the engine lets go of counts no longer
    LIBERAFX_CHECK(large.add(0, {}, &why) == Result::Ok && why.empty());
    // A fluid or a procedural resource takes its share of the same 512 MiB, and a system finds what they left.
    const auto before = large.host->graphicsMemory();
    LIBERAFX_CHECK(!large.host->takeGraphicsMemory(153ull << 20, 0, "Fire", &why) && why.rfind("The effect 'Fire' needs 153 MiB more graphics memory. It holds 458 MiB", 0) == 0);
    large.systems.pop_back();
    auto model = large.host->takeGraphicsMemory(153ull << 20, 7, "Fire", &why);
    LIBERAFX_CHECK(model && why.empty() && large.host->graphicsMemory() < before + (1ull << 20));
    LIBERAFX_CHECK(large.host->takeGraphicsMemory(153ull << 20, 7)); // the same model in another scope
    LIBERAFX_CHECK(large.add(0, {}, &why) == Result::InsufficientWork && !why.empty());
    model.reset();
    LIBERAFX_CHECK(large.add(0, {}, &why) == Result::Ok && large.host->graphicsMemory() == before);
    // One scope of more than 256 MiB is no reason to refuse it.
    auto wide = Hand{};
    LIBERAFX_CHECK(wide.host->advance(0, 0) == Result::Ok);
    wide.payload = made(1000);
    wide.payload->programs[0].kernels[0].registers = wide.payload->programs[1].kernels[0].registers = 50000;
    LIBERAFX_CHECK(gpu::scopeBytes(*wide.payload) > 256ull * 1024 * 1024 && wide.add(0) == Result::Ok && wide.add(1) == Result::Ok);
    // A sum over 64 bits does not begin again at 0.
    auto huge = gpu_payload::Program{};
    huge.capacity = 0xffffffffu;
    huge.particleLayout = gpu::kLbGpuFullParticleLayout;
    huge.topologyDraws.push_back(trail);
    huge.topologyDraws[0].trailPoints = huge.topologyDraws[0].valueRows = 0x7fffffffu;
    huge.topologyDraws[0].subdivisions = 1;
    LIBERAFX_CHECK(gpu::programBytes(huge) > kLbEffectMemoryBytes);
    huge.particleFields.assign(3, field);
    for (auto& each : huge.particleFields) each.dims = {0x7fffffffu, 0x7fffffffu, 0x7fffffu};
    payload.programs.assign(3, huge);
    LIBERAFX_CHECK(gpu::programBytes(huge) == ~std::uint64_t{} && gpu::scopeBytes(payload) == ~std::uint64_t{});
    LIBERAFX_CHECK(!gpu::GpuSystem::create(large.payload, gpu::GpuSystemKind::Particles, 2, 0) &&
        !gpu::GpuSystem::create(large.payload, gpu::GpuSystemKind::Fluid2D, 0, 0) && !gpu::GpuSystem::create({}, gpu::GpuSystemKind::Particles, 0, 0));
}

// The rows of the scene depth lead a particle to where the camera has it in host units: worked out here step by step.
void depth()
{
    const float draw[16] = {0, 2, 0, 3, -2, 0, 0, 4, 0, 0, 2, 5, 0, 0, 0, 1};
    const double origin[3] = {1000, 2, 3}, c = 0.6, s = 0.8;
    for (const auto& basis : {CoordinateBasis::unity(), CoordinateBasis::unreal(), CoordinateBasis::godot()})
        for (const auto flat : {0u, 1u})
        {
            const auto picture = LiberaGpuFrameDepth{{c, 0, -s, 10, 0, 1, 0, 20, s, 0, c, 30, 0, 0, 0, 1}, {flat ? 0.125 : 0.7, flat ? -0.25 : 1.4}, flat, 128};
            float rows[16];
            LIBERAFX_CHECK(gpu::frameDepth(basis, origin, draw, picture, rows));
            const float particle[4] = {0.5f, -1, 2, 1};
            double effect[3]{}, host[3]{};
            for (auto row = 0; row < 3; ++row)
            {
                effect[row] = origin[row];
                for (auto lane = 0; lane < 4; ++lane) effect[row] += double{draw[row * 4 + lane]} * particle[lane];
            }
            LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Position, true, effect, 3, host) == Result::Ok);
            for (auto row = 0; row < 3; ++row)
            {
                auto expected = picture.worldToView[row * 4 + 3], seen = 0.0;
                for (auto axis = 0; axis < 3; ++axis) expected += picture.worldToView[row * 4 + axis] * host[axis];
                for (auto lane = 0; lane < 4; ++lane) seen += double{rows[row * 4 + lane]} * particle[lane];
                LIBERAFX_CHECK(std::fabs(expected - seen) < 1e-6 * (1 + std::fabs(expected)));
            }
            LIBERAFX_CHECK(rows[12] == (flat ? -0.125f : 0.7f) && rows[13] == (flat ? -0.25f : 1.4f) && rows[14] == 1 && rows[15] == 1.0f / 128);
            auto none = picture;
            none.projection[0] = 0;
            LIBERAFX_CHECK(!gpu::frameDepth(basis, origin, draw, none, rows) && std::all_of(rows, rows + 16, [](float value) { return value == 0; }));
        }
}

void views()
{
    auto camera = LiberaGpuFrameCamera{};
    const double host[16] = {0, 0, 2, 10, 0, 2, 0, 20, -2, 0, 0, 30, 0, 0, 0, 1}; // turned a quarter, twice as large
    std::copy(host, host + 16, camera.cameraToWorld);
    camera.projection[0] = 1, camera.projection[1] = 500, camera.projection[2] = 1.5, camera.projection[3] = 10;
    const double origin[3] = {1, 2, 3};
    auto view = LiberaGpuFrameView{};
    LIBERAFX_CHECK(gpu::frameView(CoordinateBasis::unity(), origin, &camera, view));
    const float expected[16] = {0, 0, 1, 9, 0, 1, 0, 18, -1, 0, 0, 27, 0, 0, 0, 1};
    LIBERAFX_CHECK(std::equal(expected, expected + 16, view.view) && view.projection[1] == 500 && view.projection[3] == 10);
    // Centimetres and other axes: as the evaluator of the CPU has it.
    double raw[16]{}, projection[4]{};
    LIBERAFX_CHECK(renderViewFromHost(CoordinateBasis::unreal(), camera.cameraToWorld, raw, origin) == Result::Ok &&
        renderProjectionFromHost(CoordinateBasis::unreal(), camera.projection, projection) == Result::Ok);
    LIBERAFX_CHECK(gpu::frameView(CoordinateBasis::unreal(), origin, &camera, view));
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 4; ++column)
        {
            const auto length = column == 3 ? 1 : std::hypot(raw[column], raw[4 + column], raw[8 + column]);
            LIBERAFX_CHECK(near(view.view[row * 4 + column], static_cast<float>(raw[row * 4 + column] / length), 1e-6f));
        }
    LIBERAFX_CHECK(view.projection[1] == 5 && near(view.projection[3], 0.1f, 1e-6f));
    depth();
    camera.cameraToWorld[2] = camera.cameraToWorld[6] = camera.cameraToWorld[10] = 0; // no camera
    LIBERAFX_CHECK(!gpu::frameView(CoordinateBasis::unity(), origin, &camera, view) && std::equal(kLbIdentity, kLbIdentity + 16, view.view));
    camera.cameraToWorld[2] = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(!gpu::frameView(CoordinateBasis::unity(), origin, &camera, view));
}

#ifndef __EMSCRIPTEN__ // a web page has no threads
// A render thread reads one frame while the next ones are made; it gets all, in their order, and they do not change under it.
void threads()
{
    auto play = Hand{};
    LIBERAFX_CHECK(play.host->advance(0, 0) == Result::Ok && play.add(0) == Result::Ok && play.add(1) == Result::Ok);
    constexpr auto kLbFrames = 2000;
    auto reader = std::thread([&] {
        auto expected = std::uint32_t{};
        for (auto number = 1; number <= kLbFrames;)
        {
            const auto* frame = play.frames.take();
            if (!frame)
            {
                std::this_thread::yield();
                continue;
            }
            LIBERAFX_CHECK(frame->number == static_cast<std::uint64_t>(number) && frame->stepCount == 2);
            const auto& values = frame->steps[1].values;
            LIBERAFX_CHECK(values.spawnTotal == expected && values.fieldMappings[(gpu::kLbGpuDiscontinuityRow + 2) * 4] == 1);
            expected += values.spawnCount;
            frame->mappings[0] = 5; // the scene depth, which only the engine has
            LIBERAFX_CHECK(values.spawnTotal + values.spawnCount == expected);
            const auto mine = frame->number;
            LIBERAFX_CHECK(play.frames.give(frame, mine) && !play.frames.give(frame, mine));
            ++number;
        }
    });
    for (auto number = 0; number < kLbFrames; ++number)
    {
        if (number) LIBERAFX_CHECK(play.host->advance(number * 0.01, 0.01) == Result::Ok);
        for (auto begun = play.frames.begin(); begun != Result::Ok; begun = play.frames.begin())
        {
            LIBERAFX_CHECK(begun == Result::Busy);
            std::this_thread::yield();
        }
        LIBERAFX_CHECK(play.frames.begin() == Result::NotReady); // the one before has no end yet
        LIBERAFX_CHECK(play.host->fillGpuFrame(play.frames, input()) == Result::Ok);
        LIBERAFX_CHECK(play.frames.made()->mappings[0] == 0 && play.frames.end() == Result::Ok);
    }
    reader.join();
}
#endif

// Nobody takes them: the ninth is refused before anything has moved. They come out in their order, and then there is room again.
void waiting()
{
    auto play = Hand{};
    LIBERAFX_CHECK(play.frames.end() == Result::NotReady && !play.frames.take() && !play.frames.give(nullptr, 0));
    auto why = std::string{};
    LIBERAFX_CHECK(play.host->fillGpuFrame(play.frames, input(), &why) == Result::NotReady && why.find("begin") != std::string::npos);
    LIBERAFX_CHECK(play.host->advance(0, 0) == Result::Ok && play.add(1) == Result::Ok);
    auto born = std::uint32_t{};
    for (auto number = 1; number <= 8; ++number)
    {
        LIBERAFX_CHECK(play.host->advance(number * 0.1, 0.1) == Result::Ok && play.frames.begin() == Result::Ok);
        LIBERAFX_CHECK(play.host->fillGpuFrame(play.frames, input()) == Result::Ok && play.frames.end() == Result::Ok);
    }
    LIBERAFX_CHECK(play.host->advance(0.9, 0.1) == Result::Ok && play.frames.begin() == Result::Busy);
    for (auto number = 1; number <= 9; ++number)
    {
        if (number == 9) // the time of the frame that was refused is in it
            LIBERAFX_CHECK(play.frames.begin() == Result::Ok && play.host->fillGpuFrame(play.frames, input()) == Result::Ok && play.frames.end() == Result::Ok);
        const auto* frame = play.frames.take();
        LIBERAFX_CHECK(frame && frame->number == static_cast<std::uint64_t>(number) && frame->stepCount == 1);
        LIBERAFX_CHECK(frame->steps[0].values.spawnTotal == born && near(frame->steps[0].values.time, number * 0.1f, 1e-6f));
        born += frame->steps[0].values.spawnCount;
        LIBERAFX_CHECK(play.frames.give(frame, frame->number));
    }
    LIBERAFX_CHECK(born == 27); // 31 a second for 0.9 s
}

// Who has a frame gives it back with its number: the same memory gets the next frames.
void giving()
{
    auto frames = gpu::GpuFrames{};
    const auto take = [&] {
        LIBERAFX_CHECK(frames.begin() == Result::Ok && frames.end() == Result::Ok);
        return frames.take();
    };
    const auto* frame = take();
    const auto first = frame->number;
    LIBERAFX_CHECK(frames.give(frame, first));
    const auto* again = take();
    LIBERAFX_CHECK(again == frame && again->number == first + 1);
    LIBERAFX_CHECK(!frames.give(frame, first)); // a second give that comes late frees nobody's frame
    const auto* other = take();
    LIBERAFX_CHECK(other != again && !frames.give(other, again->number) && !frames.give(again, other->number));

    // The owner goes while two frames are out and one waits: they stay as they are until the last give.
    LIBERAFX_CHECK(frames.begin() == Result::Ok && frames.end() == Result::Ok && frames.begin() == Result::Ok);
    LIBERAFX_CHECK(!frames.close() && !frames.take() && !frames.made() && frames.begin() == Result::NotReady && frames.end() == Result::NotReady);
    auto last = true;
    LIBERAFX_CHECK(again->number == first + 1 && frames.giveLast(again, first + 1, last) && !last);
    LIBERAFX_CHECK(!frames.giveLast(again, first + 1, last) && !last);
    LIBERAFX_CHECK(frames.giveLast(other, first + 2, last) && last && frames.close());
}

// What an input may hold, and whose payload a system has.
void inputs()
{
    auto play = Hand{};
    LIBERAFX_CHECK(play.host->advance(0, 0) == Result::Ok && play.add(1) == Result::Ok && play.frames.begin() == Result::Ok);
    auto in = input();
    in.reserved = 1;
    auto why = std::string{};
    LIBERAFX_CHECK(play.host->fillGpuFrame(play.frames, in, &why) == Result::InvalidArgument && why.find("reserved") != std::string::npos);
    auto cameras = std::vector<LiberaGpuFrameCamera>(LIBERA_GPU_FRAME_MOST_CAMERAS + 1);
    in = input();
    in.cameras = cameras.data();
    in.cameraCount = LIBERA_GPU_FRAME_MOST_CAMERAS + 1;
    LIBERAFX_CHECK(play.host->fillGpuFrame(play.frames, in) == Result::InvalidArgument && play.frames.made()->views.empty());
    --in.cameraCount;
    LIBERAFX_CHECK(play.host->fillGpuFrame(play.frames, in) == Result::Ok && play.frames.made()->views.size() == LIBERA_GPU_FRAME_MOST_CAMERAS);
    LIBERAFX_CHECK(play.frames.end() == Result::Ok);

    auto package = std::make_shared<SpawnablePackage>(scope_life_packages::single());
    package->rootGpuBlock = {1, 2, 3};
    package->templates[0].gpuBlock = {4, 5};
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(SpawnablePackage(*package), {}, host) == Result::Ok && host->advance(0, 0) == Result::Ok);
    const auto from = [&](std::size_t scope) {
        auto payload = made(100);
        payload->package = package; // another object with the same blocks
        payload->scope = scope;
        return gpu::GpuSystem::create(payload, gpu::GpuSystemKind::Particles, 1, 0);
    };
    const auto root = from(0), child = from(1);
    LIBERAFX_CHECK(host->addGpuSystem(child, {}, {}, &why) == Result::InvalidArgument && why.find("another scope") != std::string::npos);
    LIBERAFX_CHECK(host->addGpuSystem(root, {}) == Result::Ok);
    auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, 0};
    scope.containerId[15] = 42;
    for (auto event = SpawnableHostEvent{}; host->popEvent(event);)
        if (event.kind == SpawnableHostEventKind::Spawn && event.instanceId) scope.instanceId = event.instanceId;
    auto over = scope;
    over.instanceId += 1000;
    LIBERAFX_CHECK(host->addGpuSystem(child, over, {}, &why) == Result::InvalidHandle && why.find("over") != std::string::npos);
    LIBERAFX_CHECK(host->addGpuSystem(from(0), scope) == Result::InvalidArgument && host->addGpuSystem(child, scope) == Result::Ok);
}

// Whatever rows a particle keeps, 48 bytes too: its step has work. A plugin once gave these bytes as the size of an element, and nothing ran.
void rows()
{
    for (const auto attributes : {0u, 1u << gpu::kLbGpuParticleColorSlot, 1u << gpu::kLbGpuParticleColorSlot | 1u << gpu::kLbGpuParticleVelocitySlot})
    {
        auto play = Hand{};
        play.payload->programs[1].particleLayout = gpu::gpuParticleLayout(attributes);
        LIBERAFX_CHECK(play.host->advance(0, 0) == Result::Ok && play.add(1) == Result::Ok && play.host->advance(0.1, 0.1) == Result::Ok);
        frame(*play.host, play.frames, input(), [](const LiberaGpuFrame& made) {
            LIBERAFX_CHECK(made.stepCount == 1 && made.steps[0].values.spawnCount == 3);
            auto step = gpu_work::ParticleStepInput{};
            static_assert(sizeof step == sizeof made.steps[0].values);
            std::memcpy(&step, &made.steps[0].values, sizeof step);
            auto builder = gpu_work::Builder{};
            gpu_work::addParticleStep(builder, step, {0, 1, 2, 3, 4, 5});
            LIBERAFX_CHECK(builder.view().dispatchCount == 2); // Spawn and Update
        });
    }
}

// Two hosts in one frame, and one that fails leaves the other alone.
void together()
{
    auto first = Hand{}, second = Hand{};
    for (auto* play : {&first, &second}) LIBERAFX_CHECK(play->host->advance(0, 0) == Result::Ok && play->add(1) == Result::Ok);
    auto& frames = first.frames;
    LIBERAFX_CHECK(frames.begin() == Result::Ok && first.host->fillGpuFrame(frames, input()) == Result::Ok);
    second.payload = made(100);
    second.payload->programs[1].drawMatrix = gpu_payload::MatrixRows{}; // nodes that nobody has
    LIBERAFX_CHECK(second.add(1) == Result::Ok);
    auto why = std::string{};
    LIBERAFX_CHECK(second.host->fillGpuFrame(frames, input(), &why) != Result::Ok && why.find("Draw Matrix") != std::string::npos);
    LIBERAFX_CHECK(frames.made()->systems.size() == 1 && frames.made()->views.size() == 1 && frames.made()->scopes.size() == 1);
    second.systems.pop_back();
    LIBERAFX_CHECK(second.host->fillGpuFrame(frames, input(), &why) == Result::Ok && why.empty() && frames.end() == Result::Ok);
    const auto* frame = frames.take();
    LIBERAFX_CHECK(frame->systemCount == 2 && frame->stepCount == 2 && frame->steps[1].system == 1 && frame->systems[1].scope == 1);
    LIBERAFX_CHECK(frame->scopes[1].views == 1 && frame->steps[1].values.fieldMappings == frame->mappings + gpu::kLbGpuFieldMappingRowCount * 4 && frames.give(frame, frame->number));
}

// One system that cannot be read: the others have not moved, so the next frame has their first step, bursts and events.
void refused()
{
    auto play = Hand{};
    LIBERAFX_CHECK(play.host->advance(0, 0) == Result::Ok && play.add(0) == Result::Ok && play.add(1) == Result::Ok);
    play.payload = made(100);
    play.payload->programs[1].emitterMatrix = gpu_payload::MatrixRows{};
    LIBERAFX_CHECK(play.add(1) == Result::Ok && play.frames.begin() == Result::Ok);
    auto why = std::string{};
    // A source of a system that could be read stays where it was, too.
    play.payload->programs[0].fieldSource = gpu_payload::FieldSource{};
    play.payload->programs[0].fieldSource->slots = 64;
    play.payload->programs[0].fieldSource->tags = {"smoke"};
    const auto source = gpu::GpuSource::points(gpu::loneReadbacks(), *play.payload->programs[0].fieldSource);
    double place[16] = {1, 0, 0, 7, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    LIBERAFX_CHECK(source && source->place(place) && play.host->addGpuSource(source, {}, play.systems[0]->node().data()) == Result::Ok);
    for (auto number = 0; number < 2; ++number)
        LIBERAFX_CHECK(play.host->fillGpuFrame(play.frames, input(), &why) != Result::Ok && why.find("Emitter Matrix") != std::string::npos);
    LIBERAFX_CHECK(play.frames.made()->steps.empty() && play.frames.made()->mappings.empty() && play.frames.end() == Result::Ok);
    const auto* empty = play.frames.take();
    LIBERAFX_CHECK(empty && empty->systemCount == 0 && play.frames.give(empty, empty->number));
    LIBERAFX_CHECK(source->placed()[3] == 7);
    play.systems.pop_back();
    frame(*play.host, play.frames, input(), [](const LiberaGpuFrame& made) {
        LIBERAFX_CHECK(made.stepCount == 2 && made.steps[0].values.spawnCount == 12 && made.steps[0].values.takeEvents == 1);
        LIBERAFX_CHECK(made.steps[1].values.spawnTotal == 0);
    });
    LIBERAFX_CHECK(source->placed()[3] == 0);
}

// After the first frames a frame allocates nothing.
void memory(const std::filesystem::path* directory)
{
    const auto quiet = [](SpawnableHost& host, gpu::GpuFrames& frames, const std::function<void(int)>& advance) {
        auto counted = std::uint64_t{};
        for (auto number = 0; number < 60; ++number)
        {
            advance(number);
            const auto before = liberafx::counting_allocator::gAllocations.load();
            LIBERAFX_CHECK(frames.begin() == Result::Ok && host.fillGpuFrame(frames, input()) == Result::Ok && frames.end() == Result::Ok);
            const auto* made = frames.take();
            LIBERAFX_CHECK(made && made->stepCount && frames.give(made, made->number));
            if (number >= 30) counted += liberafx::counting_allocator::gAllocations.load() - before;
        }
        LIBERAFX_CHECK(counted == 0);
    };
    auto play = Hand{};
    LIBERAFX_CHECK(play.host->advance(0, 0) == Result::Ok && play.add(0) == Result::Ok && play.add(1) == Result::Ok);
    quiet(*play.host, play.frames, [&](int number) {
        if (number) LIBERAFX_CHECK(play.host->advance(number * 0.01, 0.01) == Result::Ok);
    });
    if (!directory) return;
    auto fixed = Play{};
    LIBERAFX_CHECK(open(*directory / "fixed-step/fixed-step.lfxp", fixed));
    quiet(*fixed.host, fixed.frames, [&](int) {
        LIBERAFX_CHECK(fixed.advance(30));
        fixed.events();
    });
}

} // namespace gpu_frame_tests

int main(int count, char** arguments)
{
    using namespace gpu_frame_tests;
    if (count > 1)
    {
        const auto directory = std::filesystem::path(arguments[1]);
        if (!std::filesystem::exists(directory / "fixed-step/fixed-step.lfxp")) return 77;
        fixedSteps(directory);
        stopped(directory);
        movedWhileStopped(directory);
        restedMeanwhile(directory);
        droppedTime(directory);
        warmups(directory);
        fluidWords(directory);
        memory(&directory);
        everyEffect(directory);
        std::puts("PASS: the frame has the values that the engines worked out");
        return 0;
    }
    bursts();
    children();
    admission();
    views();
#ifndef __EMSCRIPTEN__
    threads();
#endif
    waiting();
    giving();
    inputs();
    rows();
    together();
    refused();
    memory(nullptr);
    std::puts("PASS: GPU frames");
    return 0;
}
