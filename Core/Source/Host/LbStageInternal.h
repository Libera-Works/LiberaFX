#pragma once

// What a Stage holds. LbStage.cpp has the frame, LbStageEvents.cpp the list of events.

#include "LbSignalProperties.h"
#include "LbTicks.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbStage.h"

#include <atomic>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace liberafx::stage_detail {

// The live instances of one player, each with a small number that is used again.
class ScopeSlots final {
public:
    static constexpr std::uint32_t kLbNoSlot = 0xffffffffu;
    struct Slot final {
        std::uint8_t container[16]{};
        std::uint64_t instance = 0;
        std::uint64_t batch = 0;  // the changes in which it began
        std::size_t change = 0;   // its place in them
    };
    auto find(const std::uint8_t container[16], std::uint64_t instance) const noexcept -> std::uint32_t
    {
        if (table_.empty()) return kLbNoSlot;
        for (auto at = home(container, instance);; at = (at + 1) & mask())
        {
            const auto entry = table_[at];
            if (!entry) return kLbNoSlot;
            if (same(slots_[entry - 1], container, instance)) return entry - 1;
        }
    }
    auto add(const std::uint8_t container[16], std::uint64_t instance) -> std::uint32_t // may throw, then nothing changed
    {
        if ((live_ + 1) * 2 > table_.size()) grow();
        if (free_.empty())
        {
            free_.reserve(slots_.size() + 1);
            slots_.emplace_back();
            free_.push_back(static_cast<std::uint32_t>(slots_.size() - 1));
        }
        const auto slot = free_.back();
        free_.pop_back();
        std::memcpy(slots_[slot].container, container, 16);
        slots_[slot].instance = instance;
        put(slot);
        ++live_;
        return slot;
    }
    void remove(std::uint32_t slot) noexcept
    {
        auto at = home(slots_[slot].container, slots_[slot].instance);
        while (table_[at] != slot + 1) at = (at + 1) & mask();
        table_[at] = 0;
        // What stood behind it moves up, so that a search never stops too early.
        for (auto next = (at + 1) & mask(); table_[next]; next = (next + 1) & mask())
        {
            const auto entry = table_[next];
            table_[next] = 0;
            put(entry - 1);
        }
        free_.push_back(slot); // add made room
        --live_;
    }
    void clear() noexcept
    {
        slots_.clear();
        free_.clear();
        std::fill(table_.begin(), table_.end(), 0u);
        live_ = 0;
    }
    auto operator[](std::uint32_t slot) noexcept -> Slot& { return slots_[slot]; }

private:
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> free_, table_; // table_: slot + 1, 0: none; a power of two long, at most half full
    std::size_t live_ = 0;

    static auto same(const Slot& slot, const std::uint8_t container[16], std::uint64_t instance) noexcept -> bool
    {
        return slot.instance == instance && std::memcmp(slot.container, container, 16) == 0;
    }
    auto mask() const noexcept -> std::size_t { return table_.size() - 1; }
    auto home(const std::uint8_t container[16], std::uint64_t instance) const noexcept -> std::size_t
    {
        auto first = std::uint64_t{};
        std::memcpy(&first, container, sizeof(first));
        return static_cast<std::size_t>(((first ^ instance) * 0x9E3779B97F4A7C15ull) >> 32) & mask();
    }
    void put(std::uint32_t slot) noexcept
    {
        auto at = home(slots_[slot].container, slots_[slot].instance);
        while (table_[at]) at = (at + 1) & mask();
        table_[at] = slot + 1;
    }
    void grow()
    {
        auto live = std::vector<std::uint32_t>{};
        live.reserve(live_);
        for (const auto entry : table_)
            if (entry) live.push_back(entry - 1);
        table_ = std::vector<std::uint32_t>(std::max<std::size_t>(16, table_.size() * 2));
        for (const auto slot : live) put(slot);
    }
};

// What of an event waits: the payload stands in the list of its kind. player: Player::id_, for a game may destroy a thousand
// objects in one call, and each would have to be searched for in every list.
struct Record final {
    StageEventKind kind{};
    std::uint8_t phase = 0; // of the end of a play: Error 1, Gone of an instance 2, Gone 3, Finished 4
    std::uint64_t player = 0, user = 0, effect = 0, order = 0;
    std::uint32_t play = 0;
    std::size_t payload = 0;
};
struct WaitingSignal final {
    NamedIoEvent event{};
    SpawnableHost* host = nullptr;
    // The host has advanced since: its Output Properties of that moment, in keptLanes.
    std::shared_ptr<const signal_properties::Layout> layout;
    std::size_t lane = 0;
};
struct WaitingEnd final {
    std::uint64_t player = 0, user = 0, effect = 0, order = 0;
    std::uint32_t play = 0;
    FinishReason reason{};
    Result result = Result::Ok;
    bool later = false; // a handler of an end made it: it waits for the next frame
    std::string message;
};
// The plays whose State Signals may still come.
struct EffectEntry final {
    std::uint64_t player = 0, user = 0, order = 0;
    std::uint32_t play = 0;
    bool over = false, later = false;
};
struct Added final {
    Player* player = nullptr;
    const EffectWorld* world = nullptr;
    StageAdd values{};
};
struct Retired final {
    std::shared_ptr<SpawnableHost> host;
    const EffectWorld* world = nullptr;
};
struct Forced final {
    const Player* player = nullptr;
    std::uint32_t play = 0; // instance numbers start again with a new play
    NamedIoIdentity scope{};
};

} // namespace liberafx::stage_detail

namespace liberafx {

struct Stage::Impl final {
    StageOptions options;
    std::atomic<bool> advancing{false};
    std::uint64_t orders = 0, ids = 0; // count the plays and the players
    std::unordered_map<std::uint64_t, Player*> players;

    // The frame.
    EffectWorld* world = nullptr;
    double worldDelta = 0;
    ticks::FrameLength frameLength; // #623: every length that an engine gives goes through it, here and nowhere else
    bool open = false;
    int depth = 0;             // 2 and more: a step by hand inside a handler
    std::size_t stepBegin = 0; // the items of this step; those before it have advanced
    bool stepped = false;      // these have too
    bool drawing = false;      // the engine reads the items: from the begin of a frame or step until it asks for events
    std::vector<StageItem> items;
    std::vector<stage_detail::Added> added;
    std::vector<EffectFrame> frames;
    std::vector<std::size_t> frameItems;
    std::vector<stage_detail::Retired> retired; // hosts of plays that are over, until the next frame of their world

    // The events.
    enum class Telling : std::uint8_t { Before, Effects, Ends };
    Telling telling = Telling::Before;
    bool inHandler = false; // the game has an event
    bool inEnd = false;     // it is one of the end of a play
    std::vector<stage_detail::Record> queue, gathered;
    std::size_t head = 0;
    std::vector<stage_detail::WaitingSignal> signals;
    std::vector<SpawnableHostEvent> lives;
    std::vector<stage_detail::WaitingEnd> ends, told; // that wait; that are in the queue
    std::vector<StateSignal> states, stateRecords;    // collected; in the queue
    std::vector<double> keptLanes;
    std::vector<std::uint64_t> heldEnds; // players whose effect has ended and that may not be in items (on hold, or left by close): eachEnded
    std::vector<std::uint64_t> endsLeft; // the next heldEnds, inside closeEnded only
    std::vector<std::uint64_t> dropped; // effects whose Signals nobody gets any more, until no Signal waits anywhere
    std::vector<stage_detail::Forced> forced;
    std::unordered_map<std::uint64_t, stage_detail::EffectEntry> effects;

    // The event that the game has now.
    stage_detail::WaitingSignal currentSignal;
    std::size_t currentPayload = 0; // its place in signals
    GlobalSignalEvent currentGlobal{};
    SpawnableHostEvent currentLife{};
    std::string currentMessage;
    StageEventKind currentKind = StageEventKind::Error;

    // The render scopes.
    std::vector<StageScopeChange> changes, changesOut;
    std::uint64_t batch = 1;
    std::unordered_map<const Player*, stage_detail::ScopeSlots> slots;

    bool takesCalls() const noexcept { return !advancing.load(std::memory_order_acquire); }
    bool allTold() const noexcept { return head == queue.size() && gathered.empty(); }
    bool isDropped(std::uint64_t effect) const noexcept;
    Player* find(std::uint64_t id) const noexcept; // null: it is gone

    void sortNewItems() noexcept;
    Result begin(EffectWorld& at, double delta) noexcept;
    void close() noexcept;
    template<class Over> void eachEnded(const Over& over);
    bool gatherLast();
    void closeEnded(bool withGlobals) noexcept;
    void freeRetired() noexcept;
    Result settle(StageItem& item, Result result);
    void gather(Player& player, SpawnableHost& host, std::uint32_t play);
    void gatherLives(Player& player, SpawnableHost& host, std::uint32_t play);
    void keepProperties(std::size_t from, SpawnableHost& host);
    void keepWaitingProperties();
    void collectEnds(bool late);
    void collectStates();
    bool give(const stage_detail::Record& record, StageEvent& out);
    void forget(Player& player) noexcept;
};

} // namespace liberafx
