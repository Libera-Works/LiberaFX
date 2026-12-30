#pragma once

// Global Game I/O (#290, docs/design/global-game-io.md): one place where a running game sets values, fires Signals and
// receives Signals for every effect. An EffectWorld (or a host that advances on its own) is given one and takes from it at
// the start of each advance.
//
// Threads: every function may be called from any thread at any time, also while effects advance; none waits for an advance.
// An advance takes the values and Signals when it starts, and all its effects see these; what is set or fired meanwhile
// belongs to the next advance.

#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Math/LbNameId.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx {

class SpawnableHost;
struct EventPropertyPort; // LbNamedIo.h
struct GlobalGameIoReader; // LbGlobalGameIoInternal.h

using GlobalId = std::array<std::uint8_t, 16>; // GUID bytes, big-endian, as in a package

enum class GlobalKind : std::uint8_t { InputProperty, InputSignal, OutputSignal };

// The Property Value Types: Float, Vector2, Vector3, Vector4, Color, Matrix, Bool, World Position.
inline constexpr std::uint8_t kLbGlobalTypeBool = 6, kLbGlobalTypeWorldPosition = 7;
inline constexpr std::uint8_t kLbGlobalNoType = 255; // a Signal without a value
inline constexpr std::size_t kLbMaxGlobals = 4096;
auto LIBERA_RUNTIME_CORE_API globalTypeWidth(std::uint8_t type) noexcept -> std::uint8_t;

// For the tools of an engine, when it imports or exports (#589): the block that a game loads from the text of a project.lfxsettings
// ("globalGameIo"; none is an empty list). False: out is empty, and error names the entry that is wrong.
LIBERA_RUNTIME_CORE_API auto convertGlobalList(std::string_view json, std::vector<std::uint8_t>& out, std::string& error) -> bool;

// One firing of a global Output Signal. Values are in effect coordinates, a World Position absolute.
struct GlobalSignalEvent final {
    GlobalId id{};
    // The effect that sent it. Null when it was destroyed or returned to its pool since.
    SpawnableHost* host = nullptr;
    std::uint64_t sender = 0; // its SpawnableHost::setGlobalSender; 0 with a null host
    double time = 0; // the effect's time
    std::uint8_t type = kLbGlobalNoType, width = 0;
    double values[16]{};
    double position[3]{}; // where it was sent, as NamedIoEvent::position
    std::uint32_t properties = 0; // for GlobalGameIo::signalProperty
    std::uint64_t effect = 0, instance = 0; // as NamedIoEvent has them; they stay when the effect is gone
};

// What the store knows of an id.
struct GlobalEntry final {
    GlobalKind kind{};
    std::uint8_t type = kLbGlobalNoType;
    bool listed = false; // false: only an effect has it, not the project's list
    std::string name;    // the list's, else the package's
};

struct GlobalGameIoStatistics final {
    std::size_t entries = 0;
    std::size_t waitingSignals = 0;    // sent by effects, not yet received by the game
    std::size_t mostWaitingSignals = 0;
    // Ports of joined effects whose type is not the entry's: they keep the package's value and hear nothing until the
    // effect is exported again.
    std::uint64_t typeMismatches = 0;
    std::uint64_t droppedProperties = 0; // Signals that came without Output Properties because too many were unread
    // Signals of the game that a world, or an effect that could not hear them, lost: each keeps the newest 1024.
    std::uint64_t droppedSignals = 0;
};

class LIBERA_RUNTIME_CORE_API GlobalGameIo final {
public:
    static Result create(std::shared_ptr<GlobalGameIo>& out) noexcept;
    ~GlobalGameIo();
    GlobalGameIo(const GlobalGameIo&) = delete;
    GlobalGameIo& operator=(const GlobalGameIo&) = delete;

    // The project's list, a block of convertGlobalList. Values the game has set stay, unless the entry has another type now.
    // Nothing changes when it is not a valid block; error says why.
    Result loadList(const void* block, std::size_t byteCount, std::string* error = nullptr) noexcept;
    // The host axes and unit of the spatial calls; effect coordinates until it is set. Places that the game set or sent before,
    // and no advance has taken as a Signal yet, are converted again: they stay where they are in the host's world.
    Result setCoordinateBasis(const CoordinateBasis& basis) noexcept;
    // For tools: the entry of a name (without regard to case), as the list has it.
    Result find(const char* name, GlobalKind kind, GlobalId& out) const noexcept;
    // NodeNotFound: neither the list nor a joined effect has this id.
    Result describe(const GlobalId& id, GlobalEntry& out) const noexcept;

    // NodeNotFound: neither the list nor a joined effect has this id with this kind. The same value again costs nothing.
    Result setProperty(const GlobalId& id, const double* values, std::size_t width) noexcept;
    Result setSpatialProperty(const GlobalId& id, SpatialValueKind kind, const double* values, std::size_t width) noexcept;
    // The value that holds now: the game's, or the initial one.
    Result property(const GlobalId& id, double values[16], std::uint8_t& width) const noexcept;
    Result spatialProperty(const GlobalId& id, SpatialValueKind kind, double values[16], std::uint8_t& width) const noexcept;
    Result clearProperty(const GlobalId& id) noexcept; // back to the initial value
    Result fireSignal(const GlobalId& id, const double* values, std::size_t width) noexcept;
    Result fireSpatialSignal(const GlobalId& id, SpatialValueKind kind, const double* values, std::size_t width) noexcept;

    // What effects sent, in the order of the advances, then of the effects in them, then of each effect's Signals.
    bool nextSignal(GlobalSignalEvent& out) noexcept;
    // An Output Property of the effect that sent it, as it was then (docs/design/game-api.md §8); effect coordinates, a World
    // value absolute. Until the first advance of its world after nextSignal gave the event. NodeNotFound: no such Output
    // Property. NotReady: that advance has begun. QueueRejected: too many were unread.
    Result signalProperty(const GlobalSignalEvent& signal, NameId name, double values[16], std::uint8_t& width,
                          EventPropertyPort* port = nullptr) const noexcept;
    GlobalGameIoStatistics statistics() const noexcept;

    struct Impl;

private:
    friend struct GlobalGameIoReader;
    explicit GlobalGameIo(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace liberafx
