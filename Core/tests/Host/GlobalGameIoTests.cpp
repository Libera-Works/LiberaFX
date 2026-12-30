// #290 (docs/design/global-game-io.md §8): what the game sets once reaches every effect. The packages and their list come
// from Tests/GlobalGameIoTests.cs (WriteNativeFixtures).
#include "GlobalGameIoTestSupport.h"
#include "../../Source/Host/LbNamedIoEventRing.h"
#include "../../Source/Host/LbSignalProperties.h"

using namespace global_game_io_tests;
namespace {
// A value set before an effect is born is there in its first step, and in what starts at time 0.
void valueBeforeBirth(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK, "set");
    auto first = Host(data.effect);
    world.step({first.value});
    auto events = first.events();
    require(count(events, "WindNow") == 1 && last(events, "WindNow") == vec(4, 5, 6), "the first step has the value");
    require(count(events, "Born") == 1 && last(events, "Born") == vec(4, 5, 6), "and the Signal at time 0");
    // Born later: the same. Set meanwhile: from the next advance on.
    require(globals.set(kLbWind, {7, 8, 9}) == LIBERA_OK, "set again");
    auto second = Host(data.effect);
    world.step({first.value, second.value});
    require(last(first.events(), "WindNow") == vec(7, 8, 9) && last(second.events(), "Born") == vec(7, 8, 9), "both have the new value");
    // The initial value of the list, and back to it.
    double now[16]{};
    auto width = std::uint32_t{};
    require(libera_global_io_clear_property(globals.value, kLbWind.data()) == LIBERA_OK &&
            libera_global_io_get_property(globals.value, kLbWind.data(), kLbNumeric, now, &width) == LIBERA_OK && width == 3 && now[2] == 3,
            "clear gives the initial value");
    world.step({first.value, second.value});
    require(last(first.events(), "WindNow") == vec(1, 2, 3), "the effects too");
    // Without a store an effect has its package's values.
    require(globals.set(kLbWind, {7, 8, 9}) == LIBERA_OK, "set");
    world.step({first.value});
    require(last(first.events(), "WindNow") == vec(7, 8, 9), "set");
    world.use(0);
    world.step({first.value});
    require(last(first.events(), "WindNow") == vec(1, 2, 3), "no store: the package's value");
}

// The list decides over the package; without a list the package's value holds and a value can still be set.
void listAndPackage(const Fixtures& data)
{
    auto text = std::string(data.list.begin(), data.list.end());
    const auto swap = [&](std::string from, const std::string& to) {
        const auto at = text.find(from);
        require(at != std::string::npos, "the list has " + from);
        text.replace(at, from.size(), to);
    };
    auto globals = Globals();
    auto world = World(0, globals.value);
    auto host = Host(data.effect);
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_NODE_NOT_FOUND, "nobody knows the id yet");
    const auto known = [&](const Id& id, std::uint32_t kind, std::uint32_t type, std::uint32_t listed, const std::string& name) {
        auto is = std::array<std::uint32_t, 3>{99, 99, 99};
        char text[80]{};
        auto length = std::uint64_t{};
        return libera_global_io_describe(globals.value, id.data(), &is[0], &is[1], &is[2], text, sizeof(text), &length) == LIBERA_OK &&
            is == std::array<std::uint32_t, 3>{kind, type, listed} && text == name && length == name.size();
    };
    auto uses = std::uint32_t{};
    require(!known(kLbWind, 0, 2, 0, "WindDirection") && libera_spawnable_host_uses_global_io(host.value, &uses) == LIBERA_OK && uses == 1,
            "but the effect says that it needs a store");
    world.step({host.value});
    require(last(host.events(), "WindNow") == vec(1, 2, 3), "the package's value");
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK, "the effect brought the entry");
    require(known(kLbWind, LIBERA_GLOBAL_INPUT_PROPERTY, 2, 0, "WindDirection"), "with its name, not listed");
    world.step({host.value});
    require(last(host.events(), "WindNow") == vec(4, 5, 6), "set without a list");
    auto found = Id{};
    require(libera_global_io_find(globals.value, "WindDirection", LIBERA_GLOBAL_INPUT_PROPERTY, found.data()) == LIBERA_NODE_NOT_FOUND, "no list, no names");
    globals.load(data.list);
    require(libera_global_io_find(globals.value, "winddirection", LIBERA_GLOBAL_INPUT_PROPERTY, found.data()) == LIBERA_OK && found == kLbWind, "a name of the list");
    require(known(kLbWind, LIBERA_GLOBAL_INPUT_PROPERTY, 2, 1, "WindDirection") && known(kLbStrike, LIBERA_GLOBAL_INPUT_SIGNAL, 255, 1, "Lightning"), "listed");
    {
        char text[13]{};
        std::uint32_t kind = 0, type = 0, listed = 0;
        auto length = std::uint64_t{};
        require(libera_global_io_describe(globals.value, kLbWind.data(), &kind, &type, &listed, text, sizeof(text), &length) ==
                LIBERA_INSUFFICIENT_WORK && length == 13 && type == 2 && text[0] == 0, "no room for the name and its end");
    }
    world.step({host.value});
    require(last(host.events(), "WindNow").empty(), "the game's value survives the list");
    // Another type now: the effect keeps its package's value, hears nothing, and can be asked.
    swap("\"Vector3\"", "\"Vector4\"");
    const auto start = text.find("\"initial\"");
    const auto end = text.find(']', start);
    text.replace(start, end + 1 - start, "\"initial\": [9, 9, 9, 9]");
    globals.load({text.begin(), text.end()});
    world.step({host.value});
    auto mismatches = std::uint32_t{};
    require(last(host.events(), "WindNow") == vec(1, 2, 3), "another type: the package's value");
    require(libera_spawnable_host_global_io_mismatches(host.value, &mismatches) == LIBERA_OK && mismatches == 1 &&
            globals.statistics().typeMismatches == 1, "and it is counted");
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_INVALID_VALUE_TYPE, "the width is the list's");
    globals.load(data.list);
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK, "the old type is back");
    world.step({host.value});
    require(last(host.events(), "WindNow") == vec(4, 5, 6) &&
            libera_spawnable_host_global_io_mismatches(host.value, &mismatches) == LIBERA_OK && mismatches == 0, "the effect reads it again");
    // A broken list changes nothing.
    char message[256]{};
    require(libera_global_io_load_list(globals.value, data.list.data(), data.list.size(), message, sizeof message) == LIBERA_INVALID_ARGUMENT &&
            std::string(message) == "The project's list of globals was made by an older tool: convert project.lfxsettings again.", "a game reads no JSON");
    const auto block = converted(data.list);
    for (auto size = std::size_t{}; size < block.size(); ++size)
        require(libera_global_io_load_list(globals.value, block.data(), size, nullptr, 0) == LIBERA_INVALID_ARGUMENT, "a block that is cut off");
    world.step({host.value});
    require(last(host.events(), "WindNow").empty(), "nothing changed");
}

// What the conversion refuses, and says; the values of a type come out as they went in.
void conversion(const Fixtures&)
{
    const auto entry = [](const std::string& rest, const char* id = "a1b2c3d4-e5f6-4789-8abc-def012345678") {
        return "{\"id\":\"" + std::string(id) + "\"" + rest + "}";
    };
    const auto convert = [](const std::string& text, Bytes& block, std::string& message) {
        char said[256]{};
        auto size = std::uint64_t{};
        block.assign(4096, 0);
        const auto result = libera_global_io_convert_list(reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), block.data(), block.size(), &size, said, sizeof said);
        block.resize(size);
        message = said;
        return result;
    };
    const auto list = [](const std::string& entries) { return "{\"globalGameIo\":[" + entries + "]}"; };
    const auto wind = std::string(R"(,"name":"Wind","kind":"inputProperty","type":"Vector3")");
    auto block = Bytes{};
    auto message = std::string{};
    for (const auto& [text, says] : std::vector<std::pair<std::string, std::string>>{
             {"{", "not valid JSON"}, {"[]", "not valid JSON"}, {R"({"globalGameIo":{}})", "is no list"}, {list("1"), "Entry 1 of the globals is no object."},
             {list(entry(wind, "x")), "'Wind', has no valid id"}, {list(entry(wind, "00000000-0000-0000-0000-000000000000")), "has no valid id"},
             {list(entry(R"(,"kind":"inputSignal")")), "has no valid name"}, {list(entry(R"(,"name":"A","kind":"other")")), "neither an Input Property nor a Signal"},
             {list(entry(R"(,"name":"A","kind":"inputProperty")")), "has no type"}, {list(entry(R"(,"name":"A","kind":"inputSignal","type":"Text")")), "has an unknown type"},
             {list(entry(wind + R"(,"initial":[1,2])")), "does not fit its type"}, {list(entry(wind + R"(,"initial":[1,2,1e60])")), "does not fit its type"},
             {list(entry(wind) + "," + entry(wind)), "Entry 2 of the globals, 'Wind', has the id of another one."}})
        require(convert(text, block, message) == LIBERA_INVALID_ARGUMENT && block.empty() && message.find(says) != std::string::npos, text + ": " + message);
    require(convert("{}", block, message) == LIBERA_OK, "a project without globals");
    require(libera_global_io_load_list(Globals().value, block.data(), block.size(), nullptr, 0) == LIBERA_OK, "and its empty list");

    // One of each type, with and without an initial value.
    const auto types = std::vector<std::pair<std::string, Bytes>>{{"Float", {5}}, {"Vector2", {5, 6}}, {"Vector3", {5, 6, 7}}, {"Vector4", {5, 6, 7, 8}},
        {"Color", {5, 6, 7, 8}}, {"Matrix", {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}}, {"Bool", {1}}, {"WorldPosition", {5, 6, 7}}};
    for (const auto& [type, values] : types)
        for (const auto given : {true, false})
        {
            auto initial = std::string{};
            for (const auto value : values) initial += (initial.empty() ? "" : ",") + std::to_string(value);
            if (type == "Bool") initial = "true";
            else if (values.size() > 1) initial = "[" + initial + "]";
            const auto text = list(entry(R"(,"name":"Wert \u00fc","kind":"inputProperty","type":")" + type + "\"" + (given ? ",\"initial\":" + initial : "")));
            require(convert(text, block, message) == LIBERA_OK, type + ": " + message);
            auto globals = Globals();
            require(libera_global_io_load_list(globals.value, block.data(), block.size(), nullptr, 0) == LIBERA_OK, type);
            double now[16]{};
            auto width = std::uint32_t{};
            require(libera_global_io_get_property(globals.value, kLbWind.data(), kLbNumeric, now, &width) == LIBERA_OK && width == values.size(), type + ": its width");
            for (auto lane = std::size_t{}; lane < values.size(); ++lane)
                require(now[lane] == (given ? values[lane] : type == "Matrix" && lane % 5 == 0 ? 1 : 0), type + ": its initial value");
        }
}

void refusals(const Fixtures& data)
{
    auto globals = Globals(data.list);
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    double now[16]{};
    auto width = std::uint32_t{};
    require(globals.set(id(0x77), {}) == LIBERA_NODE_NOT_FOUND && globals.fire(id(0x77)) == LIBERA_NODE_NOT_FOUND, "an unknown id");
    require(globals.set(kLbStrike, {}) == LIBERA_NODE_NOT_FOUND && globals.fire(kLbWind) == LIBERA_NODE_NOT_FOUND, "another kind");
    require(globals.set(kLbWind, {1, nan, 1}) == LIBERA_NON_FINITE && globals.fire(kLbHit, nan) == LIBERA_NON_FINITE, "not a number");
    require(libera_global_io_set_property(globals.value, kLbWind.data(), kLbNumeric, now, 4) == LIBERA_INVALID_VALUE_TYPE, "another width");
    require(globals.fire(kLbHit) == LIBERA_INVALID_VALUE_TYPE && globals.fire(kLbStrike, 1) == LIBERA_INVALID_VALUE_TYPE, "a Signal's value");
    require(libera_global_io_get_property(globals.value, kLbWind.data(), kLbNumeric, now, &width) == LIBERA_OK && now[0] == 1, "nothing changed");
    require(libera_global_io_clear_property(12345, kLbWind.data()) == LIBERA_INVALID_HANDLE, "a wrong handle");
}

// Each Signal once to every effect, in call order, with the values set before the advance.
void signals(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto first = Host(data.effect), second = Host(data.effect);
    // Fired before anything was born: the effects of the next advance hear it, also in their first step.
    require(globals.fire(kLbHit, 0.5) == LIBERA_OK, "fire");
    world.step({first.value});
    require(last(first.events(), "HitEcho") == std::vector<double>{0.5} && globals.take().size() == 1, "born in the advance");
    world.step({first.value, second.value});
    require(count(first.events(), "HitEcho") == 0 && count(second.events(), "HitEcho") == 0, "once, and never later");
    require(globals.fire(kLbHit, 1) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK && globals.fire(kLbHit, 2) == LIBERA_OK, "fire");
    world.step({second.value, first.value});
    for (auto* host : {&first, &second})
    {
        auto order = std::vector<std::string>{};
        for (const auto& event : host->events())
            if (event.name != "WindNow" && event.name != "TargetNow") order.push_back(event.name + (event.values.empty() ? "" : std::to_string(static_cast<int>(event.values[0]))));
        require(order == std::vector<std::string>{"HitEcho1", "Struck", "HitEcho2"}, "call order");
    }
    // What they sent: in the order of the frames.
    const auto sent = globals.take();
    require(sent.size() == 4 && sent[0].host == second.value && sent[1].host == second.value && sent[2].host == first.value, "frame order");
    require(sent[0].values[0] == 1 && sent[1].values[0] == 2 && sent[0].width == 1 && std::memcmp(sent[0].id, kLbSound.data(), 16) == 0 &&
            sent[0].effectTime > 0, "id, value and time");
    require(globals.statistics().waitingSignals == 0 && globals.statistics().mostWaitingSignals == 4, "statistics");
    // An advance without the effect: it does not hear it later.
    require(globals.fire(kLbStrike) == LIBERA_OK, "fire");
    world.step({second.value});
    world.step({second.value, first.value});
    require(count(second.events(), "Struck") == 1 && count(first.events(), "Struck") == 0, "not in the advance, not heard");
    require(globals.fire(kLbStrike) == LIBERA_OK, "fire");
    world.step({});
    world.step({second.value});
    require(count(second.events(), "Struck") == 0, "an advance of nobody takes it too");
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK, "set and fire");
    require(libera_effect_world_skip_global_signals(world.value) == LIBERA_OK, "a frame without an advance");
    require(globals.fire(kLbHit, 0) == LIBERA_OK, "fire");
    world.step({second.value});
    const auto skipped = second.events();
    require(count(skipped, "Struck") == 0 && count(skipped, "HitEcho") == 1 && last(skipped, "WindNow") == vec(4, 5, 6), "the Signals pass by, the values stay");
    (void)globals.take();
    // A released effect is no longer there to answer.
    require(globals.fire(kLbHit, 3) == LIBERA_OK, "fire");
    world.step({second.value, first.value});
    second.release();
    const auto after = globals.take();
    require(after.size() == 2 && after[0].host == 0 && after[1].host == first.value, "the sender is gone, its Signal is not");
}

// More Signals than an effect can hear at once (its events wait to be read, 256 values a frame): it hears all, in order.
void manySignals(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto host = Host(data.effect);
    world.step({host.value});
    (void)host.events();
    for (auto index = 0; index < 400; ++index) require(globals.fire(kLbHit, index) == LIBERA_OK, "fire");
    auto heard = std::vector<double>{};
    for (auto step = 0; step < 40 && heard.size() < 400; ++step)
    {
        auto frame = LiberaEffectFrame{};
        frame.host = host.value;
        frame.time = 1 + step;
        frame.delta = 1;
        require(libera_effect_world_advance(world.value, &frame, 1, 0) == LIBERA_OK, "advance");
        require(frame.result == LIBERA_OK || frame.result == LIBERA_QUEUE_REJECTED, "frame " + std::to_string(frame.result));
        for (const auto& event : host.events())
            if (event.name == "HitEcho") heard.push_back(event.values[0]);
    }
    require(heard.size() == 400, "heard " + std::to_string(heard.size()));
    for (auto index = std::size_t{}; index < heard.size(); ++index) require(heard[index] == static_cast<double>(index), "in order");
    require(globals.take().size() == 400, "and sent as many");
}

void pausedAndFrozen(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto paused = Host(data.effect), frozen = Host(data.effect);
    world.step({paused.value, frozen.value});
    (void)paused.events();
    (void)frozen.events();
    require(libera_spawnable_host_apply_game_tag_operation(frozen.value, LIBERA_GAME_TAG_HIDE_AND_FREEZE, nullptr, nullptr) == LIBERA_OK, "freeze");
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK, "set and fire");
    world.step({frozen.value});
    auto seen = frozen.events();
    require(last(seen, "WindNow").empty() && count(seen, "Struck") == 0, "frozen: nothing");
    require(libera_spawnable_host_apply_game_tag_operation(frozen.value, LIBERA_GAME_TAG_SHOW, nullptr, nullptr) == LIBERA_OK, "show");
    world.step({frozen.value, paused.value});
    seen = frozen.events();
    require(last(seen, "WindNow") == vec(4, 5, 6) && count(seen, "Struck") == 0, "goes on with the value that holds now");
    seen = paused.events();
    require(last(seen, "WindNow") == vec(4, 5, 6) && count(seen, "Struck") == 0, "as the paused one");
}

// #290: a held frame changes nothing in its effect: no value and no Signal reaches it.
void held(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto resting = Host(data.effect), running = Host(data.effect);
    world.step({resting.value, running.value});
    (void)resting.events();
    (void)running.events();
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK, "set and fire");
    auto frames = std::array<LiberaEffectFrame, 2>{};
    frames[0].host = resting.value;
    frames[0].flags = LIBERA_FRAME_HOLD;
    frames[1].host = running.value;
    for (auto& frame : frames) frame.time = world.time;
    frames[1].delta = 0.25;
    require(libera_effect_world_advance(world.value, frames.data(), 2, 0.25) == LIBERA_OK, "advance");
    require(frames[0].result == LIBERA_OK && frames[1].result == LIBERA_OK, "results");
    require(resting.events().empty(), "held: nothing");
    auto seen = running.events();
    require(last(seen, "WindNow") == vec(4, 5, 6) && count(seen, "Struck") == 1, "the other one hears it");
    world.time += 0.25;
    world.step({resting.value, running.value});
    seen = resting.events();
    require(last(seen, "WindNow") == vec(4, 5, 6) && count(seen, "Struck") == 0, "goes on with the value that holds now");
}

// Two worlds of one game read one store; another game has its own.
void worldsAndStores(const Fixtures& data)
{
    auto game = Globals(data.list), preview = Globals(data.list);
    auto one = World(0, game.value), two = World(0, game.value), other = World(0, preview.value);
    auto a = Host(data.effect), b = Host(data.effect), c = Host(data.effect);
    require(game.set(kLbWind, {4, 5, 6}) == LIBERA_OK && game.fire(kLbStrike) == LIBERA_OK, "set and fire");
    one.step({a.value});
    two.step({b.value});
    other.step({c.value});
    const auto first = a.events(), second = b.events(), third = c.events();
    require(last(first, "WindNow") == vec(4, 5, 6) && last(second, "WindNow") == vec(4, 5, 6), "both worlds");
    require(count(first, "Struck") == 1 && count(second, "Struck") == 1, "the Signal in each");
    require(last(third, "WindNow") == vec(1, 2, 3) && count(third, "Struck") == 0, "not in the other game");
    // An effect that moves takes the values of its new world.
    other.time = one.time;
    other.step({a.value});
    require(last(a.events(), "WindNow") == vec(1, 2, 3), "the other game's values");
}

void alone(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto host = Host(data.effect);
    require(libera_spawnable_host_set_global_io(host.value, globals.value) == LIBERA_OK && globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK, "use");
    require(libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK && last(host.events(), "Born") == vec(4, 5, 6), "a value");
    require(globals.fire(kLbHit, 2) == LIBERA_OK && libera_spawnable_host_advance(host.value, 0.5, 0.5) == LIBERA_OK, "fire");
    const auto sent = globals.take();
    require(sent.size() == 1 && sent[0].host == host.value && sent[0].values[0] == 2, "and a Signal back");
    // Paused: nothing advances it. What was fired meanwhile is not heard late; the value that holds now is.
    (void)host.events();
    require(globals.set(kLbWind, {7, 8, 9}) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK && globals.fire(kLbHit, 3) == LIBERA_OK, "in the pause");
    require(libera_spawnable_host_skip_global_signals(host.value) == LIBERA_OK && globals.fire(kLbHit, 4) == LIBERA_OK, "it goes on");
    require(libera_spawnable_host_advance(host.value, 1, 0.5) == LIBERA_OK, "the first advance after the pause");
    const auto after = host.events();
    const auto answer = globals.take();
    require(last(after, "WindNow") == vec(7, 8, 9) && count(after, "Struck") == 0 && answer.size() == 1 && answer[0].values[0] == 4, "only what came after it");
    // Frozen by a tag it is advanced and hears nothing, with no call.
    require(libera_spawnable_host_apply_game_tag_operation(host.value, LIBERA_GAME_TAG_HIDE_AND_FREEZE, nullptr, nullptr) == LIBERA_OK &&
            globals.fire(kLbHit, 5) == LIBERA_OK && libera_spawnable_host_advance(host.value, 1.5, 0.5) == LIBERA_OK, "frozen");
    require(libera_spawnable_host_apply_game_tag_operation(host.value, LIBERA_GAME_TAG_SHOW, nullptr, nullptr) == LIBERA_OK &&
            libera_spawnable_host_advance(host.value, 2, 0.5) == LIBERA_OK && globals.take().empty(), "nor later");
    // Stopped: what it sent since the last advance is taken back.
    auto world = World(0, globals.value);
    auto shared = Host(data.effect);
    world.step({shared.value});
    require(libera_spawnable_host_set_global_io(shared.value, globals.value) == LIBERA_BUSY, "its world has one");
    require(libera_spawnable_host_release(std::exchange(host.value, 0)) == LIBERA_OK, "release");
    // An engine's effect makes its first step alone and then joins its world: it stays the sender of what it sent in that step.
    auto joins = Host(data.engine);
    require(libera_spawnable_host_set_global_io(joins.value, globals.value) == LIBERA_OK && libera_spawnable_host_advance(joins.value, 0, 0) == LIBERA_OK, "its first step");
    require(libera_spawnable_host_fire_game_signal(joins.value, "Go") == LIBERA_OK, "a call of the game");
    require(libera_spawnable_host_hand_over_global_signals(joins.value) == LIBERA_OK && globals.statistics().waitingSignals == 1, "handed over without an advance");
    require(libera_spawnable_host_fire_game_signal(joins.value, "Go") == LIBERA_OK, "and one that waits in the effect");
    world.step({joins.value});
    const auto kept = globals.take();
    require(kept.size() >= 2 && kept[0].id[0] == 0x33 && kept[1].id[0] == 0x33 && std::all_of(kept.begin(), kept.end(), [&](const auto& signal) { return signal.host == joins.value; }),
            "both are the effect's");
    require(propertyOf(globals, kept[0], "WindNow") == vec(1, 2, 3), "with its Output Properties");
    // The end of an effect that nothing advances any more.
    auto last = Host(data.engine);
    require(libera_spawnable_host_set_global_io(last.value, globals.value) == LIBERA_OK && last.advance(0, 0) == LIBERA_OK, "start");
    static_cast<void>(globals.take());
    require(libera_spawnable_host_finish(last.value, 0) == LIBERA_OK && globals.take().empty() &&
            libera_spawnable_host_hand_over_global_signals(last.value) == LIBERA_OK, "finish");
    const auto done = globals.take();
    require(done.size() == 1 && done[0].id[0] == 0x33 && done[0].host == last.value, "its last Signal");
}

// World Position: absolute for the game and in the effect's answer, wherever the effect's origin is.
void worldPosition(const Fixtures& data)
{
    auto globals = Globals(data.list);
    const auto basis = LiberaCoordinateBasis{2, 3, 1, 100}; // Unreal's
    require(libera_global_io_set_coordinate_basis(globals.value, &basis) == LIBERA_OK, "basis");
    const double at[3] = {100000, 200, 300};
    double canonical[3]{}, back[16]{};
    auto width = std::uint32_t{};
    require(libera_coordinate_convert(&basis, 0, 0, at, 3, canonical) == LIBERA_OK, "convert");
    require(libera_global_io_set_property(globals.value, kLbTarget.data(), 0, at, 3) == LIBERA_OK &&
            libera_global_io_get_property(globals.value, kLbTarget.data(), 0, back, &width) == LIBERA_OK, "set a position");
    require(std::abs(back[0] - at[0]) < 1e-6 && std::abs(back[2] - at[2]) < 1e-6, "and read it in the same coordinates");
    auto world = World(0, globals.value);
    auto host = Host(data.effect);
    world.step({host.value});
    const auto seen = last(host.events(), "TargetNow");
    require(seen.size() == 3 && std::abs(seen[0] - canonical[0]) < 1e-3 && std::abs(seen[1] - canonical[1]) < 1e-3 &&
            std::abs(seen[2] - canonical[2]) < 1e-3, "the effect has the same place");
}

// An engine gives the store its own axes at the first use, and the first effect may bring others: what the game set and sent
// before stays at its place in the host's world.
void anotherBasis(const Fixtures& data)
{
    constexpr auto kLbPosition = 0u, kLbTransform = 5u;
    const auto wind = id(0x11), place = id(0x12), frame = id(0x14), land = id(0x23);
    const auto unreal = LiberaCoordinateBasis{2, 3, 1, 100}, custom = LiberaCoordinateBasis{1, 3, -2, 10};
    const double at[3] = {100, 200, 300};
    const double transform[16] = {0, -1, 0, 10, 1, 0, 0, 20, 0, 0, 1, 30, 0, 0, 0, 1};
    const auto near = [](const std::vector<double>& left, const double* right, std::size_t width) {
        if (left.size() != width) return false;
        for (auto index = std::size_t{}; index < width; ++index)
            if (std::abs(left[index] - right[index]) > 1e-3) return false;
        return true;
    };
    double place3[3]{}, place16[16]{}, old3[3]{};
    require(libera_coordinate_convert(&custom, kLbPosition, 0, at, 3, place3) == LIBERA_OK &&
            libera_coordinate_convert(&custom, kLbTransform, 0, transform, 16, place16) == LIBERA_OK &&
            libera_coordinate_convert(&unreal, kLbPosition, 0, at, 3, old3) == LIBERA_OK, "convert");
    require(std::abs(place3[0] - old3[0]) > 1, "the two bases differ here");

    auto globals = Globals();
    require(libera_global_io_set_coordinate_basis(globals.value, &unreal) == LIBERA_OK, "the engine's basis");
    auto host = Host(data.engine);
    auto world = World(0, globals.value);
    {
        auto other = Host(data.engine); // it brings the globals; the project's list is not here
        other.use(globals);
    }
    require(libera_global_io_set_property(globals.value, place.data(), kLbPosition, at, 3) == LIBERA_OK &&
            libera_global_io_set_property(globals.value, frame.data(), kLbTransform, transform, 16) == LIBERA_OK &&
            globals.set(wind, {4, 5, 6}) == LIBERA_OK &&
            libera_global_io_fire_signal(globals.value, land.data(), kLbPosition, at, 3) == LIBERA_OK &&
            libera_global_io_fire_signal(globals.value, land.data(), kLbNumeric, at, 3) == LIBERA_OK, "set and fire");
    require(libera_global_io_set_coordinate_basis(globals.value, &custom) == LIBERA_OK, "the effect's basis");
    double back[16]{};
    auto width = std::uint32_t{};
    require(libera_global_io_get_property(globals.value, place.data(), kLbPosition, back, &width) == LIBERA_OK &&
            near({back, back + width}, at, 3), "the game reads its place");
    world.step({host.value});
    const auto events = host.events();
    require(near(last(events, "PlaceNow"), place3, 3) && near(last(events, "FrameNow"), place16, 16), "the effect has the place and the transform");
    require(last(events, "WindNow") == vec(4, 5, 6), "numbers stay as they are");
    auto landed = std::vector<std::vector<double>>{};
    for (const auto& signal : globals.take())
        if (signal.id[0] == 0x34) landed.push_back({signal.values, signal.values + signal.width});
    require(landed.size() == 2 && near(landed[0], place3, 3) && near(landed[1], at, 3), "the Signals that waited, with a place and with numbers");
    // As numbers now: another basis leaves it alone.
    require(globals.set(place, {1, 2, 3}) == LIBERA_OK && libera_global_io_set_coordinate_basis(globals.value, &unreal) == LIBERA_OK, "numbers");
    world.step({host.value});
    require(last(host.events(), "PlaceNow") == vec(1, 2, 3), "not converted");
    const double lengths[]{100, 200, 300}, metres[]{1, 2, 3};
    require(libera_global_io_set_property(globals.value, wind.data(), 8, lengths, 3) == LIBERA_OK &&
            libera_global_io_set_property(globals.value, wind.data(), 7, lengths, 3) != LIBERA_OK &&
            libera_global_io_set_property(globals.value, wind.data(), 6, lengths, 3) == LIBERA_INVALID_ARGUMENT, "#375 lengths; a rotation has four numbers");
    world.step({host.value});
    require(near(last(host.events(), "WindNow"), metres, 3), "in metres");
}

// 1, 2 and 8 threads: the same events in the same order, also with many effects.
void lanes(const Fixtures& data)
{
    auto expected = std::vector<double>{};
    for (const auto workers : {0u, 1u, 7u})
    {
        auto threads = workers ? std::make_unique<Workers>(workers) : nullptr;
        auto globals = Globals(data.list);
        auto world = World(threads ? threads->value : 0, globals.value);
        auto hosts = std::vector<Host>{};
        auto handles = std::vector<LiberaSpawnableHostHandle>{};
        for (auto index = 0; index < 600; ++index) handles.push_back(hosts.emplace_back(data.effect).value);
        auto result = std::vector<double>{};
        for (auto step = 0; step < 4; ++step)
        {
            require(globals.set(kLbWind, {1.0 * step, 2, 3}) == LIBERA_OK && globals.fire(kLbHit, step) == LIBERA_OK, "set and fire");
            world.step(handles);
            for (const auto& signal : globals.take())
            {
                const auto place = std::find(handles.begin(), handles.end(), signal.host) - handles.begin();
                result.insert(result.end(), {static_cast<double>(place), signal.values[0], signal.effectTime});
            }
            for (auto& host : hosts)
                for (const auto& event : host.events()) result.insert(result.end(), event.values.begin(), event.values.end());
        }
        require(result.size() > 600 * 4 * 3, "the effects answered");
        if (expected.empty()) expected = result;
        require(result == expected, "the same with " + std::to_string(workers + 1) + " threads");
    }
}

// The game sets and reads from other threads while the effects advance; every effect of one advance has one value.
void fromOtherThreads(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto hosts = std::vector<Host>{};
    auto handles = std::vector<LiberaSpawnableHostHandle>{};
    for (auto index = 0; index < 64; ++index) handles.push_back(hosts.emplace_back(data.effect).value);
    auto stop = std::atomic<bool>{false};
    auto failed = std::atomic<int>{0};
    auto fired = std::atomic<int>{0};
    require(globals.set(kLbWind, {1, 1, 1}) == LIBERA_OK, "set"); // the value of the list has three different numbers
    auto setter = std::thread([&] {
        for (auto value = 1.0; !stop; value += 1)
        {
            failed += globals.set(kLbWind, {value, value, value}) != LIBERA_OK;
            double now[16]{};
            auto width = std::uint32_t{};
            failed += libera_global_io_get_property(globals.value, kLbWind.data(), kLbNumeric, now, &width) != LIBERA_OK || now[0] != value;
            if (static_cast<int>(value) % 50 == 0 && fired < 200)
            {
                failed += globals.fire(kLbStrike) != LIBERA_OK;
                ++fired;
            }
        }
    });
    struct Join final {
        std::atomic<bool>& stop;
        std::thread& thread;
        ~Join()
        {
            stop = true;
            if (thread.joinable()) thread.join();
        }
    } join{stop, setter};
    auto heard = 0;
    auto mixed = false;
    for (auto step = 0; step < 310; ++step)
    {
        if (step == 290)
        {
            stop = true;
            setter.join();
        }
        world.step(handles, 0.01, true); // many Signals between two advances fill the event queue
        auto first = std::vector<double>{};
        for (auto index = std::size_t{}; index < hosts.size(); ++index)
        {
            const auto events = hosts[index].events();
            const auto value = last(events, "WindNow");
            if (index == 0) first = value;
            mixed = mixed || value != first || (value.size() == 3 && (value[0] != value[1] || value[0] != value[2]));
            if (index == 0) heard += count(events, "Struck");
        }
    }
    require(failed == 0 && !mixed, "one advance, one value");
    require(heard == fired, "no Signal lost or doubled: " + std::to_string(heard) + " of " + std::to_string(fired));
}
} // namespace

// §7: a Signal comes from the place its card is given, else from where the effect is at that moment. Places are absolute.
void positions(const Fixtures& data)
{
    const auto owner = [](const Host& host, double x, double y, double z) {
        const double matrix[12] = {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z};
        require(libera_spawnable_host_set_owner_matrix(host.value, matrix) == LIBERA_OK, "owner");
    };
    const auto placeOf = [](const std::vector<Event>& events, const std::string& name) {
        for (const auto& event : events)
            if (event.name == name) return event.position;
        throw std::runtime_error("no event " + name);
    };
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto host = Host(data.positions);
    owner(host, 10, 20, 30); // also the origin of the graph
    world.step({host.value});
    require(globals.fire(kLbStrike) == LIBERA_OK, "fire");
    world.step({host.value});
    auto events = host.events();
    require(placeOf(events, "Here") == vec(10, 20, 30) && placeOf(events, "There") == vec(11, 22, 33), "the effect's place and one in its graph");
    auto sent = globals.take();
    require(sent.size() == 1 && sent[0].values[0] == 5 && sent[0].position[0] == 14 && sent[0].position[1] == 25 && sent[0].position[2] == 36,
            "a global Signal has its value and its place");
    // The effect moves; the origin stays, and so does a place in the graph.
    owner(host, 100, 20, 30);
    require(globals.fire(kLbStrike) == LIBERA_OK, "fire again");
    world.step({host.value});
    events = host.events();
    require(placeOf(events, "Here") == vec(100, 20, 30) && placeOf(events, "There") == vec(11, 22, 33), "the effect has moved");
}

void properties(const Fixtures& data)
{
    const auto failed = [](LiberaResult result) { return std::vector<double>{-static_cast<double>(result)}; };
    auto globals = Globals(data.list);
    auto world = World(0, globals.value), other = World(0, globals.value);
    auto one = Host(data.effect), two = Host(data.effect), far = Host(data.effect);
    world.step({one.value, two.value});
    other.step({far.value});
    static_cast<void>(globals.take());
    // The value set with the Signal is there, although the Signal is heard before the step. Unread ones keep theirs.
    for (const auto x : {4.0, 5.0})
    {
        require(globals.set(kLbWind, {x, 0, 0}) == LIBERA_OK && globals.fire(kLbHit, x) == LIBERA_OK, "set and fire");
        world.step({one.value, two.value});
    }
    auto sent = globals.take();
    require(sent.size() == 4, "one of each effect in each advance");
    for (const auto& signal : sent)
        require(propertyOf(globals, signal, "WindNow") == vec(signal.values[0], 0, 0), "the values of its own advance");
    require(sent[0].properties != sent[1].properties, "each effect has its own");
    require(propertyOf(globals, sent[0], "No such name") == failed(LIBERA_NODE_NOT_FOUND), "a wrong name");
    auto wrong = sent[0];
    wrong.structSize = 192;
    require(propertyOf(globals, wrong, "WindNow") == failed(LIBERA_INVALID_ARGUMENT), "a Signal of another size");
    // Neither the end of the effect nor another world takes them away; the next advance of theirs does.
    const auto kept = sent.back();
    two.release();
    other.step({far.value});
    static_cast<void>(globals.take());
    require(propertyOf(globals, kept, "WindNow") == vec(5, 0, 0), "the effect is gone");
    world.step({one.value});
    require(propertyOf(globals, kept, "WindNow") == failed(LIBERA_NOT_READY), "the world has advanced");
    // The effect's own Signals of that step have the same values.
    require(globals.set(kLbWind, {6, 0, 0}) == LIBERA_OK && globals.fire(kLbHit, 6) == LIBERA_OK, "once more");
    static_cast<void>(one.events());
    world.step({one.value});
    auto event = LiberaGameIoEvent{};
    auto has = std::uint32_t{};
    auto found = false;
    while (libera_spawnable_host_next_game_io_event(one.value, &event, &has) == LIBERA_OK && has)
    {
        auto values = std::array<double, 16>{};
        auto width = std::uint32_t{};
        const auto result = libera_spawnable_host_game_io_event_property(one.value, &event, "WindNow", values.data(), &width);
        if (event.kind != 3)
        {
            require(result == LIBERA_INVALID_ARGUMENT, "the event of a property has none");
            continue;
        }
        found = true;
        require(result == LIBERA_OK && width == 3 && values[0] == 6, "the effect's own Signal");
    }
    require(found && globals.statistics().droppedProperties == 0, "none was lost");
    // Taken before their world ends, readable after it.
    auto last = LiberaGlobalSignal{};
    {
        auto brief = World(0, globals.value);
        auto host = Host(data.effect);
        brief.step({host.value});
        static_cast<void>(globals.take());
        require(globals.fire(kLbHit, 7) == LIBERA_OK, "in a world that ends");
        brief.step({host.value});
        last = globals.take().at(0);
    }
    require(propertyOf(globals, last, "WindNow") == vec(6, 0, 0), "the world is gone");
}

// More than a store keeps: the Signals arrive, without properties, and are counted.
void propertyLimit(const Fixtures& data)
{
    constexpr auto kLbEffects = std::size_t{500}, kLbNumbers = std::size_t{6}; // WindNow and TargetNow
    constexpr auto kLbFrames = (std::size_t{1} << 20) / kLbNumbers / kLbEffects; // as many as fit
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto hosts = std::vector<Host>{};
    auto handles = std::vector<LiberaSpawnableHostHandle>{};
    hosts.reserve(kLbEffects);
    for (auto index = std::size_t{}; index < kLbEffects; ++index) handles.push_back(hosts.emplace_back(data.effect).value);
    const auto step = [&] {
        require(globals.fire(kLbHit, 1) == LIBERA_OK, "fire");
        world.step(handles, 0.001);
        auto event = LiberaGameIoEvent{};
        auto has = std::uint32_t{};
        for (const auto host : handles)
            while (libera_spawnable_host_next_game_io_event(host, &event, &has) == LIBERA_OK && has) {}
    };
    world.step(handles, 0.001);
    for (auto frame = std::size_t{}; frame < kLbFrames; ++frame) step();
    require(globals.statistics().droppedProperties == 0, "all fit");
    step();
    require(globals.statistics().droppedProperties == kLbEffects, "and no more");
    const auto sent = globals.take();
    require(sent.size() == (kLbFrames + 1) * kLbEffects, "every Signal arrives");
    require(propertyOf(globals, sent[sent.size() - kLbEffects - 1], "WindNow") == vec(1, 2, 3), "the last that fits");
    require(propertyOf(globals, sent.back(), "WindNow") == std::vector<double>{-static_cast<double>(LIBERA_QUEUE_REJECTED)}, "one too many");
    step();
    require(propertyOf(globals, globals.take().back(), "WindNow") == vec(1, 2, 3), "there is room again");
}

// The numbers of the snapshots begin again before they run out, and only when no snapshot is kept.
void numbersBeginAgain(const Fixtures&)
{
    using namespace liberafx::signal_properties;
    auto store = Store(kLbRestartNumbers - 2);
    auto layout = std::make_shared<Layout>();
    layout->add("Value", 0, 1);
    store.layouts.push_back(layout);
    const auto send = [&](double value) {
        auto fresh = false;
        const auto number = store.open({}, fresh);
        require(fresh && store.find(number), "a new snapshot");
        store.lanes(*store.find(number))[0] = value;
        store.closeStep();
        return number;
    };
    const auto valueOf = [&](std::uint32_t number) { return store.find(number) ? store.lanes(*store.find(number))[0] : -1; };
    const auto kept = send(1);
    const auto later = send(2), past = send(3);
    require(kept == kLbRestartNumbers - 2 && past == kLbRestartNumbers, "they count up");
    store.keepFrom(later); // an event still waits with it
    require(!store.find(kept) && valueOf(later) == 2 && valueOf(past) == 3 && send(4) == past + 1, "not while one is kept");
    store.keepFrom(kLbNone);
    const auto again = send(5);
    require(again == 1 && valueOf(1) == 5 && !store.find(past) && !store.isOpen(), "from the start");
    store.keepFrom(kLbNone);
    require(send(6) == 2, "and on from there");
    require(nextNumber(7, true) == 7 && nextNumber(kLbRestartNumbers, false) == kLbRestartNumbers && nextNumber(kLbRestartNumbers, true) == 1,
            "the global store has the same rule");
}

// #376: a queue that grows keeps the order and what is stored beside an event, also when its first one is not at the start.
void growingEvents(const Fixtures&)
{
    for (const auto matrices : {false, true})
    {
        auto ring = liberafx::named_io_detail::NamedIoEventRing{};
        ring.resize(4, matrices);
        const auto push = [&](std::uint32_t number) {
            auto event = liberafx::NamedIoEvent{};
            event.kind = liberafx::NamedIoKind::OutputSignal;
            event.width = matrices ? 16 : 1;
            for (auto lane = 0u; lane < event.width; ++lane) event.values[lane] = number * 100.0 + lane;
            for (auto axis = 0u; axis < 3; ++axis) event.position[axis] = number * 10.0 + axis;
            event.properties = number;
            require(ring.makeRoom(1), "room");
            ring.push(event);
        };
        const auto pop = [&](std::uint32_t number) {
            auto event = liberafx::NamedIoEvent{};
            ring.front(event);
            ring.pop();
            auto same = event.properties == number;
            for (auto lane = 0u; lane < event.width; ++lane) same = same && event.values[lane] == number * 100.0 + lane;
            for (auto axis = 0u; axis < 3; ++axis) same = same && event.position[axis] == number * 10.0 + axis;
            require(same, "event " + std::to_string(number) + (matrices ? " with a Matrix" : ""));
        };
        for (auto number = 1u; number <= 4; ++number) push(number);
        pop(1); pop(2); pop(3);
        for (auto number = 5u; number <= 40; ++number) push(number); // wraps, then grows four times
        require(ring.count() == 37 && ring.firstProperties() == 4, "count");
        for (auto number = 4u; number <= 40; ++number) pop(number);
        require(ring.empty(), "empty");
    }
}

// Names as arguments run only those tests, so that one which crashes does not hide the others.
int main(int count, char** arguments)
{
    const auto* folder = std::getenv("LIBERAFX_GLOBAL_GAMEIO_FIXTURES");
    if (!folder || !*folder)
    {
        std::cout << "SKIP Global Game I/O: LIBERAFX_GLOBAL_GAMEIO_FIXTURES is not set\n";
        return 77;
    }
    try
    {
        const auto path = std::filesystem::path(folder);
        const auto data = Fixtures{read(path / "Globals.lfxp"), read(path / "SmallGlobal.lfxp"), read(path / "list.lfxsettings"),
                                   read(path / "Positions.lfxp"), read(path / "Forced.lfxp"), read(path / "GlobalSignals.lfxp")};
        const std::pair<const char*, void (*)(const Fixtures&)> tests[] = {
            {"valueBeforeBirth", valueBeforeBirth}, {"listAndPackage", listAndPackage}, {"conversion", conversion}, {"refusals", refusals},
            {"signals", signals}, {"manySignals", manySignals}, {"pausedAndFrozen", pausedAndFrozen}, {"held", held}, {"worldsAndStores", worldsAndStores},
            {"alone", alone}, {"worldPosition", worldPosition}, {"anotherBasis", anotherBasis}, {"positions", positions}, {"properties", properties}, {"propertyLimit", propertyLimit}, {"lanes", lanes}, {"growingEvents", growingEvents},
            {"endsByOwnSignal", [](const Fixtures& item) { endsItself(item, EndedBy::OwnSignal); }},
            {"endsAlone", [](const Fixtures& item) { endsItself(item, EndedBy::GlobalAlone); }},
            {"endsAtBirth", [](const Fixtures& item) { endsItself(item, EndedBy::GlobalAtBirth); }},
            {"endsInWorld", [](const Fixtures& item) { endsItself(item, EndedBy::GlobalInWorld); }}, {"forcedAfterRefusal", forcedAfterRefusal}, {"endedInAHandler", endedInAHandler}, {"oneWorldEnds", oneWorldEnds},
            {"typeChanges", typeChanges}, {"farBehind", farBehind}, {"numbersBeginAgain", numbersBeginAgain},
            {"fromOtherThreads", fromOtherThreads}};
        auto failures = 0;
        for (const auto& [name, test] : tests)
        {
            if (count > 1 && std::find(arguments + 1, arguments + count, std::string_view{name}) == arguments + count) continue;
            try
            {
                test(data);
                std::cout << "PASS " << name << "\n";
            }
            catch (const std::exception& error)
            {
                std::cout << "FAIL " << name << ": " << error.what() << "\n";
                ++failures;
            }
        }
        return failures ? 1 : 0;
    }
    catch (const std::exception& error)
    {
        std::cout << "FAIL " << error.what() << "\n";
        return 1;
    }
}
