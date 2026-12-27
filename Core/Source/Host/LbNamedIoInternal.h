#pragma once

#include "LbNamedIoEventRing.h"
#include "liberafx/engine/Host/LbNamedIo.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace liberafx {
namespace named_io_detail {

struct Port final {
    std::string name;
    NamedIoKind kind{};
    std::array<std::uint8_t, 16> nodeId{};
    std::array<std::array<std::uint8_t, 16>, 4> nodeIds{};
    std::uint8_t width = 0;
    bool isColor = false;
    bool isWorld = false;
    bool signalValue = false;
    std::uint8_t signalPosition = 0;
    std::uint8_t nodeCount = 1;
    std::array<ParameterHandle, 16> parameters{};
    std::array<ValueHandle, 4> values{};
    SignalHandle signal{};
    // An Output Property: what was published last. An Input Property that is a World value: what the game set, absolute
    // (published: it did), so the value follows an origin that becomes known later (#290). The Owner Matrix: the same
    // while there is no ownerPlace.
    std::array<double, 16> previous{};
    bool published = false;
    // #424, an Input Property: the value of this placed effect in place of the package's, and whether the game set one since.
    std::array<double, 4> start{};
    // The package's value as an editor changed it since the effect was loaded, for the lanes in editedLanes.
    std::array<double, 16> edited{};
    std::uint16_t editedLanes = 0;
    bool hasStart = false;
    bool fromGame = false;
    // #526: this Output Property's place in LbPostProcessModules.generated.h (post_process::propertyIndex), or -1.
    std::int8_t postProcess = -1;
    std::uint64_t sent = 0; // #352: an Output Signal: how often it was sent since the effect started
};

inline auto validName(const char* name, std::size_t& length) noexcept -> bool
{
    length = 0;
    if (!name)
    {
        return false;
    }
    for (; length <= 128 && name[length]; ++length)
    {
        if (static_cast<unsigned char>(name[length]) < 32 || name[length] == 127)
        {
            return false;
        }
    }
    return length > 0 && length <= 128 && name[0] != ' ' && name[length - 1] != ' ';
}

// #144 stage 5: moves a World value between absolute and origin-relative coordinates, in double (sign -1: subtract
// the origin, +1: add it). Width 3 is a position; width 12 or 16 a row-major transform (translation at 3, 7, 11).
inline void shiftWorld(double* values, std::size_t width, const double origin[3], double sign) noexcept
{
    if (width == 3)
        for (auto axis = 0u; axis < 3; ++axis) values[axis] += sign * origin[axis];
    else if (width == 12 || width == 16)
        for (auto axis = 0u; axis < 3; ++axis) values[axis * 4 + 3] += sign * origin[axis];
}

inline auto inlineJob(void*, Job job, void* context) noexcept -> bool
{
    job(context);
    return true;
}

struct ExecutionScope final {
    bool& flag;

    explicit ExecutionScope(bool& value) noexcept : flag(value)
    {
        flag = true;
    }

    ~ExecutionScope()
    {
        flag = false;
    }
};

}

struct NamedIo::Impl {
    Instance& instance;
    std::vector<named_io_detail::Port> ports;
    std::vector<NameId> names; // #593: of each port, side by side for find
    named_io_detail::NamedIoEventRing events;
    std::size_t instructionBudget = 10000;
    bool started = false;
    bool executing = false;
    bool dispatching = false;
    bool observerAttached = false;
    std::uint32_t travellingCount : 29;
    std::uint32_t growing : 1; // #376: growEvents
    std::uint32_t silent : 1; // #419: setSilent
    std::uint32_t global : 1; // #290: this is a NamedIo::GlobalImpl (LbGlobalGameIoInternal.h)
    NamedIoIdentity identity{};
    std::array<double, 3> origin{};
    const NamedIoTravel* travelling = nullptr;
    const double* ownerPlace = nullptr;
    // #352: the instance whose Signal runs in the effect's graph now (0: none), and whether an Output Signal left with it.
    std::uint64_t sendingInstance = 0;
    bool instanceSent = false;

    explicit Impl(Instance& value) : instance(value), travellingCount(0), growing(0), silent(0), global(0) {}

    // Room for `more` events; a host's queue grows, any other is full at its capacity.
    auto room(std::size_t more = 1) noexcept -> bool
    {
        return more <= events.room() || (growing && events.makeRoom(more));
    }

    auto find(NameId name, NamedIoKind kind) noexcept -> named_io_detail::Port*
    {
        for (auto index = std::size_t{}; name && index < names.size(); ++index)
        {
            auto& port = ports[index];
            if (names[index] == name && port.kind == kind && !port.signalValue && !port.signalPosition) return &port;
        }
        return nullptr;
    }
    auto idOf(const named_io_detail::Port& port) const noexcept -> NameId
    {
        return names[static_cast<std::size_t>(&port - ports.data())];
    }

    // #196: the value port of the signal at index, or null.
    auto signalValueOf(std::size_t index) noexcept -> named_io_detail::Port*
    {
        return index + 1 < ports.size() && ports[index + 1].signalValue ? &ports[index + 1] : nullptr;
    }

    // #290: where the Output Signal at index is sent from now, absolute.
    auto placeOf(std::size_t index, double out[3]) noexcept -> Result;

    // The snapshot of the effect's Output Properties for a Signal that is sent now (game-api.md §8).
    auto openProperties() noexcept -> std::uint32_t
    {
        auto* store = events.properties();
        auto fresh = false; // the host writes the values at the end of the step
        return store ? store->open({0, 0, store->origin}, fresh) : signal_properties::kLbNone;
    }

    // values: the event's values in the layout of valuePort (the port itself when null). A signal event with a
    // value port carries that port's width, colour flag and values (#196).
    void append(std::size_t index, const double* values,
                const named_io_detail::Port* valuePort = nullptr, const double* place = nullptr) noexcept
    {
        auto& port = ports[index];
        if (silent && port.kind == NamedIoKind::OutputSignal) return;
        const auto& layout = valuePort ? *valuePort : port;
        auto event = NamedIoEvent{};
        event.identity = identity;
        event.portIndex = static_cast<std::uint32_t>(index);
        event.kind = port.kind;
        event.width = layout.width;
        event.isColor = layout.isColor;
        if (place) std::copy_n(place, 3, event.position);
        if (port.kind == NamedIoKind::OutputSignal)
        {
            event.properties = openProperties();
            event.instance = sendingInstance;
            instanceSent = true;
            ++port.sent;
        }
        if (values)
        {
            for (auto lane = 0u; lane < layout.width; ++lane)
            {
                event.values[lane] = values[lane];
            }
            if (layout.isWorld) named_io_detail::shiftWorld(event.values, layout.width, origin.data(), 1.0);
        }
        events.push(event);
    }
    auto writeSignalValue(named_io_detail::Port& valuePort, const double* values,
                          std::size_t width) noexcept -> Result;

    auto addPort(const NamedIoPort& source) -> Result;
    // The game's value of an Input Property port, absolute for a World port.
    auto writeProperty(named_io_detail::Port& port, const double* values, std::size_t width) noexcept -> Result;
    auto setParameters(const ParameterHandle* parameters, const double* values,
                       std::size_t width) noexcept -> Result;
    auto readOutputValues(const named_io_detail::Port& port,
                          std::array<double, 16>& values) noexcept -> Result;
    auto readProperty(const named_io_detail::Port& port, std::array<double, 16>& values) noexcept -> Result;
    auto readSignalOutput(const named_io_detail::Port& port, std::array<double, 16>& values) noexcept -> Result;
    auto outputChanged(const named_io_detail::Port& port,
                       const std::array<double, 16>& values) const noexcept -> bool;
    auto publishProperties() noexcept -> Result;
};

}
