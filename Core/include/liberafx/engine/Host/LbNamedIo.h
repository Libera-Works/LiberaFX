#pragma once

#include "liberafx/engine/Host/LbLifetime.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx {

struct SpawnablePackageGlobal;

enum class NamedIoKind : std::uint8_t {
    InputProperty, InputSignal, OutputProperty, OutputSignal, OwnerMatrix,
    // #112: a Post Process Screen's values or control rows (16 lanes); read by the runtime, never published.
    PostProcess
};

struct NamedIoPort final {
    const char* name = nullptr;
    NamedIoKind kind{};
    std::uint8_t nodeId[16]{};
    std::uint8_t additionalNodeIds[3][16]{};
    std::uint8_t width = 0;
    bool isColor = false;
    std::uint8_t nodeCount = 0;
    // #144 stage 5: a World Position or a world transform; see NamedIo::setOrigin.
    bool isWorld = false;
    // #196: the value of the signal port right before this one, with the same name (an Input Property after an
    // Input Signal, an Output Property after an Output Signal). Not a property for the game: setProperty and the
    // property events skip it; fireSignal with values writes it, and output signal events carry it.
    bool signalValue = false;
    // #290: the World Position of the Output Signal before it (after its value), with the same name. Not a property for
    // the game either. 1: of every Signal; 2: only of those that bring one (setTravelling).
    std::uint8_t signalPosition = 0;
};

// #369: a value for the node an Output Signal's value port reads, that came from a group with the Signal.
struct NamedIoTravel final {
    std::uint8_t nodeId[16]{};
    double values[4]{};
};

// #290: what an Output Property that came with a Signal is, for its conversion to the engine's coordinates.
struct EventPropertyPort final {
    bool isColor = false;
    bool isWorld = false; // a World Position, or a Matrix in the world
};

struct NamedIoIdentity final {
    std::uint8_t containerId[16]{};
    std::uint64_t instanceId = 0;
};

struct NamedIoEvent final {
    NamedIoIdentity identity{};
    std::uint32_t portIndex = 0;
    NamedIoKind kind{};
    std::uint8_t width = 0;
    bool isColor = false;
    double values[16]{};
    // #290: an Output Signal's place, absolute effect coordinates: its Position pin, else what came with the Signal out of
    // a group, else the effect's place.
    double position[3]{};
    // The effect's Output Properties of that moment, for SpawnableHost::eventProperty (docs/design/game-api.md §8).
    std::uint32_t properties = 0;
    // #352: SpawnableHost::effectId, and the instance that sent an Output Signal, counted over all groups of the effect: it
    // stays with the Signal on its way out of the groups. 0: the effect itself.
    std::uint64_t effect = 0, instance = 0;
};

// Explicit game-facing ports only, not group-local boundary ports. An
// owner-thread facade around one initialized Instance. Descriptors and
// names are copied at creation; the Instance and its Program must outlive it.
// Events are queued data, never callbacks into host objects during evaluation.
class LIBERA_RUNTIME_CORE_API NamedIo final {
public:
    static Result create(Instance& instance, const NamedIoPort* ports,
                         std::size_t count, std::size_t eventCapacity,
                         std::unique_ptr<NamedIo>& out,
                         const NamedIoIdentity& identity = {}) noexcept;
    // #290: the same for a package with global ports (one per global, in its order; type: SpawnablePackageGlobal). Names
    // do not reach these ports, and their Output Signals go to the effect's GlobalGameIo instead of the events here.
    static Result createWithGlobals(Instance& instance, const NamedIoPort* ports, std::size_t count,
                                    std::size_t eventCapacity, std::unique_ptr<NamedIo>& out,
                                    const std::vector<SpawnablePackageGlobal>& globals) noexcept;
    ~NamedIo();
    NamedIo(const NamedIo&) = delete;
    NamedIo& operator=(const NamedIo&) = delete;

    // Rebind after the same Instance has been reinitialized. Keeps port/event
    // storage, discards prior inputs/publications and attaches the new handles.
    Result resetBindings() noexcept;
    // Accepted from the creation on. A World value set before the origin is known moves with it (setOrigin).
    Result setProperty(const char* name, const double* values, std::size_t width) noexcept;
    // #290: an Input Property's value that holds now, or an Output Property's of the last completed evaluation (NotReady
    // before the start); World values are absolute. A name belongs to one port only.
    Result property(const char* name, double values[16], std::uint8_t& width) const noexcept;
    // #290: an Input Property back to the program's own value.
    Result clearProperty(const char* name, const Program& program) noexcept;
    // #424: what this placed effect starts the property with in place of the program's value; null: the program's again. It
    // holds until the game sets one, and clearProperty goes back to it. Not for a place in the world (InvalidValueType).
    Result setStartProperty(const char* name, const double* values, std::size_t width, const Program& program) noexcept;
    // An editor changed one number of the package's value while the effect plays: clearProperty goes back to it, and a value
    // that this placed effect has of its own stays.
    void editProperty(const std::uint8_t nodeId[16], std::uint8_t component, double value, const Program& program) noexcept;
    // values: a 3x4 (width 12) or a 4x4 whose row 3 is (0, 0, 0, 1) (width 16), row-major, column vectors, absolute
    // effect-basis coordinates; the origin is subtracted from the translation.
    Result setOwnerMatrix(const double* values, std::size_t width) noexcept;
    // #144 stage 5 (docs/design/vm-typed-values.md, "The float/double boundary"): the instance origin O in effect
    // coordinates (double). Inside the instance every value is relative to O. Owner Matrix and World ports (a World
    // Position Float3, or the reserved camera and discontinuity matrices) are given in absolute coordinates: O is
    // subtracted in double on input and added back to published World outputs. Default (0, 0, 0).
    Result setOrigin(const double origin[3]) noexcept;
    // #290: the owner's matrix (row-major, absolute, 16 values), where an Output Signal without a position is sent from.
    // The caller keeps it alive. Without one: what setOwnerMatrix got, else the origin.
    void setOwnerPlace(const double* ownerMatrix) noexcept;
    // #112: the Post Process Screens' current rows, 32 doubles each (16 values, then 16 control lanes), in
    // compile order. count = how many Screens; out may be null to ask only for the count.
    Result postProcessScreens(double* out, std::uint8_t (*nodes)[16], std::size_t capacity, std::size_t& count) const noexcept;
    // #526: the Output Properties that post_process::propertyIndex knows, one for each call: starts at next = 0, NodeNotFound
    // after the last. values: of the last completed evaluation, a World Position absolute.
    Result postProcessProperty(std::size_t& next, std::size_t& property, double values[4]) const noexcept;
    // Must be called after initial input/binding setup. Calling it again is
    // idempotent; restart requires reinitializing the instance and resetting or replacing this facade.
    Result start(double time, const std::uint8_t* onStartNodeId,
                 std::size_t instructionBudget) noexcept;
    // Capture a finite duration from the initial evaluation before publishing
    // properties or dispatching OnStart. Requires a fresh facade.
    Result startCaptured(double time, const std::uint8_t* onStartNodeId,
                         std::size_t instructionBudget, const std::uint8_t lifeNodeId[16],
                         Lifetime& lifetime) noexcept;
    Result update(double time) noexcept;
    Result fireSignal(const char* name, double time, std::size_t instructionBudget) noexcept;
    // #196: fires a signal that carries a value. width must be the value port's (0 with values null for a signal
    // without one). The value is written first, so the work the signal starts reads this firing's value.
    Result fireSignal(const char* name, const double* values, std::size_t width, double time,
                      std::size_t instructionBudget) noexcept;
    // #196: writes a valued signal's value (relative to the origin for World ports) without firing: for hosts that
    // dispatch the signal themselves. InvalidValueType when the signal has no value or width differs.
    Result setSignalValue(const char* name, const double* values, std::size_t width) noexcept;
    // #196: the checks fireSignal makes before it runs anything (name, value count, finite values), so a host can
    // reject a bad call without treating it as a failure of the effect.
    Result checkSignal(const char* name, const double* values, std::size_t width) const noexcept;
    Result fireLifecycleSignal(const SignalHandle& signal, double time, std::size_t instructionBudget) noexcept;
    Result fireDeferredSignal(double time, std::size_t instructionBudget) noexcept;
    // Intended for a compiled output-signal callback. Only queues a record.
    Result emitSignal(const char* name) noexcept;
    // #369: until called again, an Output Signal whose value node is one of these carries that value instead of its own.
    // The caller keeps the list alive and ends with (null, 0).
    void setTravelling(const NamedIoTravel* values, std::size_t count) noexcept;
    // Retry this after draining if update reported QueueRejected.
    Result publishProperties() noexcept;
    // #376: an effect's host asks the game to read its events between advances, so in one the queue grows, not refuses.
    void growEvents() noexcept;
    // #419: while silent (an effect's warm-up), Output Signals reach nobody outside and Output Properties are not
    // published; publishProperties after it gives the game the values they have then.
    void setSilent(bool silent) noexcept;
    std::size_t queuedEvents() const noexcept;
    bool popEvent(NamedIoEvent& out) noexcept;
    void discardEvents() noexcept; // also what a GlobalGameIo has not taken yet
    bool peekEvent(NamedIoEvent& out) const noexcept;
    const char* portName(std::size_t index) const noexcept;

private:
    friend class SpawnableHost;
    friend struct GlobalGameIoReader;
    struct Impl;
    struct GlobalImpl; // LbGlobalGameIoInternal.h
    // Not final: an empty base takes no room in the pointer.
    struct ImplDelete { void operator()(Impl* value) const noexcept; };
    using ImplPtr = std::unique_ptr<Impl, ImplDelete>;
    static Result observeSignal(void* context, const std::uint8_t nodeId[16]) noexcept;
    static Result observeGlobalSignal(void* context, const std::uint8_t nodeId[16]) noexcept;
    static Result createInto(ImplPtr impl, const NamedIoPort* ports, std::size_t count, std::size_t eventCapacity,
                             std::unique_ptr<NamedIo>& out);
    // Finishes a dispatch that a full event queue stopped.
    Result continueSignals(std::size_t instructionBudget) noexcept;
    bool signalsPending() const noexcept;
    Result firePort(std::size_t index, const double* values, std::size_t width, double time,
                    std::size_t instructionBudget) noexcept;
    Result startInternal(double time, const std::uint8_t* onStartNodeId,
                         std::size_t instructionBudget, const std::uint8_t* lifeNodeId,
                         Lifetime* lifetime) noexcept;
    static Result attachObserver(Impl& impl) noexcept;
    explicit NamedIo(ImplPtr impl) noexcept;
    ImplPtr impl_;
};

}
