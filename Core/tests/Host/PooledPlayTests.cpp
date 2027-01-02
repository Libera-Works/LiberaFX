// Two objects play the same effect one after the other, and the second gets the host that the first gave back. The game must
// hear from the second exactly what a new host tells: no sender, place or value of the object before. Every package of the
// folders given is played so, with its Signals, Properties, seed and place.
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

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
    return log;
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
    return 0;
}
