// #515 (docs/design/effect-node.md, "Pause from the graph"): a Spawnable Group whose Paused is on stands still, and after that it goes on as if
// nothing had been. The measure is the same effect that nobody paused: what the held group does in a frame after the pause is, bit for bit,
// what it did there as many frames earlier as the pause was long. Everything else in the effect does not notice.
// Fixture: `CommentImageSmokeTests --spread-births-fixtures <root>/spread-births` (Tests/SpreadBirthsFixtures.Paused.cs). Without it: skipped (77).
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbGpuFrame.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
using namespace liberafx;
using Id = std::array<std::uint8_t, 16>;
using Names = std::map<std::string, Id>;

auto readNames(const std::filesystem::path& file) -> Names
{
    auto input = std::ifstream(file);
    auto names = Names{};
    auto name = std::string{}, text = std::string{};
    while (input >> name >> text)
    {
        text.erase(std::remove(text.begin(), text.end(), '-'), text.end());
        LIBERAFX_CHECK(text.size() == 32);
        for (auto index = 0u; index < 16; ++index) names[name][index] = static_cast<std::uint8_t>(std::stoul(text.substr(index * 2, 2), nullptr, 16));
    }
    return names;
}

struct Particle final
{
    CpuParticleSnapshot shown{};
    CpuParticleTiming timing{};
};

// What one group shows after a frame.
struct Look final
{
    bool there = false;
    double age = 0, effectAge = 0;
    std::vector<Particle> particles;
    ScopePause pause{};
};

// What the GPU system of a group has to do in a frame.
struct Work final
{
    std::uint32_t flags = 0;
    float blend = 0;
    std::vector<LiberaGpuWorkStepValues> steps;
    std::vector<std::array<float, gpu::kLbGpuFieldMappingRowCount * 4>> mappings;
};

struct Frame final
{
    std::map<std::string, Look> looks;
    std::map<std::string, Work> work;
    std::vector<std::pair<std::string, double>> events; // "<name> <kind>" and the effect time
};

class Play final
{
public:
    Play(const std::filesystem::path& file, const Names& names, double rate, bool interpolate = false) : names_(names), rate_(rate)
    {
        auto input = std::ifstream(file, std::ios::binary);
        const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(input), {}};
        LIBERAFX_CHECK(host::processEffectPlans().get(bytes.data(), bytes.size(), plan_) == Result::Ok);
        LIBERAFX_CHECK(SpawnableHost::create(plan_, SpawnableHostOptions{}, nullptr, 0, host) == Result::Ok);
        LIBERAFX_CHECK(host->setRenderInterpolation(interpolate) == Result::Ok);
        owner(0);
        hold(false);
    }
    void hold(bool on)
    {
        const auto value = on ? 1.0 : 0.0;
        LIBERAFX_CHECK(host->setGameProperty("Hold", &value, 1) == Result::Ok);
    }
    void owner(double x)
    {
        const double matrix[16] = {1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        LIBERAFX_CHECK(host->setOwnerMatrix(matrix, 16) == Result::Ok);
    }
    auto next() -> Frame
    {
        LIBERAFX_CHECK(host->advance(number_ / rate_, number_ ? 1 / rate_ : 0) == Result::Ok);
        ++number_;
        auto out = Frame{};
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);) take(event, out);
        for (const auto& [name, scope] : scopes_) look(name, scope, out.looks[name]);
        work(out);
        return out;
    }
    auto run(int count) -> std::vector<Frame>
    {
        auto out = std::vector<Frame>{};
        while (count-- > 0) out.push_back(next());
        return out;
    }
    std::unique_ptr<SpawnableHost> host;

private:
    void take(const SpawnableHostEvent& event, Frame& out)
    {
        for (const auto* const name : {"held", "other", "early", "late", "long"})
        {
            if (std::memcmp(names_.at(name).data(), event.containerId, 16) != 0) continue;
            out.events.emplace_back(std::string(name) + " " + std::to_string(static_cast<int>(event.kind)), event.time);
            if (event.kind == SpawnableHostEventKind::Spawn)
            {
                auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, event.instanceId};
                std::copy_n(event.containerId, 16, scope.containerId);
                scopes_[name] = scope;
                addGpu(name, scope);
            }
            else if (event.kind == SpawnableHostEventKind::Stop) scopes_.erase(name);
        }
    }
    void addGpu(const std::string& name, const SpawnableScope& scope)
    {
        const auto& templates = plan_->package().templates;
        for (auto index = std::size_t{}; index < templates.size(); ++index)
        {
            if (std::memcmp(templates[index].containerId.data(), scope.containerId, 16) != 0) continue;
            auto payload = std::shared_ptr<const gpu_payload::ScopePayload>{};
            if (plan_->gpu(index + 1, host->featureLevel(), payload) != Result::Ok || !payload || payload->empty()) return;
            LIBERAFX_CHECK(payload->programs.size() == 1);
            users_.push_back(name);
            systems_.push_back(gpu::GpuSystem::create(payload, gpu::GpuSystemKind::Particles, 0, users_.size() - 1));
            LIBERAFX_CHECK(host->addGpuSystem(systems_.back(), scope) == Result::Ok);
        }
    }
    void look(const std::string& name, const SpawnableScope& scope, Look& out) const
    {
        auto clock = ScopeClock{};
        if (host->scopeClock(scope, clock) != Result::Ok) return;
        out.there = true;
        out.age = clock.age;
        out.effectAge = clock.effectAge;
        out.pause = host->scopePause(scope);
        for (;;)
        {
            CpuParticleSnapshot shown[256]{};
            CpuParticleTiming timing[256]{};
            auto written = std::size_t{};
            LIBERAFX_CHECK(host->cpuParticleRead(scope, names_.at(name + "Cpu").data(), out.particles.size(), shown, timing, 256, written) == Result::Ok);
            for (auto index = std::size_t{}; index < written; ++index) out.particles.push_back({shown[index], timing[index]});
            if (written < 256) return;
        }
    }
    void work(Frame& out)
    {
        LIBERAFX_CHECK(frames_.begin() == Result::Ok);
        auto why = std::string{};
        const auto result = host->fillGpuFrame(frames_, {sizeof(LiberaGpuFrameInput), 0, nullptr, 0, 0}, &why);
        if (result != Result::Ok) std::fprintf(stderr, "%s\n", why.c_str());
        LIBERAFX_CHECK(result == Result::Ok && frames_.end() == Result::Ok);
        const auto* const made = frames_.take();
        LIBERAFX_CHECK(made);
        for (auto index = 0u; index < made->systemCount; ++index)
        {
            auto& each = out.work[users_[static_cast<std::size_t>(made->systems[index].user)]];
            each.flags = made->systems[index].flags;
            each.blend = made->scopes[made->systems[index].scope].blend;
        }
        for (auto index = 0u; index < made->stepCount; ++index)
        {
            const auto& step = made->steps[index];
            auto& each = out.work[users_[static_cast<std::size_t>(made->systems[step.system].user)]];
            each.steps.push_back(step.values);
            each.steps.back().fieldMappings = nullptr; // compared below as numbers
            std::copy_n(made->mappings + step.mappings, gpu::kLbGpuFieldMappingRowCount * 4, each.mappings.emplace_back().begin());
        }
        LIBERAFX_CHECK(frames_.give(made, made->number));
    }

    const Names& names_;
    double rate_;
    int number_ = 0;
    std::shared_ptr<const host::EffectPlan> plan_;
    gpu::GpuFrames frames_;
    std::map<std::string, SpawnableScope> scopes_;
    std::vector<std::string> users_;
    std::vector<std::shared_ptr<gpu::GpuSystem>> systems_;
};

void same(const Look& left, const Look& right)
{
    LIBERAFX_CHECK(left.there == right.there && left.age == right.age && left.effectAge == right.effectAge);
    LIBERAFX_CHECK(left.particles.size() == right.particles.size());
    for (auto index = std::size_t{}; index < left.particles.size(); ++index)
        LIBERAFX_CHECK(std::memcmp(&left.particles[index].shown, &right.particles[index].shown, sizeof(CpuParticleSnapshot)) == 0 &&
            std::memcmp(&left.particles[index].timing, &right.particles[index].timing, sizeof(CpuParticleTiming)) == 0);
}

void same(const Work& left, const Work& right)
{
    LIBERAFX_CHECK(left.flags == right.flags && left.steps.size() == right.steps.size() && left.mappings == right.mappings);
    for (auto index = std::size_t{}; index < left.steps.size(); ++index)
        LIBERAFX_CHECK(std::memcmp(&left.steps[index], &right.steps[index], sizeof left.steps[index]) == 0);
}

auto events(const std::vector<Frame>& frames, double later, double from) -> std::vector<std::string>
{
    auto out = std::vector<std::string>{};
    for (const auto& frame : frames)
        for (const auto& [what, time] : frame.events)
        {
            const auto own = what.rfind("other", 0) != 0 && time > from + 1e-9 ? time - later : time;
            char text[96];
            std::snprintf(text, sizeof text, "%s %.9f", what.c_str(), own);
            out.emplace_back(text);
        }
    std::sort(out.begin(), out.end());
    return out;
}

// Held for 2 s from 1 s on.
void likeNever(const std::filesystem::path& file, const Names& names, int rate)
{
    const auto begin = rate, length = 2 * rate, all = 6 * rate;
    auto never = Play(file, names, rate), paused = Play(file, names, rate);
    const auto expected = never.run(all + 1);
    auto got = paused.run(begin + 1);
    paused.hold(true);
    for (const auto& frame : paused.run(length)) got.push_back(frame);
    paused.hold(false);
    for (const auto& frame : paused.run(all - begin - length)) got.push_back(frame);

    auto births = std::size_t{};
    for (auto number = 0; number <= all; ++number)
    {
        const auto& now = got[static_cast<std::size_t>(number)];
        const auto standing = number > begin && number <= begin + length;
        const auto& then = expected[static_cast<std::size_t>(number <= begin ? number : standing ? begin : number - length)];
        for (const auto* const name : {"held", "early", "late", "long"})
        {
            const auto left = now.looks.find(name), right = then.looks.find(name);
            LIBERAFX_CHECK((left != now.looks.end()) == (right != then.looks.end()));
            if (left == now.looks.end()) continue;
            same(left->second, right->second);
            LIBERAFX_CHECK(left->second.pause.can);
            if (standing)
            {
                LIBERAFX_CHECK(left->second.pause.picture != 0);
                const auto& before = got[static_cast<std::size_t>(number - 1)].looks.at(name).pause.picture;
                LIBERAFX_CHECK(number == begin + 1 || left->second.pause.picture == before); // one picture for the whole pause
            }
            else LIBERAFX_CHECK(left->second.pause.picture == 0);
            LIBERAFX_CHECK(std::fabs(number / static_cast<double>(rate) - left->second.pause.start - left->second.age) < 1e-9);
        }
        // The other group is where it always was, and nobody has to ask for it again.
        same(now.looks.at("other"), expected[static_cast<std::size_t>(number)].looks.at("other"));
        LIBERAFX_CHECK(!now.looks.at("other").pause.can);
        same(now.work.at("other"), expected[static_cast<std::size_t>(number)].work.at("other"));
        // Its GPU particles: nothing to do, and nothing that clears or stops them.
        if (const auto work = now.work.find("held"); standing) LIBERAFX_CHECK(work != now.work.end() && work->second.steps.empty() && work->second.flags == 0);
        else if (work != now.work.end() && work->second.flags == 0 && then.work.count("held"))
        {
            same(work->second, then.work.at("held"));
            births += work->second.steps.size();
        }
    }
    LIBERAFX_CHECK(births > 0);
    LIBERAFX_CHECK(events(got, 2, 1) == events(expected, 2, 100));
    LIBERAFX_CHECK(!got[static_cast<std::size_t>(begin)].looks.at("long").particles.empty() && !got[static_cast<std::size_t>(begin)].looks.count("late"));
    auto late = false;
    for (const auto& frame : got) late |= frame.looks.count("late") != 0;
    LIBERAFX_CHECK(late); // the start that waited came
    std::printf("PASS: %s: after 2 s of Paused everything is as it was 2 s earlier without it\n", file.filename().string().c_str());
}

// The owner goes elsewhere meanwhile. That is no way for births, and the time that stood still has none (#638 for one group).
void noBirthsOfThePause(const std::filesystem::path& file, const Names& names)
{
    auto never = Play(file, names, 60), paused = Play(file, names, 60);
    (void)never.run(61);
    const auto expected = never.next();
    (void)paused.run(61);
    paused.hold(true);
    const auto before = paused.next();
    for (auto x = 1; x <= 50; ++x)
    {
        paused.owner(x);
        const auto frame = paused.next();
        same(frame.looks.at("held"), before.looks.at("held")); // it does not follow
        LIBERAFX_CHECK(frame.looks.at("held").pause.picture == before.looks.at("held").pause.picture);
    }
    paused.hold(false);
    const auto after = paused.next();
    const auto& now = after.looks.at("held").particles;
    LIBERAFX_CHECK(now.size() == expected.looks.at("held").particles.size());
    const auto last = before.looks.at("held").particles.back().shown.id;
    auto born = 0;
    for (const auto& particle : now)
    {
        if (particle.shown.id <= last)
        {
            LIBERAFX_CHECK(particle.shown.position[0] == 0);
            continue;
        }
        ++born;
        LIBERAFX_CHECK(particle.timing.age == 0 && std::fabs(particle.shown.position[0] - 50) < 1e-4f);
    }
    LIBERAFX_CHECK(born >= 9 && born <= 11); // one frame of 600 a second
    const auto& work = after.work.at("held");
    LIBERAFX_CHECK(work.steps.size() == 1 && expected.work.at("held").steps.size() == 1);
    LIBERAFX_CHECK(work.steps[0].spawnTotal == expected.work.at("held").steps[0].spawnTotal);
    for (auto row = gpu::kLbGpuBirthRow * 4; row < (gpu::kLbGpuBirthRow + gpu::kLbGpuBirthRowCount) * 4; ++row) LIBERAFX_CHECK(work.mappings[0][static_cast<std::size_t>(row)] == 0); // not spread
    std::puts("PASS: no births for the time of the pause, and none along the way of its owner");
}

// Its owner ends while it is held: then it is held no longer, or the effect would never end.
void endsWithItsOwner(const std::filesystem::path& file, const Names& names)
{
    auto play = Play(file, names, 60);
    (void)play.run(61);
    play.hold(true);
    (void)play.run(60);
    LIBERAFX_CHECK(!play.host->rootFinished() && play.host->finish() == Result::Ok);
    for (auto frame = 0; frame < 60 * 12 && !play.host->rootFinished(); ++frame) (void)play.next();
    LIBERAFX_CHECK(play.host->rootFinished());
    std::puts("PASS: an effect that ends takes what is held with it");
}

// Drawn between two steps, the picture still moves in the first frame after the last step. Then it rests, and is drawn as that step left it.
void restsBetweenSteps(const std::filesystem::path& file, const Names& names)
{
    auto play = Play(file, names, 144, true);
    (void)play.run(145);
    play.hold(true);
    const auto frames = play.run(40);
    const auto& rest = frames.back();
    const auto picture = rest.looks.at("held").pause.picture;
    LIBERAFX_CHECK(picture != 0 && rest.work.at("held").blend == 1.0f);
    for (auto index = std::size_t{10}; index < frames.size(); ++index)
    {
        LIBERAFX_CHECK(frames[index].looks.at("held").pause.picture == picture && frames[index].work.at("held").steps.empty());
        same(frames[index].looks.at("held"), rest.looks.at("held"));
    }
    std::puts("PASS: a picture between two steps comes to rest");
}
} // namespace

auto main(int count, char** values) -> int
{
    const auto directory = std::filesystem::path(count > 1 ? values[1] : "");
    const auto file = directory / "paused-group.lfxp", fixed = directory / "paused-group-fixed.lfxp";
    if (count < 2 || !std::filesystem::exists(file))
    {
        std::puts("SKIP: no paused-group.lfxp");
        return 77;
    }
    const auto names = readNames(directory / "paused-group.txt");
    likeNever(file, names, 60);
    likeNever(file, names, 30);
    likeNever(fixed, names, 60);
    likeNever(fixed, names, 30); // two steps a frame
    noBirthsOfThePause(file, names);
    endsWithItsOwner(file, names);
    restsBetweenSteps(fixed, names);
    return 0;
}
