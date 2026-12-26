#include "LbWorldFieldInternal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

// External shapes (W7a, world-layers.md §8; #100, docs/design/actor-field.md): the shapes the engines register
// (Libera Field Source), collected by Collect External Shapes. The shader module WorldField.lsl evaluates the same
// distance, push and channels in float, so CPU and GPU particles read the same values.
namespace liberafx::world_field
{
double signedDistance(const External &shape, const double p[3], double normal[3], double nearest[3], double centre) noexcept
{
    const double d[3] = {p[0] - shape.center[0], p[1] - shape.center[1], p[2] - shape.center[2]};
    auto local = [&](int axis) { return d[0] * shape.axes[axis][0] + d[1] * shape.axes[axis][1] + d[2] * shape.axes[axis][2]; };
    auto fromLocal = [&](const double l[3], double out[3], bool point) {
        for (auto k = 0; k < 3; ++k)
            out[k] = (point ? shape.center[k] : 0.0) + l[0] * shape.axes[0][k] + l[1] * shape.axes[1][k] + l[2] * shape.axes[2][k];
    };
    if (shape.type == ExternalType::Box)
    {
        const double l[3] = {local(0), local(1), local(2)};
        double q[3], gap[3];
        for (auto axis = 0; axis < 3; ++axis)
        {
            q[axis] = std::clamp(l[axis], -shape.extent[axis], shape.extent[axis]);
            gap[axis] = l[axis] - q[axis];
        }
        const auto outside = std::sqrt(gap[0] * gap[0] + gap[1] * gap[1] + gap[2] * gap[2]);
        if (outside > 0)
        {
            const double n[3] = {gap[0] / outside, gap[1] / outside, gap[2] / outside};
            fromLocal(n, normal, false);
            fromLocal(q, nearest, true);
            return outside;
        }
        // Inside: the nearest face.
        auto best = 0;
        for (auto axis = 1; axis < 3; ++axis)
            if (shape.extent[axis] - std::abs(l[axis]) < shape.extent[best] - std::abs(l[best])) best = axis;
        double n[3] = {0, 0, 0}, s[3] = {l[0], l[1], l[2]};
        n[best] = l[best] < 0 ? -1.0 : 1.0;
        s[best] = n[best] * shape.extent[best];
        fromLocal(n, normal, false);
        fromLocal(s, nearest, true);
        return -(shape.extent[best] - std::abs(l[best]));
    }
    double core[3] = {shape.center[0], shape.center[1], shape.center[2]};
    if (shape.type == ExternalType::Capsule)
    {
        const auto t = std::clamp(local(2), -shape.extent[2], shape.extent[2]);
        for (auto k = 0; k < 3; ++k) core[k] += shape.axes[2][k] * t;
    }
    const double r[3] = {p[0] - core[0], p[1] - core[1], p[2] - core[2]};
    const auto length = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    for (auto k = 0; k < 3; ++k) normal[k] = length > centre ? r[k] / length : shape.axes[2][k];
    for (auto k = 0; k < 3; ++k) nearest[k] = core[k] + normal[k] * shape.extent[0];
    return length - shape.extent[0];
}

namespace detail
{
void bindExternals(const Definition &definition, const std::vector<External> &externals, EffectId instance,
                   Binding &binding)
{
    binding.forceMode = definition.forceMode;
    for (const auto &shape : externals)
    {
        if (!queryMatches(definition.mode, definition.queryTags, *shape.tags)) continue;
        // #100: a source can leave out effect instances (Ignored effects).
        if (shape.ignored && std::find(shape.ignored->begin(), shape.ignored->end(), instance.host) != shape.ignored->end()) continue;
        if (binding.externals.size() >= definition.maxSources)
        {
            binding.truncated = true;
            break;
        }
        binding.externals.push_back(shape);
    }
}

void packExternals(const Binding &binding, std::vector<std::uint32_t> &out, std::size_t base)
{
    const auto bits = [](double value) {
        const auto f = static_cast<float>(value);
        std::uint32_t u;
        std::memcpy(&u, &f, sizeof u);
        return u;
    };
    out[base + 4] = static_cast<std::uint32_t>(binding.externals.size());
    out[base + 5] = static_cast<std::uint32_t>(out.size());
    out[base + 21] = static_cast<std::uint32_t>(binding.forceMode);
    out.reserve(out.size() + binding.externals.size() * kLbPackShapeWords);
    for (const auto &e : binding.externals)
    {
        const double words[kLbPackShapeWords] = {e.center[0], e.center[1], e.center[2], double(static_cast<int>(e.type)),
            e.axes[0][0], e.axes[0][1], e.axes[0][2], e.extent[0],
            e.axes[1][0], e.axes[1][1], e.axes[1][2], e.extent[1],
            e.axes[2][0], e.axes[2][1], e.axes[2][2], e.extent[2],
            e.velocity[0], e.velocity[1], e.velocity[2], e.strength,
            e.channels[0], e.channels[1], e.channels[2], e.channels[3]};
        for (const auto word : words) out.push_back(bits(word));
    }
}

// Signed distance to the nearest surface (negative inside), Inside = within a shape, Direction = its outward
// normal. Force: Out pushes along the normal, Around (Vortex) along axis x normal; both strength (node x shape)
// x weight. The nearest shape also gives Velocity and Channels.
void sampleExternals(const Binding &binding, const double p[3], Sample &result, double worldDirection[3], double worldForce[3],
                     double worldNearest[3], double worldVelocity[3], double centre) noexcept
{
    auto combiner = Combiner{binding.combine};
    auto best = std::numeric_limits<double>::infinity();
    const auto around = binding.forceMode == ForceMode::Vortex;
    for (const auto &shape : binding.externals)
    {
        double normal[3], nearest[3];
        const auto distance = signedDistance(shape, p, normal, nearest, centre);
        if (!(distance < binding.radius)) continue;
        const auto weight = distance <= 0 ? 1.0 : 1.0 - distance / binding.radius;
        const auto strength = binding.strength * shape.strength;
        double push[3] = {normal[0], normal[1], normal[2]};
        if (around)
        {
            const auto &a = shape.axes[2];
            push[0] = a[1] * normal[2] - a[2] * normal[1];
            push[1] = a[2] * normal[0] - a[0] * normal[2];
            push[2] = a[0] * normal[1] - a[1] * normal[0];
            const auto length = std::sqrt(push[0] * push[0] + push[1] * push[1] + push[2] * push[2]);
            for (auto &value : push) value = length > 1e-6 ? value / length : 0.0;
        }
        double force[3];
        for (auto k = 0; k < 3; ++k) force[k] = push[k] * strength * weight;
        result.count += 1;
        if (distance < best)
        {
            best = distance;
            for (auto k = 0; k < 3; ++k)
            {
                worldNearest[k] = nearest[k];
                worldDirection[k] = normal[k];
                worldVelocity[k] = shape.velocity[k];
            }
            for (auto k = 0; k < 4; ++k) result.channels[k] = shape.channels[static_cast<std::size_t>(k)];
        }
        combiner.add(weight, std::abs(strength), force, result, worldForce);
    }
    if (result.count > 0)
    {
        result.distance = best;
        result.inside = best <= 0 ? 1 : 0;
    }
}
} // namespace detail
} // namespace liberafx::world_field
