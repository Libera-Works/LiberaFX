// #290 (docs/design/global-game-io.md §8): what waits when an effect or a world ends, when the list changes, and when
// nobody reads.
#include "GlobalGameIoTestSupport.h"

namespace global_game_io_tests {
namespace {
struct Pool final {
    LiberaSpawnableHostPoolHandle value = 0;
    explicit Pool(const Bytes& bytes)
    {
        require(libera_spawnable_host_pool_create(bytes.data(), bytes.size(), nullptr, &value) == LIBERA_OK, "pool");
    }
    ~Pool() { libera_spawnable_host_pool_release(value); }
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;
    auto acquire() -> Host
    {
        auto host = LiberaSpawnableHostHandle{};
        require(libera_spawnable_host_pool_acquire(value, &host) == LIBERA_OK, "acquire");
        return Host(host);
    }
};
auto finished(const Host& host) -> bool
{
    auto over = std::uint32_t{};
    require(libera_spawnable_host_root_finished(host.value, &over) == LIBERA_OK, "state");
    return over != 0;
}

}

// An effect that sends a Signal and then ends itself, both behind one Signal: what it sent is taken back, and nothing
// reads the ports that went with it.
void endsItself(const Fixtures& data, EndedBy by)
{
    auto pool = Pool(data.forced);
    for (const auto pooled : {false, true})
    {
        const auto fresh = [&] { return pooled ? pool.acquire() : Host(data.forced); };
        const auto over = [&](Host& host, Globals& globals, const char* how) {
            const auto label = std::string(how) + (pooled ? ", from a pool" : "");
            require(finished(host), label + ": it is over");
            require(count(host.events(), "Last") == 0 && globals.take().empty(), label + ": its Signals are taken back");
            require(host.force() == LIBERA_OK && host.advance(9, 0) == LIBERA_NOT_READY, label + ": it stays over, without a failure");
        };
        auto globals = Globals(data.list);
        if (by == EndedBy::OwnSignal)
        {
            auto host = fresh();
            require(host.advance(0, 0) == LIBERA_OK, "start");
            require(libera_spawnable_host_fire_game_signal(host.value, "Go") == LIBERA_OK, "a Signal of its own");
            over(host, globals, "by its own Signal");
        }
        if (by == EndedBy::GlobalAlone)
        {
            auto host = fresh();
            host.use(globals);
            require(host.advance(0, 0) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK, "start");
            static_cast<void>(host.advance(0.1, 0.1));
            over(host, globals, "by a global Signal, alone");
        }
        if (by == EndedBy::GlobalAtBirth)
        {
            auto host = fresh();
            host.use(globals);
            require(globals.fire(kLbStrike) == LIBERA_OK && host.advance(0, 0) == LIBERA_OK, "born in the advance");
            over(host, globals, "by a global Signal in its first advance");
        }
        if (by == EndedBy::GlobalInWorld)
        {
            auto world = World(0, globals.value);
            auto host = fresh();
            world.step({host.value});
            require(globals.fire(kLbStrike) == LIBERA_OK, "fire");
            auto frame = LiberaEffectFrame{};
            frame.host = host.value;
            frame.time = frame.delta = 0.25;
            require(libera_effect_world_advance(world.value, &frame, 1, 0) == LIBERA_OK, "advance");
            over(host, globals, "by a global Signal, in a world");
        }
    }
}

// The effect has heard a Signal, its advance asked the game to read first, and the game ends it instead. Hit is answered with
// a global Signal too, Strike only with one of the effect's own: then nobody has read the values that go with it yet.
void forcedAfterRefusal(const Fixtures& data)
{
    auto pool = Pool(data.effect);
    for (const auto variant : {0, 1, 2, 3, 4, 5, 6, 7})
        {
            const auto own = (variant & 1) != 0, shared = (variant & 2) != 0, pooled = (variant & 4) != 0;
            auto globals = Globals(data.list);
            auto world = World(0, globals.value);
            auto host = pooled ? pool.acquire() : Host(data.effect);
            if (!shared) host.use(globals);
            auto result = LiberaResult{LIBERA_OK};
            for (auto step = 0; result == LIBERA_OK && step < 400; ++step)
            {
                require((own ? globals.fire(kLbStrike) : globals.fire(kLbHit, step)) == LIBERA_OK, "fire");
                auto frame = LiberaEffectFrame{};
                frame.host = host.value;
                frame.time = step;
                frame.delta = step ? 1 : 0;
                if (!shared) result = host.advance(frame.time, frame.delta);
                else
                {
                    require(libera_effect_world_advance(world.value, &frame, 1, 0) == LIBERA_OK, "advance");
                    result = static_cast<LiberaResult>(frame.result);
                }
            }
            require(result == LIBERA_QUEUE_REJECTED, "the game has to read first");
            require(host.force() == LIBERA_OK && finished(host) && host.events().empty(), "ended, and its events with it");
            require(host.force() == LIBERA_OK, "without a failure");
        }
}

// A handler of a global Signal stops, forces or releases the effects whose Signals still wait.
void endedInAHandler(const Fixtures& data)
{
    enum class How { Stop, Force, Release };
    for (const auto how : {How::Stop, How::Force, How::Release})
        for (const auto shared : {false, true})
        {
            auto globals = Globals(data.list);
            auto pool = Pool(data.effect);
            auto world = World(0, globals.value);
            auto first = pool.acquire(), second = pool.acquire();
            const auto step = [&](double time) {
                if (shared) return world.step({first.value, second.value});
                for (auto* host : {&first, &second}) require(host->advance(time, time > 0 ? 0.25 : 0) == LIBERA_OK, "advance");
            };
            if (!shared)
                for (auto* host : {&first, &second}) host->use(globals);
            step(0);
            require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK && globals.fire(kLbHit, 1) == LIBERA_OK && globals.fire(kLbHit, 2) == LIBERA_OK, "fire");
            step(0.25);
            auto signal = LiberaGlobalSignal{};
            auto heard = 0;
            const auto gone = second.value;
            while (globals.next(signal))
            {
                if (!heard++)
                {
                    if (how == How::Stop) require(libera_spawnable_host_stop(second.value) == LIBERA_OK, "stop");
                    if (how == How::Force) require(second.force() == LIBERA_OK, "force");
                    if (how == How::Release)
                    {
                        second.release();
                        second = Host(pool.acquire());
                    }
                }
                require(signal.values[0] == 1 || signal.values[0] == 2, "its value");
                require(propertyOf(globals, signal, "WindNow") == vec(4, 5, 6), "and its properties");
                if (how == How::Release) require(signal.host == first.value || signal.host == 0, "never the next user of the instance");
                else require(signal.host == first.value || signal.host == gone, "its sender");
            }
            require(heard == 4, "every Signal that was sent arrives: " + std::to_string(heard));
            // The instance's next user, or a new one in its place.
            if (how != How::Release)
            {
                second.release();
                second = Host(pool.acquire());
            }
            if (!shared) second.use(globals);
            require(globals.fire(kLbHit, 3) == LIBERA_OK, "fire");
            if (shared) world.step({first.value, second.value});
            else require(first.advance(0.5, 0.25) == LIBERA_OK && second.advance(0, 0) == LIBERA_OK, "advance");
            const auto sent = globals.take();
            require(sent.size() == 2 && sent[0].host == first.value && sent[1].host == second.value, "both answer");
            require(propertyOf(globals, sent[1], "WindNow") == vec(4, 5, 6), "with the value that holds now");
        }
}

// A world ends while the Signals of its effects still wait; the other world of the store goes on.
void oneWorldEnds(const Fixtures& data)
{
    for (const auto hostFirst : {false, true})
    {
        auto globals = Globals(data.list);
        auto stays = World(0, globals.value);
        auto left = Host(data.effect), kept = Host(data.effect);
        {
            auto ends = World(0, globals.value);
            ends.step({left.value});
            stays.step({kept.value});
            static_cast<void>(globals.take());
            for (const auto x : {4.0, 5.0})
            {
                require(globals.set(kLbWind, {x, 0, 0}) == LIBERA_OK && globals.fire(kLbHit, x) == LIBERA_OK, "set and fire");
                ends.step({left.value});
                stays.step({kept.value});
            }
            require(globals.fire(kLbHit, 6) == LIBERA_OK, "this one the first world never hears");
            if (hostFirst) left.release();
        }
        stays.step({kept.value});
        const auto sent = globals.take();
        require(sent.size() == 5, "all that was sent: " + std::to_string(sent.size()));
        for (const auto index : {0, 2}) require(sent[index].host == 0, "its sender is gone");
        for (const auto index : {1, 3, 4}) require(sent[index].host == kept.value, "the other's sender is not");
        for (auto index = 0; index < 4; ++index)
            require(propertyOf(globals, sent[index], "WindNow") == vec(sent[index].values[0], 0, 0), "properties of both");
        require(globals.fire(kLbHit, 7) == LIBERA_OK, "fire");
        stays.step({kept.value});
        require(globals.take().size() == 1 && propertyOf(globals, sent[0], "WindNow") == std::vector<double>{-static_cast<double>(LIBERA_NOT_READY)},
                "the store goes on, and forgets the old ones");
    }
}

// The list gives a Signal another type between the call and the advance: the effects get none with the old type.
void typeChanges(const Fixtures& data)
{
    auto text = std::string(data.list.begin(), data.list.end());
    const auto entry = text.find("\"Hit\"");
    const auto type = text.find("\"Float\"", entry);
    require(entry != std::string::npos && type != std::string::npos, "the list has the entry");
    text.replace(type, 7, "\"Vector4\"");
    auto globals = Globals({text.begin(), text.end()});
    auto world = World(0, globals.value);
    auto host = Host(data.effect);
    world.step({host.value});
    static_cast<void>(host.events());
    const double four[4] = {1, 2, 3, 4};
    require(libera_global_io_fire_signal(globals.value, kLbHit.data(), kLbNumeric, four, 4) == LIBERA_OK, "fire with the type of the list");
    globals.load(data.list);
    require(globals.fire(kLbHit, 8) == LIBERA_OK, "and with the new one");
    world.step({host.value});
    const auto events = host.events();
    require(count(events, "HitEcho") == 1 && last(events, "HitEcho") == std::vector<double>{8}, "only the one that fits");
}

// A world that does not advance, and an effect that cannot keep up, are at most 1024 Signals behind: the newest.
void farBehind(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto host = Host(data.effect);
    auto heard = std::vector<double>{};
    auto fired = 0;
    const auto fire = [&](int more) {
        for (const auto end = fired + more; fired < end; ++fired) require(globals.fire(kLbHit, fired) == LIBERA_OK, "fire");
    };
    const auto step = [&] {
        world.step({host.value}, 0.25, true);
        for (const auto& event : host.events())
            if (event.name == "HitEcho") heard.push_back(event.values[0]);
    };
    step();
    fire(3000);
    require(globals.statistics().droppedSignals == 3000 - 1024, "a world at rest: " + std::to_string(globals.statistics().droppedSignals));
    for (auto index = 0; index < 3; ++index) step(); // it does not hear them all in one advance
    require(!heard.empty() && heard.front() == 3000 - 1024, "the newest");
    fire(1000);
    for (auto index = 0; index < 60; ++index) step();
    require(heard.back() == fired - 1 && std::is_sorted(heard.begin(), heard.end()), "to the last one, in order");
    require(heard.size() + globals.statistics().droppedSignals == static_cast<std::size_t>(fired), "each is heard once or counted: " +
            std::to_string(heard.size()) + " and " + std::to_string(globals.statistics().droppedSignals));
}
} // namespace global_game_io_tests
