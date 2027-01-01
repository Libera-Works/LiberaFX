// #647: what the effect says to a call of the game with a name (LbGameCall.h).
#include "liberafx/engine/Host/LbGameCall.h"
#include "liberafx/engine/Host/LbNamedIo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <utility>

namespace liberafx::game_call_detail
{
constexpr auto kLbEnginePrefix = std::string_view("__LFX_"); // the engine fills these in; the game does not see them

auto wantedKind(const GameCall& call) noexcept -> std::uint8_t
{
    return static_cast<std::uint8_t>(call.kind == GameCallKind::SendSignal ? NamedIoKind::InputSignal : NamedIoKind::InputProperty);
}

auto find(const std::vector<PackageGameIoPort>& ports, const GameCall& call) noexcept -> const PackageGameIoPort*
{
    for (const auto& port : ports)
        if (!port.signalValue && port.kind == wantedKind(call) && NameId(std::string_view(port.name)) == call.name) return &port;
    return nullptr;
}

// The port that says which value the call has to bring: the property itself, or the value of the Signal behind it. Null: none.
auto valueOf(const std::vector<PackageGameIoPort>& ports, const PackageGameIoPort& port) noexcept -> const PackageGameIoPort*
{
    if (port.kind == static_cast<std::uint8_t>(NamedIoKind::InputProperty)) return &port;
    const auto next = static_cast<std::size_t>(&port - ports.data()) + 1;
    return next < ports.size() && ports[next].signalValue && ports[next].name == port.name ? &ports[next] : nullptr;
}

auto typeName(std::size_t width) -> std::string
{
    return width == 1 ? "a Float" : width == 16 ? "a Matrix" : width >= 2 && width <= 4 ? "a Vector" + std::to_string(width) : std::to_string(width) + " numbers";
}

auto typeName(const PackageGameIoPort& port) -> std::string
{
    return port.isBool ? "a Bool" : port.isColor ? "a Color" : typeName(port.width);
}

auto callName(GameCallKind kind) -> std::string
{
    return kind == GameCallKind::SendSignal ? "Send Signal: " : kind == GameCallKind::ClearProperty ? "Clear Property: " : "Set Property: ";
}

// So many letters are put in, taken out or changed to make one of the other; upper and lower case are the same letter.
auto lettersApart(std::string_view a, std::string_view b) -> std::size_t
{
    const auto small = [](char letter) { return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter; };
    auto row = std::vector<std::size_t>(b.size() + 1);
    std::iota(row.begin(), row.end(), std::size_t{});
    for (auto i = std::size_t{1}; i <= a.size(); ++i)
    {
        auto corner = std::exchange(row[0], i);
        for (auto j = std::size_t{1}; j <= b.size(); ++j)
            corner = std::exchange(row[j], std::min({row[j] + 1, row[j - 1] + 1, corner + (small(a[i - 1]) == small(b[j - 1]) ? 0 : 1)}));
    }
    return row.back();
}
} // namespace liberafx::game_call_detail

namespace liberafx
{
auto checkGameCall(const std::vector<PackageGameIoPort>& ports, const GameCall& call) noexcept -> Result
{
    using namespace game_call_detail;
    const auto brings = call.kind != GameCallKind::ClearProperty && call.values && call.width != 0;
    if (brings && call.space)
    {
        auto converted = std::array<double, 16>{};
        if (const auto result = convertCoordinates(CoordinateBasis{}, *call.space, false, call.values, call.width, converted.data()); result != Result::Ok)
            return result;
    }
    const auto* port = find(ports, call);
    if (!call.name || (!port && !ports.empty())) return Result::NodeNotFound;
    if (call.kind == GameCallKind::ClearProperty) return Result::Ok;
    const auto width = brings ? call.width : 0;
    if (port)
    {
        const auto* value = valueOf(ports, *port);
        if (width != (value ? value->width : 0u)) return Result::InvalidValueType;
    }
    else if (width != 16 && (width > 4 || (width == 0 && call.kind == GameCallKind::SetProperty))) return Result::InvalidValueType;
    for (auto lane = std::size_t{}; lane < width; ++lane)
        if (!std::isfinite(call.values[lane])) return Result::NonFinite;
    return Result::Ok;
}

auto isGameCallMistake(Result why) noexcept -> bool
{
    return why == Result::NodeNotFound || why == Result::InvalidValueType || why == Result::InvalidArgument || why == Result::NonFinite;
}

auto gameCallProblem(const std::vector<PackageGameIoPort>& ports, const GameCall& call, Result why) -> std::string
{
    using namespace game_call_detail;
    const auto made = callName(call.kind), what = std::string(call.kind == GameCallKind::SendSignal ? "Input Signal" : "Input Property");
    const auto name = call.text.empty() ? "number " + std::to_string(call.name.value) : "'" + std::string(call.text) + "'";
    if (why == Result::NodeNotFound)
    {
        if (!call.name) return made + "An " + what + " needs a name.";
        auto names = std::string{}, meant = std::string{};
        auto nearest = call.text.empty() ? std::size_t{} : call.text.size() / 3 + 1; // farther away it is another word
        for (const auto& port : ports)
        {
            if (port.signalValue || port.kind != wantedKind(call) || std::string_view(port.name).substr(0, kLbEnginePrefix.size()) == kLbEnginePrefix) continue;
            names += (names.empty() ? "" : ", ") + port.name;
            if (const auto apart = nearest ? lettersApart(call.text, port.name) : nearest; apart < nearest) (nearest = apart, meant = port.name);
        }
        return made + "The effect has no " + what + ' ' + name + '.' + (meant.empty() ? "" : " Did you mean '" + meant + "'?") + " It has: " +
            (names.empty() ? "none" : names) + '.';
    }
    if (why == Result::NonFinite) return made + "The value for the " + what + ' ' + name + " is not a finite number.";
    const auto given = call.values && call.width != 0 ? "the value is " + typeName(call.width) : std::string("there is no value");
    const auto* port = find(ports, call);
    const auto* value = port ? valueOf(ports, *port) : nullptr;
    if (!port || (value && value->width == call.width)) return made + "The " + what + ' ' + name + " cannot take this value: " + given + '.';
    return made + "The " + what + ' ' + name + " takes " + (value ? typeName(*value) : std::string("no value")) + ", and " + given + '.';
}
} // namespace liberafx
