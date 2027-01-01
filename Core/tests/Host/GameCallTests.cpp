// #647: what the effect says to a call of the game with a name, and that the log hears of a mistake once per play and name.
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbGameCall.h"
#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Host/LbStage.h"

#include <cstdio>
#include <limits>
#include <memory>

namespace {
using namespace liberafx;
using Ports = std::vector<PackageGameIoPort>;

auto port(const char* name, NamedIoKind kind, std::uint8_t width = 0) -> PackageGameIoPort
{
    auto out = PackageGameIoPort{};
    out.name = name;
    out.kind = static_cast<std::uint8_t>(kind);
    out.width = width;
    return out;
}

auto effect() -> Ports
{
    auto ports = Ports{port("Rate", NamedIoKind::InputProperty, 1), port("Lit", NamedIoKind::InputProperty, 1), port("Tint", NamedIoKind::InputProperty, 4),
        port("__LFX_Owner", NamedIoKind::InputProperty, 16), port("Heard", NamedIoKind::OutputProperty, 1), port("Go", NamedIoKind::InputSignal),
        port("Hit", NamedIoKind::InputSignal), port("Hit", NamedIoKind::InputProperty, 3), port("Done", NamedIoKind::OutputSignal)};
    ports[1].isBool = ports[2].isColor = ports[7].signalValue = true;
    return ports;
}

const double kLbNumbers[16]{1, 2, 3, 4, 5};

auto call(GameCallKind kind, const char* name, std::size_t width = 0) -> GameCall
{
    return {kind, name, name, width ? kLbNumbers : nullptr, width, {}};
}
constexpr auto kLbSet = GameCallKind::SetProperty, kLbClear = GameCallKind::ClearProperty, kLbSend = GameCallKind::SendSignal;

void results()
{
    const auto known = effect();
    const auto is = [&](const GameCall& made, Result wanted) { return checkGameCall(known, made) == wanted; };
    LIBERAFX_CHECK(is(call(kLbSet, "Rate", 1), Result::Ok) && is(call(kLbSet, "Tint", 4), Result::Ok) && is(call(kLbClear, "Rate"), Result::Ok));
    LIBERAFX_CHECK(is(call(kLbSet, "rate", 1), Result::NodeNotFound) && is(call(kLbClear, "rate"), Result::NodeNotFound) && is(call(kLbSend, "go"), Result::NodeNotFound));
    // An output, the value of a Signal and a name of the other kind are none that the game sets.
    LIBERAFX_CHECK(is(call(kLbSet, "Heard", 1), Result::NodeNotFound) && is(call(kLbSet, "Hit", 3), Result::NodeNotFound) &&
        is(call(kLbSend, "Done"), Result::NodeNotFound) && is(call(kLbSend, "Rate"), Result::NodeNotFound) && is(call(kLbSet, "", 1), Result::NodeNotFound));
    LIBERAFX_CHECK(is(call(kLbSet, "Rate", 3), Result::InvalidValueType) && is(call(kLbSet, "Rate"), Result::InvalidValueType) && is(call(kLbSet, "Rate", 5), Result::InvalidValueType));
    LIBERAFX_CHECK(is(call(kLbSend, "Go"), Result::Ok) && is(call(kLbSend, "Go", 1), Result::InvalidValueType) && is(call(kLbSend, "Hit", 3), Result::Ok) &&
        is(call(kLbSend, "Hit"), Result::InvalidValueType));
    const double endless[]{std::numeric_limits<double>::infinity()};
    auto made = call(kLbSet, "Rate", 1);
    made.values = endless;
    LIBERAFX_CHECK(is(made, Result::NonFinite));
    made = call(kLbSend, "Hit", 3);
    made.space = SpatialValueKind::Rotation;
    LIBERAFX_CHECK(is(made, Result::InvalidArgument)); // a turn has four numbers
    // Without a package every name is taken, and no value that no property has.
    LIBERAFX_CHECK(checkGameCall({}, call(kLbSet, "anything", 3)) == Result::Ok && checkGameCall({}, call(kLbSet, "anything", 5)) == Result::InvalidValueType &&
        checkGameCall({}, call(kLbSet, "", 1)) == Result::NodeNotFound && checkGameCall({}, call(kLbSet, "anything")) == Result::InvalidValueType);
}

void sentences()
{
    const auto known = effect();
    const auto says = [&](const GameCall& made, Result why, const char* wanted) { return gameCallProblem(known, made, why) == wanted; };
    LIBERAFX_CHECK(says(call(kLbSet, "rate", 1), Result::NodeNotFound, "Set Property: The effect has no Input Property 'rate'. Did you mean 'Rate'? It has: Rate, Lit, Tint."));
    LIBERAFX_CHECK(says(call(kLbSend, "go"), Result::NodeNotFound, "Send Signal: The effect has no Input Signal 'go'. Did you mean 'Go'? It has: Go, Hit."));
    LIBERAFX_CHECK(says(call(kLbSet, "", 1), Result::NodeNotFound, "Set Property: An Input Property needs a name."));
    LIBERAFX_CHECK(says(call(kLbSet, "Rate", 3), Result::InvalidValueType, "Set Property: The Input Property 'Rate' takes a Float, and the value is a Vector3."));
    LIBERAFX_CHECK(says(call(kLbSet, "Lit", 5), Result::InvalidValueType, "Set Property: The Input Property 'Lit' takes a Bool, and the value is 5 numbers."));
    LIBERAFX_CHECK(says(call(kLbSet, "Tint", 16), Result::InvalidValueType, "Set Property: The Input Property 'Tint' takes a Color, and the value is a Matrix."));
    LIBERAFX_CHECK(says(call(kLbSend, "Hit"), Result::InvalidValueType, "Send Signal: The Input Signal 'Hit' takes a Vector3, and there is no value."));
    LIBERAFX_CHECK(says(call(kLbSend, "Go", 1), Result::InvalidValueType, "Send Signal: The Input Signal 'Go' takes no value, and the value is a Float."));
    LIBERAFX_CHECK(says(call(kLbSet, "Rate", 1), Result::NonFinite, "Set Property: The value for the Input Property 'Rate' is not a finite number."));
    LIBERAFX_CHECK(says(call(kLbSend, "Hit", 3), Result::InvalidArgument, "Send Signal: The Input Signal 'Hit' cannot take this value: the value is a Vector3."));
    LIBERAFX_CHECK(says(call(kLbClear, "Tnt"), Result::NodeNotFound, "Clear Property: The effect has no Input Property 'Tnt'. Did you mean 'Tint'? It has: Rate, Lit, Tint."));
    LIBERAFX_CHECK(says(call(kLbSet, "Velocity", 1), Result::NodeNotFound, "Set Property: The effect has no Input Property 'Velocity'. It has: Rate, Lit, Tint."));
    auto byNumber = call(kLbSet, "rate", 1);
    byNumber.text = {};
    byNumber.name = NameId::of(7);
    LIBERAFX_CHECK(says(byNumber, Result::NodeNotFound, "Set Property: The effect has no Input Property number 7. It has: Rate, Lit, Tint."));
    LIBERAFX_CHECK(gameCallProblem({}, call(kLbSend, "go"), Result::NodeNotFound) == "Send Signal: The effect has no Input Signal 'go'. It has: none.");
}

void oncePerPlay()
{
    LIBERAFX_CHECK(isGameCallMistake(Result::NodeNotFound) && isGameCallMistake(Result::InvalidValueType) && isGameCallMistake(Result::NonFinite) &&
        !isGameCallMistake(Result::NotReady) && !isGameCallMistake(Result::QueueRejected) && !isGameCallMistake(Result::Busy) && !isGameCallMistake(Result::Ok));
    auto stage = std::shared_ptr<Stage>{};
    LIBERAFX_CHECK(Stage::create({}, stage) == Result::Ok);
    auto player = Player(stage, 1);
    const auto first = [&](GameCallKind kind, const char* name, Result why = Result::NodeNotFound) { return player.firstMistake(kind, name, why); };
    LIBERAFX_CHECK(first(kLbSet, "Hit") && !first(kLbSet, "Hit") && first(kLbSet, "go") && !first(kLbSet, "go"));
    // Another mistake with the same name, and another call with it.
    LIBERAFX_CHECK(first(kLbSet, "Hit", Result::InvalidValueType) && first(kLbSend, "Hit", Result::InvalidValueType) && !first(kLbSend, "Hit", Result::InvalidValueType));
    auto needs = false;
    LIBERAFX_CHECK(player.play(needs) == Result::Ok && needs && first(kLbSet, "Hit") && !first(kLbSet, "Hit"));
    LIBERAFX_CHECK(player.lastResult() == Result::Ok && player.state() == PlayState::Loading); // the play goes on
    LIBERAFX_CHECK(player.fail(Result::NotReady, nullptr) == Result::NotReady && player.lastMessage() == "The effect has no package, or an empty one.");
}
} // namespace

int main()
{
    results();
    sentences();
    oncePerPlay();
    std::puts("game calls: ok");
    return 0;
}
