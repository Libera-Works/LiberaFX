// Two objects play the same effect one after the other, and the second gets the host that the first gave back. The game must
// hear from the second exactly what a new host tells: no sender, place or value of the object before. Every package of the
// folders given is played so, with its Signals, Properties, seed and place.
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include "../Package/PackageBlockEncoder.h"
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace liberafx;
using Bytes = std::vector<std::uint8_t>;
using Log = std::vector<std::string>;

struct Seen final { int packages = 0, lines = 0, fromInstances = 0, notPooled = 0; };

auto readFile(const std::filesystem::path& path) -> Bytes
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
auto number(double value) -> std::string
{
    char text[40];
    std::snprintf(text, sizeof text, " %.17g", value);
    return text;
}

// What the game reads after a call, as text. The ID of the play is the host's own, and no line names it.
void listen(SpawnableHost& host, const std::string& when, Log& log, Seen& seen)
{
    for (auto event = SpawnableHostEvent{}; host.popEvent(event);)
        log.push_back(when + " event " + std::to_string(static_cast<int>(event.kind)) + " instance " + std::to_string(event.instanceId) +
                      " in " + std::to_string(event.parentInstanceId) + " seed " + std::to_string(event.seed) + number(event.time));
    const auto& ports = host.package().gameIoPorts;
    for (auto event = NamedIoEvent{}; host.popGameIoEvent(event);)
    {
        LIBERAFX_CHECK(event.effect == host.effectId());
        auto line = when + " port " + std::to_string(event.portIndex) + " of " + std::to_string(event.identity.instanceId) + " sent by " +
                    std::to_string(event.instance);
        for (const auto value : event.values) line += number(value);
        for (const auto value : event.position) line += number(value);
        if (event.instance) ++seen.fromInstances;
        if (event.kind == NamedIoKind::OutputSignal)
            for (const auto& port : ports)
            {
                if (port.kind != static_cast<std::uint8_t>(NamedIoKind::OutputProperty)) continue;
                double values[16]{};
                auto width = std::uint8_t{};
                const auto result = host.eventProperty(event, port.name.c_str(), values, width);
                line += " " + port.name + ":" + std::to_string(static_cast<int>(result));
                for (auto lane = 0u; lane < width; ++lane) line += number(values[lane]);
            }
        log.push_back(std::move(line));
    }
}

// Every counter of the statistics that is not 0.
auto counted(const SpawnableHost& host) -> std::string
{
    auto counters = std::array<std::uint64_t, static_cast<std::size_t>(StatisticsCounter::Count)>{};
    LIBERAFX_CHECK(host.counters(counters) == Result::Ok);
    auto line = std::string("counted");
    for (auto index = std::size_t{}; index < counters.size(); ++index)
        if (counters[index]) line += " " + std::to_string(index) + ":" + std::to_string(counters[index]);
    return line;
}

// One object: its seed, place and values follow from `object`, so that two objects differ in everything the game gives.
auto play(SpawnableHost& host, double object, const std::shared_ptr<GlobalGameIo>& globals, Seen& seen) -> Log
{
    auto log = Log{};
    const auto say = [&](const char* what, Result result) { log.push_back(std::string(what) + " " + std::to_string(static_cast<int>(result))); };
    if (globals && host.usesGlobalGameIo()) LIBERAFX_CHECK(host.setGlobalGameIo(globals) == Result::Ok);
    say("seed", host.setSeed(static_cast<std::uint32_t>(object)));
    const double place[16]{1, 0, 0, object, 0, 1, 0, -object, 0, 0, 1, object / 2, 0, 0, 0, 1};
    say("place", host.setOwnerMatrix(place, 16));
    const auto ports = host.package().gameIoPorts;
    double values[16]{};
    for (auto lane = 0; lane < 16; ++lane) values[lane] = object + lane;
    for (const auto& port : ports)
        if (port.kind == static_cast<std::uint8_t>(NamedIoKind::InputProperty) && port.width >= 1 && port.width <= 4)
            say("value", host.setGameProperty(port.name.c_str(), values, port.width));
    const auto end = object < 2 ? 40 : 60; // the first object goes while things run
    for (auto frame = 0; frame < end; ++frame)
    {
        const auto when = std::to_string(frame);
        const auto result = host.advance(frame / 30.0, frame ? 1 / 30.0 : 0);
        if (result != Result::Ok) say((when + " advance").c_str(), result);
        listen(host, when, log, seen);
        if (frame % 7 != 3) continue;
        for (const auto& port : ports)
        {
            if (port.kind != static_cast<std::uint8_t>(NamedIoKind::InputSignal)) continue;
            auto sent = host.fireGameSignal(port.name.c_str());
            for (auto width = std::size_t{1}; sent != Result::Ok && width <= 4; ++width) sent = host.fireGameSignal(port.name.c_str(), values, width);
            say("Signal", sent);
            listen(host, when + " after " + port.name, log, seen);
        }
    }
    log.push_back(counted(host));
    return log;
}

// The first object plays at a tier that stops the group, the second at one that does not.
void stoppedGroup()
{
    auto package = scope_life_packages::listening();
    package.rootRenderConfiguration = blocks::test::drawBlock(
        R"({"type":"render_config","simulationStops":[{"kind":"spawnable","container":"00000000-0000-0000-0000-00000000002a","tiers":1,"offAt":0}]})");
    auto options = SpawnableHostPoolOptions{};
    options.capacity = options.maximumCapacity = 1;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(package, options, pool) == Result::Ok);
    for (const auto tier : {HostQualityTier::Low, HostQualityTier::High})
    {
        auto lease = SpawnableHostLease{};
        auto* host = static_cast<SpawnableHost*>(nullptr);
        LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
        auto quality = HostQualitySnapshot{};
        quality.availability = HostQualityAvailability::Known;
        quality.tier = tier;
        quality.frameSerial = 1;
        LIBERAFX_CHECK(host->setHostQuality(quality) == Result::Ok);
        for (auto frame = 0; frame < 4; ++frame) LIBERAFX_CHECK(host->advance(frame * 0.25, frame ? 0.25 : 0) == Result::Ok);
        const auto told = counted(*host);
        if ((told == "counted") != (tier == HostQualityTier::High)) std::fprintf(stderr, "tier %d: %s\n", static_cast<int>(tier), told.c_str());
        LIBERAFX_CHECK((told == "counted") == (tier == HostQualityTier::High));
        LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    }
}

// The first object gives the picture that colours the points of a shape, the second none: it has the colours of a new host.
void pictureOfTheFirst(const std::filesystem::path& file)
{
    const auto bytes = readFile(file);
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    auto options = SpawnableHostPoolOptions{};
    options.capacity = options.maximumCapacity = 1;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(package, options, pool) == Result::Ok);
    auto lease = SpawnableHostLease{};
    auto* host = static_cast<SpawnableHost*>(nullptr);
    LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    const auto pictures = host->pointSetTextureIdentities();
    LIBERAFX_CHECK(!pictures.empty());
    const std::uint8_t red[4]{255, 0, 0, 255};
    for (const auto& picture : pictures) LIBERAFX_CHECK(host->setPointSetTexture(picture.c_str(), 1, 1, red, false) == Result::Ok);
    const auto colours = [](SpawnableHost& target) {
        LIBERAFX_CHECK(target.advance(0, 0) == Result::Ok);
        auto points = std::vector<float>{};
        auto primitives = std::vector<std::uint32_t>{};
        auto primitive = std::uint8_t{};
        LIBERAFX_CHECK(target.freezePointSet(0, points, primitives, primitive) == Result::Ok && !points.empty());
        return points;
    };
    const auto painted = colours(*host);
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok && pool->acquire(lease, host) == Result::Ok);
    auto alone = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(package, {}, alone) == Result::Ok);
    const auto wanted = colours(*alone);
    LIBERAFX_CHECK(painted != wanted && colours(*host) == wanted);
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
}

// What becomes of everything the game or an engine can set, when the host is used again. A new setter of SpawnableHost has
// to come here with its answer: then somebody has thought of it.
void everySetterHasAnAnswer(const char* header)
{
    const auto play = std::vector<std::string>{ // gone with the play: HostPlay, or emptied by resetForPoolReuse
        "setTimeScale", "setValuedSignalFiringsPerFrame", "setSeed", "setTrulyRandomSeed", "setSharedSeed", "setRenderInterpolation", "setOwnerMatrix",
        "setOrigin", "setCoordinateBasis", "setHostQuality", "setBudgetPriority", "setGameTags", "setHidden", "setFrozen",
        "setOwnerHidden", "setPaused", "setBoneOwner", "setGlobalSender", "setGlobalGameIo", "setStateSignals", "setDebugHooks",
        "setGameProperty", "setStartGameProperty", "setGameSpatialProperty", "setInstanceProperty", "setNodeParameter", "setNodeParameters",
        "setGpuFieldSource", "setGpuFieldSourceDrawMatrix", "setFluidFieldSource", "setFluidGrid", "setParticleFieldSource",
        "setFieldSourceScope", "setPointSetTexture", "setPointSetMesh", "setPointSetMeshSkin", "setPointSetMeshPose",
        "setPointSetMeshSections", "setPointSetMeshMorphs", "setPointSetMeshMorphWeights", "setPointSetCurve", "setPointSetPoints",
        "setPointSetBones", "setPointSetBonePose", "setGpuPointSet"};
    const auto host = std::vector<std::string>{ // stays: it says where the host runs and not what it plays
        "setRenderer", "setCostTiming"};
    const auto bytes = readFile(header);
    const auto text = std::string(bytes.begin(), bytes.end());
    auto found = std::vector<std::string>{};
    for (auto at = text.find(" set"); at != std::string::npos; at = text.find(" set", at + 1))
    {
        const auto end = text.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ", at + 1);
        const auto before = text.rfind('\n', at);
        const auto line = text.substr(before + 1, at - before - 1);
        if (end == std::string::npos || text[end] != '(' || line.find_first_not_of(' ') != 4 || line.find("//") != std::string::npos) continue;
        auto name = text.substr(at + 1, end - at - 1);
        if (name == "setGamePropertyAt" || (name.size() > 4 && name.compare(name.size() - 4, 4, "Impl") == 0)) continue; // the work of the public ones
        if (std::find(found.begin(), found.end(), name) == found.end()) found.push_back(std::move(name));
    }
    auto missing = 0;
    for (const auto& name : found)
        if (std::find(play.begin(), play.end(), name) == play.end() && std::find(host.begin(), host.end(), name) == host.end())
            std::fprintf(stderr, "%s: does it go with the play or stay with the host? See LbSpawnableHostPlay.h\n", name.c_str()), ++missing;
    LIBERAFX_CHECK(missing == 0);
    if (found.size() != play.size() + host.size()) std::fprintf(stderr, "%zu setters, %zu answers\n", found.size(), play.size() + host.size());
    LIBERAFX_CHECK(found.size() == play.size() + host.size()); // no answer for a setter that is gone
}

void secondObject(const std::string& name, const SpawnablePackage& package, const std::shared_ptr<GlobalGameIo>& globals, Seen& seen)
{
    auto alone = std::unique_ptr<SpawnableHost>{};
    if (SpawnableHost::create(package, {}, alone) != Result::Ok) return; // a custom node that is not registered here
    if (!alone->supportsPoolReuse())
    {
        ++seen.notPooled;
        return;
    }
    auto options = SpawnableHostPoolOptions{};
    options.capacity = options.maximumCapacity = 1;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(package, options, pool) == Result::Ok);
    auto lease = SpawnableHostLease{};
    auto* host = static_cast<SpawnableHost*>(nullptr);
    auto unread = Seen{};
    LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    const auto before = host;
    static_cast<void>(play(*host, 1, globals, unread));
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok && pool->acquire(lease, host) == Result::Ok && host == before);
    const auto wanted = play(*alone, 2, globals, seen), got = play(*host, 2, globals, unread);
    const auto lines = std::max(wanted.size(), got.size());
    for (auto line = std::size_t{}; line < lines; ++line)
    {
        const auto left = line < got.size() ? got[line] : "nothing", right = line < wanted.size() ? wanted[line] : "nothing";
        if (left == right) continue;
        std::fprintf(stderr, "%s: the second object tells\n  %s\nand a new host\n  %s\n", name.c_str(), left.c_str(), right.c_str());
        LIBERAFX_CHECK(left == right);
    }
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    ++seen.packages;
    seen.lines += static_cast<int>(lines);
}
} // namespace

int main(int count, char** arguments)
{
    auto globals = std::shared_ptr<GlobalGameIo>{};
    LIBERAFX_CHECK(count > 1 && GlobalGameIo::create(globals) == Result::Ok);
    auto seen = Seen{};
    for (auto index = 1; index < count; ++index)
    {
        auto files = std::vector<std::filesystem::path>{};
        for (const auto& entry : std::filesystem::directory_iterator(arguments[index]))
            if (entry.path().extension() == ".lfxp") files.push_back(entry.path());
        std::sort(files.begin(), files.end());
        for (const auto& file : files)
        {
            const auto bytes = readFile(file);
            auto package = SpawnablePackage{};
            if (loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok) secondObject(file.filename().string(), package, globals, seen);
        }
    }
    std::printf("Second objects: %d packages, %d lines, %d Signals or values from instances, %d packages without a pool.\n",
                seen.packages, seen.lines, seen.fromInstances, seen.notPooled);
    LIBERAFX_CHECK(seen.packages > 20 && seen.fromInstances > 0);
    stoppedGroup();
    everySetterHasAnAnswer(LIBERAFX_SPAWNABLE_HOST_HEADER);
    pictureOfTheFirst(std::filesystem::path(arguments[1]).parent_path() / "morph" / "point-set-texture.lfxp");
    return 0;
}
