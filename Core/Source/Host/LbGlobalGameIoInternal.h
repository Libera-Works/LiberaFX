#pragma once

#include "LbNamedIoInternal.h"
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbThreads.h"

#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace liberafx {

struct EffectFrame;
struct SpawnablePackageGlobal;

namespace global_game_io_detail {

// The Signals of the game that a world which does not advance, or an effect that cannot hear them, may be behind with: the
// newest. Limits.json has it.
inline constexpr std::size_t kLbMaxWaitingSignals = 1024;

struct Slot final {
    GlobalId id{};
    GlobalKind kind{};
    std::uint8_t type = kLbGlobalNoType, width = 0;
    bool listed = false; // in the project's list; otherwise an effect brought it
    bool set = false;    // the game set it
    std::uint64_t revision = 0; // GlobalGameIo::Impl::revision when the value last changed
    std::string name;
    std::array<double, 16> initial{}, value{};
    std::optional<SpatialValueKind> spatial; // `value` was converted from the host's coordinates
};

struct Fired final {
    std::uint32_t slot = 0;
    std::uint8_t type = kLbGlobalNoType, width = 0; // the slot's when the game fired it
    std::array<double, 16> values{};
    std::optional<SpatialValueKind> spatial; // as Slot::spatial
    std::uint64_t revision = 0;              // of the store, when it was fired
};

// The Output Properties that came with the events of one advance (signal_properties::Store has the effect's own).
struct PropertyBlock final {
    struct Snapshot final {
        std::shared_ptr<const signal_properties::Layout> layout;
        std::size_t offset = 0; // of its lanes
    };
    const GlobalGameIoReader* reader = nullptr; // null: it is gone
    std::uint32_t first = 0;                    // the number of its first snapshot
    std::size_t waiting = 0;                    // events that have one of them and are still in the queue
    std::vector<Snapshot> snapshots;
    std::vector<double> lanes;

    void clear() noexcept
    {
        reader = nullptr;
        first = 0;
        waiting = 0;
        snapshots.clear();
        lanes.clear();
    }
};

struct IdHash final {
    auto operator()(const GlobalId& id) const noexcept -> std::size_t
    {
        std::uint64_t half[2]{};
        std::memcpy(half, id.data(), sizeof(half));
        return static_cast<std::size_t>((half[0] ^ (half[1] >> 7)) * 0x9E3779B97F4A7C15ull);
    }
};

} // namespace global_game_io_detail

struct GlobalGameIo::Impl final {
    using Slot = global_game_io_detail::Slot;

    mutable std::mutex mutex; // held only to copy, never while an effect runs
    std::atomic<std::uint64_t> revision{1}; // counts every change a reader has to take; written under the mutex
    std::uint64_t layout = 1;               // counts the changes of a slot's type
    CoordinateBasis basis{};
    std::vector<Slot> slots; // an index never changes
    std::unordered_map<GlobalId, std::uint32_t, global_game_io_detail::IdHash> indices;
    std::vector<GlobalGameIoReader*> readers;
    std::deque<GlobalSignalEvent> sent;
    std::size_t mostSent = 0;
    std::uint64_t mismatches = 0;
    // Of the events in `sent`, and of those that the game took since the last advance of their reader; by number.
    std::vector<global_game_io_detail::PropertyBlock> properties;
    std::vector<global_game_io_detail::PropertyBlock> spareProperties; // empty ones, for their memory
    std::atomic<std::size_t> propertyBlocks{0};                        // properties.size(), to read without the mutex
    std::size_t propertyLanes = 0;
    std::uint32_t nextProperties = 1;
    std::uint64_t droppedProperties = 0;
    std::atomic<std::uint64_t> droppedSignals{0}; // for a world or for an effect

    // Under the mutex.
    auto index(const GlobalId& id) const noexcept -> std::int32_t;
    auto find(const GlobalId& id, GlobalKind kind) noexcept -> Slot*;
    auto toEffect(const Slot& slot, const SpatialValueKind* kind, const double* values, std::size_t width,
                  std::array<double, 16>& out) const noexcept -> Result;
    void changed(Slot& slot) noexcept;
    auto add(Slot slot) -> std::int32_t; // all or nothing
    auto propertiesOf(std::uint32_t number) noexcept -> global_game_io_detail::PropertyBlock*;
    void takeProperties(global_game_io_detail::PropertyBlock& block, std::vector<GlobalSignalEvent>& events);
    void releaseProperties(const GlobalGameIoReader* reader) noexcept; // its advance begins

    auto set(const GlobalId& id, const SpatialValueKind* kind, const double* values, std::size_t width) noexcept -> Result;
    auto get(const GlobalId& id, const SpatialValueKind* kind, double values[16], std::uint8_t& width) const noexcept -> Result;
    auto fire(const GlobalId& id, const SpatialValueKind* kind, const double* values, std::size_t width) noexcept -> Result;
};

// What one effect world, or one host that advances on its own, takes from a store. Only the thread that advances uses it,
// except the inbox.
struct GlobalGameIoReader final {
    struct Binding final {
        std::uint16_t global = 0; // in the package's list
        std::int32_t slot = -1;   // -1: the store has another type
        bool written = false;     // the port no longer has the package's value
    };
    struct Link final {
        SpawnableHost* host = nullptr;
        std::uint64_t seen = 0; // `values` of the reader when this host last took them
        std::vector<Binding> bindings;
        // Signals it could not hear yet: its events wait to be read, or it got too many values in one frame.
        std::vector<global_game_io_detail::Fired> held;
        std::uint64_t heard = 0; // Signals up to this revision of the store are not for it: another reader gave it those
    };
    struct Value final {
        std::uint64_t revision = 0;
        bool has = false; // false: the package's initial value
        std::array<double, 16> lanes{};
    };
    struct Work final {
        Link* link = nullptr;
        bool started = false;
    };

    std::shared_ptr<GlobalGameIo> store;
    std::vector<global_game_io_detail::Fired> inbox; // under the store's mutex; once full a ring, which begins at `oldest`
    std::size_t oldest = 0;

    GlobalGameIoReader() = default;
    ~GlobalGameIoReader();
    GlobalGameIoReader(const GlobalGameIoReader&) = delete;
    GlobalGameIoReader& operator=(const GlobalGameIoReader&) = delete;

    void hear(const global_game_io_detail::Fired& signal) noexcept; // the game fired it
    void skip() noexcept; // what waits in the inbox is not heard
    static auto hasGlobals(const SpawnableHost& host) noexcept -> bool;
    void attach(std::shared_ptr<GlobalGameIo> value);
    void join(SpawnableHost& host); // a host without globals is ignored
    // Back to its package's values. movesOn: another reader of this store takes it, so it stays the sender of its Signals.
    void leave(SpawnableHost& host, bool movesOn = false) noexcept;
    // A debugger advances a host of this reader's world from now on: it gets a reader of its own, with what it has not heard
    // yet. join takes it back.
    void lend(SpawnableHost& host);
    void flush(SpawnableHost& host); // what it sent since the last advance goes to the store now
    // Before an advance: sorted, the hosts that take part, by address. Values first, then the Signals in call order.
    // frames and resting: null, or by frame whether its host rests in this advance and takes nothing.
    void begin(SpawnableHost* const* sorted, std::size_t count, const Threads& threads, const EffectFrame* frames = nullptr,
               const std::uint8_t* resting = nullptr);
    // After it: the Signals for hosts born in it, then what the hosts sent, in the order of the frames.
    void end(const EffectFrame* frames, std::size_t count);

private:
    std::uint64_t taken_ = 0, layout_ = 0; // of the store
    std::uint64_t valuesRevision_ = 1;
    std::size_t behind_ = 0;               // links that have not seen valuesRevision_
    std::vector<Value> values_;
    std::vector<global_game_io_detail::Fired> signals_;
    std::vector<Link> links_;
    std::vector<Work> work_;
    std::vector<const SpawnableHost*> resting_;
    std::vector<GlobalSignalEvent> collected_;
    global_game_io_detail::PropertyBlock collectedProperties_; // numbers of collected_: index in it + 1
    std::vector<std::uint32_t> copied_;                        // scratch of collect
    std::atomic<std::uint32_t> sent_{0}; // events that wait in the hosts
    std::atomic<std::uint32_t> held_{0}; // links with held Signals

    void take();
    void bind(Link& link, bool restore);
    void write(Link& link) noexcept;
    static void restore(Link& link) noexcept;
    void fire(Link& link, bool fresh) noexcept; // held Signals, then those of this advance
    void collect(SpawnableHost& host);
    void hand(); // what was collected, to the store
    void collectProperties(SpawnableHost& host, std::vector<GlobalSignalEvent>& events);
    void consume(std::size_t index) noexcept;
};

// The named I/O of a package with globals.
struct NamedIo::GlobalImpl final : NamedIo::Impl {
    struct Output final {
        std::size_t port = 0;
        std::uint8_t type = kLbGlobalNoType;
        GlobalId id{};
    };
    std::vector<Output> outputs;
    std::vector<GlobalSignalEvent> waiting;     // sent since the reader last collected
    std::atomic<std::uint32_t>* sent = nullptr; // the reader's count; null: nobody listens
    GlobalGameIoReader* reader = nullptr;       // that has it: its own, or the world's
    std::uint64_t sender = 0;
    std::uint32_t mismatches = 0;            // ports whose type is not the store's
    std::unique_ptr<GlobalGameIoReader> own; // of a host that advances on its own
    bool apart = false;                      // a debugger advances it, not its world

    explicit GlobalImpl(Instance& value) : Impl(value) { global = true; }
    void discard() noexcept;
    void reset() noexcept;
};

} // namespace liberafx
