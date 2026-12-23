#include "LbRibbonTopologyCustom.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <limits>
#include <set>
#include <unordered_map>
#include <utility>

namespace liberafx::ribbon_custom {
namespace ribbon_topology_custom_detail {

constexpr std::uint32_t Magic = 0x5054464c; // "LFTP" little-endian
constexpr std::uint16_t Version = 1;
constexpr std::size_t MaximumSlots = 32;
constexpr std::size_t SlotBytes = 16;

// Host-computed inputs, in the order of the Render Graph's custom slots.
enum class SlotKind : std::uint8_t { Index = 0, Count = 1, NearestPoint = 2, NearestDistance = 3, BirthOffset = 4, Size = 5 };
// Nearest Point: which points it may pick, by birth order.
enum class Direction : std::uint8_t { Any = 0, Older = 1, Younger = 2 };

struct Slot final {
    SlotKind kind = SlotKind::Index;
    Direction direction = Direction::Any;
    double parameter = 0; // Nearest Point: radius; Birth Offset: the offset
};

template <typename T>
auto read(const std::uint8_t*& cursor, const std::uint8_t* end, T& value) -> bool
{
    if (static_cast<std::size_t>(end - cursor) < sizeof(T)) return false;
    std::memcpy(&value, cursor, sizeof(T));
    cursor += sizeof(T);
    return true;
}

} // namespace ribbon_topology_custom_detail
using namespace ribbon_topology_custom_detail;

struct Rule final {
    bool wrap = false;
    std::vector<Slot> slots;
    std::shared_ptr<const RenderGraphProgram> program;
    std::unique_ptr<RenderGraphEvaluator> evaluator;
    std::uint32_t linkOffset = 0, widthOffset = 0, colorOffset = 0;
    std::vector<RenderParticle> particles;
    std::vector<double> custom, outputs;
};

auto load(const void* bytes, std::size_t size) -> std::shared_ptr<Rule>
{
    if (!bytes) return nullptr;
    const auto* cursor = static_cast<const std::uint8_t*>(bytes);
    const auto* end = cursor + size;
    std::uint32_t magic = 0, programSize = 0;
    std::uint16_t version = 0;
    std::uint8_t wrap = 0, slotCount = 0;
    if (!read(cursor, end, magic) || magic != Magic || !read(cursor, end, version) || version != Version ||
        !read(cursor, end, wrap) || wrap > 1 || !read(cursor, end, slotCount) || slotCount > MaximumSlots ||
        static_cast<std::size_t>(end - cursor) < slotCount * SlotBytes)
        return nullptr;
    auto rule = std::make_shared<Rule>();
    rule->wrap = wrap != 0;
    for (auto index = 0u; index < slotCount; ++index)
    {
        std::uint8_t kind = 0, direction = 0;
        std::uint16_t reserved16 = 0;
        std::uint32_t reserved32 = 0;
        double parameter = 0;
        if (!read(cursor, end, kind) || !read(cursor, end, direction) || !read(cursor, end, reserved16) ||
            !read(cursor, end, reserved32) || !read(cursor, end, parameter) ||
            kind > static_cast<std::uint8_t>(SlotKind::Size) || direction > static_cast<std::uint8_t>(Direction::Younger) ||
            reserved16 != 0 || reserved32 != 0 || !std::isfinite(parameter))
            return nullptr;
        const auto slotKind = static_cast<SlotKind>(kind);
        const auto nearest = slotKind == SlotKind::NearestPoint || slotKind == SlotKind::NearestDistance;
        if (nearest ? !(parameter > 0) || parameter > 1e15
                    : direction != 0 || (slotKind == SlotKind::BirthOffset ? std::abs(parameter) > 65536 ||
                        std::floor(parameter) != parameter : parameter != 0))
            return nullptr;
        rule->slots.push_back({slotKind, static_cast<Direction>(direction), parameter});
    }
    if (!read(cursor, end, programSize) || static_cast<std::size_t>(end - cursor) != programSize) return nullptr;
    if (RenderGraphProgram::load(cursor, programSize, rule->program) != Result::Ok) return nullptr;
    const auto& program = *rule->program;
    if (program.customSlotCount() > rule->slots.size() || program.readsView()) return nullptr;
    const auto slot = [&program](const char* id, std::uint8_t width, std::uint32_t& offset) {
        const auto index = program.find(id);
        if (index < 0 || program.output(static_cast<std::size_t>(index))->width != width) return false;
        offset = program.output(static_cast<std::size_t>(index))->offset;
        return true;
    };
    if (!slot("linkTo", 1, rule->linkOffset) || !slot("width", 1, rule->widthOffset) || !slot("color", 4, rule->colorOffset))
        return nullptr;
    if (RenderGraphEvaluator::create(rule->program, rule->evaluator) != Result::Ok) return nullptr;
    // Points are in effect space already: the draw matrix is the identity and sizes are not scaled.
    const double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (rule->evaluator->setContext(identity, 1) != Result::Ok || rule->evaluator->setView(identity, kLbDefaultRenderProjection) != Result::Ok)
        return nullptr;
    return rule;
}

namespace ribbon_topology_custom_detail {

// The nearest other point within radius allowed by direction (ties: the lower index), or -1.
// A uniform grid with radius-sized cells keeps the search local.
void nearest(const std::vector<LiberaCpuParticleSnapshot>& points, double radius, Direction direction,
    std::vector<std::pair<double, double>>& out)
{
    const auto n = points.size();
    out.assign(n, {-1.0, 0.0});
    const auto cell = [radius](double value) { return static_cast<std::int64_t>(std::floor(value / radius)); };
    struct Key final {
        std::int64_t x, y, z;
        bool operator==(const Key& other) const { return x == other.x && y == other.y && z == other.z; }
    };
    struct Hash final {
        std::size_t operator()(const Key& key) const
        {
            return static_cast<std::size_t>(key.x * 73856093LL ^ key.y * 19349663LL ^ key.z * 83492791LL);
        }
    };
    std::unordered_map<Key, std::vector<std::uint32_t>, Hash> grid;
    grid.reserve(n);
    for (auto index = 0u; index < n; ++index)
        grid[{cell(points[index].position[0]), cell(points[index].position[1]), cell(points[index].position[2])}].push_back(index);
    for (auto index = 0u; index < n; ++index)
    {
        const auto& p = points[index];
        const Key center{cell(p.position[0]), cell(p.position[1]), cell(p.position[2])};
        auto best = -1.0, bestDistance = std::numeric_limits<double>::infinity();
        for (auto dx = -1; dx <= 1; ++dx)
            for (auto dy = -1; dy <= 1; ++dy)
                for (auto dz = -1; dz <= 1; ++dz)
                {
                    const auto found = grid.find({center.x + dx, center.y + dy, center.z + dz});
                    if (found == grid.end()) continue;
                    for (const auto other : found->second)
                    {
                        if (other == index || (direction == Direction::Older && other > index) ||
                            (direction == Direction::Younger && other < index))
                            continue;
                        const auto x = points[other].position[0] - p.position[0];
                        const auto y = points[other].position[1] - p.position[1];
                        const auto z = points[other].position[2] - p.position[2];
                        const auto d = std::sqrt(x * x + y * y + z * z);
                        if (d > radius || d > bestDistance || (d == bestDistance && other > best)) continue;
                        best = other;
                        bestDistance = d;
                    }
                }
        if (best >= 0) out[index] = {best, bestDistance};
    }
}

auto finiteFloat(double value) -> bool { return std::isfinite(value) && std::abs(value) <= FLT_MAX; }

} // namespace ribbon_topology_custom_detail
using namespace ribbon_topology_custom_detail;

auto build(Rule& rule, const std::vector<LiberaCpuParticleSnapshot>& ordered, double time, std::vector<Segment>& out) -> bool
{
    out.clear();
    const auto n = ordered.size();
    if (n == 0) return true;
    const auto slots = rule.slots.size();
    rule.particles.resize(n);
    rule.custom.assign(n * slots, 0.0);
    for (auto index = std::size_t{}; index < n; ++index)
    {
        auto& target = rule.particles[index];
        const auto& source = ordered[index];
        target = {};
        std::copy_n(source.position, 3, target.position);
        std::copy_n(source.color, 4, target.color);
        std::copy_n(source.size, 2, target.size);
        target.id = source.id;
    }
    // Nearest Point searches are shared by the slots that ask for the same radius and direction.
    std::vector<std::pair<double, double>> found;
    for (auto slot = std::size_t{}; slot < slots; ++slot)
    {
        const auto& s = rule.slots[slot];
        const auto nearestSlot = s.kind == SlotKind::NearestPoint || s.kind == SlotKind::NearestDistance;
        if (nearestSlot) nearest(ordered, s.parameter, s.direction, found);
        for (auto index = std::size_t{}; index < n; ++index)
        {
            auto value = 0.0;
            switch (s.kind)
            {
            case SlotKind::Index: value = static_cast<double>(index); break;
            case SlotKind::Count: value = static_cast<double>(n); break;
            case SlotKind::Size: value = ordered[index].size[0]; break;
            case SlotKind::NearestPoint: value = found[index].first; break;
            case SlotKind::NearestDistance: value = found[index].second; break;
            case SlotKind::BirthOffset:
            {
                const auto target = static_cast<double>(index) + s.parameter;
                value = target >= 0 && target < static_cast<double>(n) ? target : -1.0;
                break;
            }
            }
            rule.custom[index * slots + slot] = value;
        }
    }
    if (rule.program->readsTime() && rule.evaluator->setTime(time) != Result::Ok) return false;
    const auto stride = rule.program->stride();
    rule.outputs.assign(n * stride, 0.0);
    if (rule.evaluator->evaluate(rule.particles.data(), n, slots ? rule.custom.data() : nullptr, slots,
            rule.outputs.data()) != Result::Ok)
        return false;
    const auto at = [&](std::size_t index) {
        const auto* values = rule.outputs.data() + index * stride;
        const auto& p = ordered[index];
        const auto width = p.size[0] * values[rule.widthOffset];
        const auto* color = values + rule.colorOffset;
        LiberaRibbonPoint point{static_cast<float>(p.position[0]), static_cast<float>(p.position[1]),
            static_cast<float>(p.position[2]), 0, 1, 1, 1, 1};
        if (finiteFloat(width) && width >= 0) point.width = static_cast<float>(width);
        if (finiteFloat(color[0]) && finiteFloat(color[1]) && finiteFloat(color[2]) && finiteFloat(color[3]))
        {
            point.r = static_cast<float>(color[0]); point.g = static_cast<float>(color[1]);
            point.b = static_cast<float>(color[2]); point.a = static_cast<float>(color[3]);
        }
        return point;
    };
    // One segment per distinct pair: i → j and j → i draw once.
    std::set<std::pair<std::size_t, std::size_t>> seen;
    for (auto index = std::size_t{}; index < n; ++index)
    {
        const auto link = rule.outputs[index * stride + rule.linkOffset];
        if (!std::isfinite(link) || std::abs(link) > 1e15) continue;
        auto target = static_cast<long long>(std::llround(link));
        const auto count = static_cast<long long>(n);
        if (rule.wrap) target = ((target % count) + count) % count;
        else if (target < 0 || target >= count) continue;
        const auto other = static_cast<std::size_t>(target);
        if (other == index || !seen.insert({std::min(index, other), std::max(index, other)}).second) continue;
        out.push_back({at(index), at(other), ordered[index].id, ordered[other].id});
    }
    return true;
}

}
