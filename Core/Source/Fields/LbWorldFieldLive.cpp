// The numbers of a Field that nodes of its effect give (docs/design/field-inputs.md): what each may be, what a change of it during
// play means, and when a Primitive Field begins.
#include "LbWorldField.h"
#include "../Math/LbDeterministicMath.h"

#include <algorithm>
#include <cmath>

namespace liberafx::world_field
{
namespace world_field_live_detail
{
struct Range final
{
    double low, high;
};

Range rangeOf(Number number) noexcept
{
    constexpr auto kLbFar = 1e6, kLbAny = 3.0e38;
    switch (number)
    {
    case Number::Strength: case Number::Offset: case Number::Direction: return {-kLbAny, kLbAny};
    case Number::Growth: case Number::Flow: case Number::Swirl: case Number::Hover: case Number::Speed: case Number::End:
    case Number::ShapeCenter: case Number::ShapeRotation: return {-kLbFar, kLbFar};
    case Number::Frequency: return {1e-6, 1e3};
    case Number::Octaves: return {1, 8};
    case Number::Seed: return {0, 4294967295.0};
    case Number::Falloff: return {1e-3, 64};
    case Number::Diffusion: case Number::Blend: return {0, 1};
    case Number::FullDensity: return {1e-6, kLbFar};
    case Number::Seconds: return {1e-3, kLbMaxCarrySeconds};
    default: return {0, kLbFar};
    }
}

// A pattern that moves on: how far it is when its speed changes, and from when the new speed counts.
void goOn(double &moved, double &from, double speed, double clock) noexcept
{
    moved += speed * (clock - from);
    from = clock;
}

// X, then Y, then Z about the fixed axes, as WorldFieldTable.Quaternion of the converter.
std::array<double, 4> turned(const double degrees[3]) noexcept
{
    double s[3], c[3];
    for (auto axis = 0; axis < 3; ++axis)
    {
        math::deterministic::sinCosDegrees(degrees[axis] * 0.5, s[axis], c[axis]);
    }
    return {c[2] * c[1] * s[0] - s[2] * s[1] * c[0], c[2] * s[1] * c[0] + s[2] * c[1] * s[0],
            s[2] * c[1] * c[0] - c[2] * s[1] * s[0], c[2] * c[1] * c[0] + s[2] * s[1] * s[0]};
}
} // namespace world_field_live_detail
using namespace world_field_live_detail;

std::uint8_t numberWidth(Number number) noexcept
{
    switch (number)
    {
    case Number::Offset: case Number::Extent: case Number::Direction: case Number::End: case Number::ShapeCenter:
    case Number::ShapeRotation: case Number::ShapeSize: return 3;
    default: return 1;
    }
}

bool numberFits(const Definition &definition, Number number, std::uint8_t index) noexcept
{
    const auto kind = definition.kind;
    const auto any = [&](auto... kinds) { return ((kind == kinds) || ...); };
    if (number >= Number::ShapeSmooth && number <= Number::ShapeSize)
        return kind == Kind::Sdf && definition.sdfSource == SdfSource::Shapes && index < definition.sdfShapes.size();
    if (number == Number::Seconds || number == Number::Blend)
        return kind == Kind::Composite && index < definition.steps.size() &&
            (definition.steps[index].op == CompositeOp::Carry) == (number == Number::Seconds);
    if (index != 0) return false;
    const auto lines = kind == Kind::CollectParticles && definition.selfOnly;
    const auto played = kind == Kind::Simulation && definition.solver == Solver::Baked;
    switch (number)
    {
    case Number::Radius: return any(Kind::CollectParticles, Kind::PublishAttractor, Kind::CollectExternal, Kind::Procedural, Kind::Sdf);
    case Number::Strength: return lines || any(Kind::PublishAttractor, Kind::CollectExternal, Kind::CollectFluids, Kind::Procedural, Kind::Simulation, Kind::Sdf, Kind::Gather);
    case Number::Offset: return any(Kind::CollectParticles, Kind::PublishAttractor, Kind::Procedural, Kind::Simulation, Kind::Sdf);
    case Number::Direction: return any(Kind::PublishAttractor, Kind::Sdf);
    case Number::Linger: return kind == Kind::PublishAttractor && !definition.local;
    case Number::Extent: case Number::Shell: case Number::Growth: case Number::Delay: case Number::Duration: return kind == Kind::PublishAttractor;
    case Number::Forget: return kind == Kind::CollectParticles && definition.memory;
    case Number::Flow: case Number::Swirl: return lines && !definition.lineVelocity;
    case Number::Hover: return kind == Kind::Sdf;
    case Number::Frequency: case Number::Octaves: case Number::Speed: case Number::Seed: case Number::End: case Number::Falloff:
        return kind == Kind::Procedural;
    case Number::Decay: case Number::Diffusion: return kind == Kind::Simulation && !played;
    case Number::FullDensity: return kind == Kind::Gather;
    default: return false;
    }
}

bool allowNumber(Number number, double *value) noexcept
{
    const auto range = rangeOf(number);
    const auto whole = number == Number::Octaves || number == Number::Seed;
    auto right = true;
    for (auto lane = std::uint8_t{}; lane < numberWidth(number); ++lane)
    {
        const auto given = value[lane];
        auto used = std::clamp(std::isfinite(given) ? given : 0.0, range.low, range.high);
        if (whole) used = std::floor(used + 0.5);
        right = right && std::isfinite(given) && given >= range.low && given <= range.high;
        value[lane] = used;
    }
    return right;
}

bool startAgain(Definition &definition, double age) noexcept
{
    if (!(age < definition.play.age)) return false;
    definition.play = {};
    definition.waiting = !definition.live.empty();
    return true;
}

void setNumber(Definition &definition, Number number, std::uint8_t index, const double *value, double age, double clock) noexcept
{
    auto &play = definition.play;
    const auto vector = [&](std::array<double, 3> &out) { std::copy_n(value, 3, out.data()); };
    switch (number)
    {
    case Number::Radius: definition.radius = *value; break;
    case Number::Strength: definition.strength = *value; break;
    case Number::Offset: vector(definition.offset); break;
    case Number::Extent: vector(definition.extent); break;
    case Number::Shell: definition.shell = *value; break;
    case Number::Growth:
        // Its metres add up; until the Field begins there are none.
        if (!definition.waiting && play.begun && *value != definition.growth) goOn(play.grown, play.grownFrom, definition.growth, age - play.begin);
        definition.growth = *value;
        break;
    case Number::Delay: definition.delay = *value; break;
    case Number::Direction: vector(definition.direction); break;
    case Number::Duration: definition.duration = *value; break;
    case Number::Linger: definition.linger = *value; break;
    case Number::Forget: definition.forget = *value; break;
    case Number::Flow: definition.flow = *value; break;
    case Number::Swirl: definition.swirl = *value; break;
    case Number::Hover: definition.hover = *value; break;
    case Number::Frequency: definition.frequency = *value; break;
    case Number::Octaves: definition.octaves = static_cast<std::uint32_t>(*value); break;
    case Number::Speed:
        if (!definition.waiting && *value != definition.speed)
        {
            goOn(play.moved, play.movedFrom, definition.speed, clock);
            play.changed = true;
        }
        definition.speed = *value;
        break;
    case Number::Seed: definition.seed = static_cast<std::uint32_t>(*value); break;
    case Number::End: vector(definition.end); break;
    case Number::Falloff: definition.falloff = *value; break;
    case Number::Decay: definition.decay = *value; break;
    case Number::Diffusion: definition.diffusion = *value; break;
    case Number::FullDensity: definition.fullDensity = *value; break;
    case Number::Seconds:
        if (!definition.waiting && *value != definition.steps[index].blend)
        {
            goOn(play.moved, play.movedFrom, 1 / definition.steps[index].blend, clock);
            play.changed = true;
        }
        definition.steps[index].blend = *value;
        break;
    case Number::Blend: definition.steps[index].blend = *value; break;
    case Number::ShapeSmooth: definition.sdfShapes[index].smooth = *value; break;
    case Number::ShapeCenter: vector(definition.sdfShapes[index].center); break;
    case Number::ShapeRotation:
        definition.sdfShapes[index].rotation = turned(value);
        break;
    case Number::ShapeSize: vector(definition.sdfShapes[index].size); break;
    }
}

void takeNumbers(Definition &reader, const Definition &owner)
{
    reader.radius = owner.radius;
    reader.strength = owner.strength;
    reader.offset = owner.offset;
    reader.extent = owner.extent;
    reader.shell = owner.shell;
    reader.growth = owner.growth;
    reader.delay = owner.delay;
    reader.direction = owner.direction;
    reader.duration = owner.duration;
    reader.linger = owner.linger;
    reader.forget = owner.forget;
    reader.flow = owner.flow;
    reader.swirl = owner.swirl;
    reader.hover = owner.hover;
    reader.frequency = owner.frequency;
    reader.octaves = owner.octaves;
    reader.speed = owner.speed;
    reader.seed = owner.seed;
    reader.end = owner.end;
    reader.falloff = owner.falloff;
    reader.decay = owner.decay;
    reader.diffusion = owner.diffusion;
    reader.fullDensity = owner.fullDensity;
    reader.steps = owner.steps;
    reader.sdfShapes = owner.sdfShapes;
    reader.play = owner.play;
    reader.waiting = owner.waiting;
}

void passTime(Definition &definition, double age) noexcept
{
    (void)startAgain(definition, age);
    auto &play = definition.play;
    if (!play.begun && age >= definition.delay)
    {
        play.begun = true;
        play.begin = std::max(definition.delay, play.age); // a Delay that got shorter does not begin in the past
    }
    play.age = age;
    if (play.begun && definition.timeShape != TimeShape::Always && age - play.begin >= definition.duration) play.over = true;
}

double timeScale(const Definition &definition, double time) noexcept
{
    const auto &play = definition.play;
    time -= play.begun ? play.begin : definition.delay;
    if (time < 0 || play.over) return 0.0;
    switch (definition.timeShape)
    {
    case TimeShape::Burst: return time < definition.duration ? 1.0 : 0.0;
    case TimeShape::Fade: return time < definition.duration && definition.duration > 0 ? 1.0 - time / definition.duration : 0.0;
    default: return 1.0;
    }
}

double reachAt(const Definition &definition, double time) noexcept
{
    const auto &play = definition.play;
    const auto age = std::max(0.0, time - (play.begun ? play.begin : definition.delay));
    return std::max(0.0, definition.radius + play.grown + definition.growth * (age - play.grownFrom));
}
} // namespace liberafx::world_field
