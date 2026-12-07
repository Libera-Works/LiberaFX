#include "LbWorldField.h"
#include "liberafx/math/LbMatrixMath.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>

namespace liberafx::world_field
{
bool tagMatches(const std::string &tag, const std::string &query) noexcept
{
    if (tag.size() == query.size()) return tag == query;
    return tag.size() > query.size() && tag[query.size()] == '.' && tag.compare(0, query.size(), query) == 0;
}

bool queryMatches(QueryMode mode, const std::vector<std::string> &query, const std::vector<std::string> &tags) noexcept
{
    auto has = [&](const std::string &q) {
        return std::any_of(tags.begin(), tags.end(), [&](const std::string &tag) { return tagMatches(tag, q); });
    };
    switch (mode)
    {
    case QueryMode::Any: return std::any_of(query.begin(), query.end(), has);
    case QueryMode::All: return std::all_of(query.begin(), query.end(), has);
    default: return std::none_of(query.begin(), query.end(), has);
    }
}

void transformPoint(const Matrix &m, const double in[3], double out[3]) noexcept
{
    for (auto row = 0; row < 3; ++row)
        out[row] = m[row * 4] * in[0] + m[row * 4 + 1] * in[1] + m[row * 4 + 2] * in[2] + m[row * 4 + 3];
}

void transformVector(const Matrix &m, const double in[3], double out[3]) noexcept
{
    for (auto row = 0; row < 3; ++row)
        out[row] = m[row * 4] * in[0] + m[row * 4 + 1] * in[1] + m[row * 4 + 2] * in[2];
}

bool invert(const Matrix &matrix, Matrix &inverse) noexcept
{
    auto result = math::LbMatrix{};
    if (!math::invertMatrix(matrix, result)) return false;
    inverse = result;
    return true;
}

void Frame::clear() noexcept
{
    sources_.clear();
    attractors_.clear();
    consumers_.clear();
}

void Frame::addSource(std::uintptr_t instance, std::uintptr_t system, const std::vector<std::string> &tags,
                      std::vector<double> &&worldPoints, std::vector<std::uint64_t> &&ids, bool *collected)
{
    sources_.push_back({instance, system, &tags, std::move(worldPoints), std::move(ids), collected});
}

void Memory::clear() noexcept
{
    entries.clear();
    nextOrder = 1;
    time = 0;
    started = false;
    capturedPoints.clear();
    capturedAt.clear();
    capturedOrder.clear();
}

void Frame::addAttractor(std::uintptr_t instance, const Definition &definition, const Matrix &world)
{
    auto attractor = Attractor{instance, &definition.publishTags, {}, definition.radius, definition.strength};
    transformPoint(world, definition.offset.data(), attractor.position.data());
    attractors_.push_back(attractor);
}

namespace
{
void normalize(double v[3]) noexcept
{
    const auto length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (length > 0)
        for (auto axis = 0; axis < 3; ++axis) v[axis] /= length;
}

std::int64_t cellOf(double value, double origin, double cell, std::int64_t limit) noexcept
{
    const auto index = static_cast<std::int64_t>(std::floor((value - origin) / cell));
    return std::clamp<std::int64_t>(index, 0, limit - 1);
}

// Uniform grid, cell >= radius (and at most 64 cells per axis), so a query
// sphere touches only the 3x3x3 cells around the query point.
void buildGrid(Binding &binding)
{
    const auto count = binding.points.size() / 3;
    binding.cellStart.clear();
    binding.cellItems.clear();
    binding.dims = {1, 1, 1};
    binding.cell = binding.radius;
    if (count == 0) return;
    double low[3] = {binding.points[0], binding.points[1], binding.points[2]}, high[3] = {low[0], low[1], low[2]};
    for (std::size_t i = 1; i < count; ++i)
        for (auto axis = 0; axis < 3; ++axis)
        {
            low[axis] = std::min(low[axis], binding.points[i * 3 + axis]);
            high[axis] = std::max(high[axis], binding.points[i * 3 + axis]);
        }
    for (auto axis = 0; axis < 3; ++axis) binding.cell = std::max(binding.cell, (high[axis] - low[axis]) / 64.0);
    for (auto axis = 0; axis < 3; ++axis)
    {
        binding.origin[axis] = low[axis];
        binding.dims[axis] = static_cast<std::int64_t>(std::floor((high[axis] - low[axis]) / binding.cell)) + 1;
    }
    const auto cells = static_cast<std::size_t>(binding.dims[0] * binding.dims[1] * binding.dims[2]);
    binding.cellStart.assign(cells + 1, 0);
    std::vector<std::uint32_t> cellOfPoint(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        std::int64_t c[3];
        for (auto axis = 0; axis < 3; ++axis)
            c[axis] = cellOf(binding.points[i * 3 + axis], binding.origin[axis], binding.cell, binding.dims[axis]);
        cellOfPoint[i] = static_cast<std::uint32_t>((c[2] * binding.dims[1] + c[1]) * binding.dims[0] + c[0]);
        ++binding.cellStart[cellOfPoint[i] + 1];
    }
    for (std::size_t c = 0; c < cells; ++c) binding.cellStart[c + 1] += binding.cellStart[c];
    binding.cellItems.resize(count);
    auto cursor = binding.cellStart;
    for (std::size_t i = 0; i < count; ++i) binding.cellItems[cursor[cellOfPoint[i]]++] = static_cast<std::uint32_t>(i);
}
// Ribbon shape: each source's points in id order; consecutive ids form one
// strip, so separate trails (and separate systems) never join.
void buildRibbon(Binding &binding, const std::vector<const SourceSet *> &sources, std::uint32_t maxPoints)
{
    auto strips = std::vector<std::uint32_t>{};
    auto order = std::vector<std::uint32_t>{};
    for (const auto *source : sources)
    {
        const auto count = source->ids.size();
        order.resize(count);
        for (std::size_t i = 0; i < count; ++i) order[i] = static_cast<std::uint32_t>(i);
        std::sort(order.begin(), order.end(), [&](auto a, auto b) { return source->ids[a] < source->ids[b]; });
        for (std::size_t k = 0; k < count; ++k)
        {
            if (binding.points.size() / 3 >= maxPoints)
            {
                binding.truncated = true;
                break;
            }
            const auto i = order[k];
            const auto joined = k > 0 && source->ids[i] == source->ids[order[k - 1]] + 1;
            if (joined) ++strips.back();
            else strips.push_back(1);
            binding.points.insert(binding.points.end(), source->points.begin() + i * 3, source->points.begin() + i * 3 + 3);
        }
        if (binding.truncated) break;
    }
    const auto built = binding.polyline.build(binding.points.data(), binding.points.size() / 3, strips.data(),
                                              strips.size(), binding.radius);
    if (built != Result::Ok) binding.polyline = {};
}

struct Present final
{
    std::uint64_t order = 0;
    double capturedAt = 0;
    const double *point = nullptr;
    MemoryKey key;
};

// Updates one Field's memory from the frame's sources and returns, per key of
// the particles inside it, the capture rank and time.
std::unordered_map<MemoryKey, std::pair<std::uint32_t, double>, MemoryKeyHash>
remember(Memory &memory, const Definition &definition, const std::vector<const SourceSet *> &sources, const Matrix &world,
         const Matrix &inverse, double time, bool &truncated)
{
    // Going back in time (seek, restart) forgets everything.
    if (memory.started && time < memory.time) memory.clear();
    memory.started = true;
    memory.time = time;
    double center[3];
    transformPoint(world, definition.offset.data(), center);
    memory.center = definition.offset;
    auto present = std::vector<Present>{};
    const auto radius2 = definition.radius * definition.radius;
    for (const auto *source : sources)
        for (std::size_t i = 0; i < source->ids.size(); ++i)
        {
            const auto *p = &source->points[i * 3];
            const double d[3] = {p[0] - center[0], p[1] - center[1], p[2] - center[2]};
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > radius2) continue;
            if (present.size() >= definition.maxSources)
            {
                truncated = true;
                break;
            }
            const auto key = MemoryKey{source->instance, source->system, source->ids[i]};
            auto [it, inserted] = memory.entries.try_emplace(key);
            auto &entry = it->second;
            if (inserted || time - entry.lastSeen > definition.forget)
            {
                entry.capturedAt = time;
                entry.order = memory.nextOrder++;
            }
            entry.lastSeen = time;
            present.push_back({entry.order, entry.capturedAt, p, key});
        }
    for (auto it = memory.entries.begin(); it != memory.entries.end();)
        it = time - it->second.lastSeen > definition.forget ? memory.entries.erase(it) : std::next(it);
    std::sort(present.begin(), present.end(), [](const Present &a, const Present &b) { return a.order < b.order; });
    memory.capturedPoints.resize(present.size() * 3);
    memory.capturedAt.resize(present.size());
    memory.capturedOrder.resize(present.size());
    auto ranks = std::unordered_map<MemoryKey, std::pair<std::uint32_t, double>, MemoryKeyHash>{};
    ranks.reserve(present.size());
    for (std::size_t rank = 0; rank < present.size(); ++rank)
    {
        transformPoint(inverse, present[rank].point, &memory.capturedPoints[rank * 3]);
        memory.capturedAt[rank] = present[rank].capturedAt;
        memory.capturedOrder[rank] = present[rank].order;
        ranks.emplace(present[rank].key, std::pair{static_cast<std::uint32_t>(rank), present[rank].capturedAt});
    }
    return ranks;
}
} // namespace

// Whether a Collect Libera Particles definition of `instance` takes `source`; marks the source collected.
static bool collects(const Definition &definition, const SourceSet &source, std::uintptr_t instance) noexcept
{
    if (definition.excludeSelf && source.instance == instance) return false;
    if (!queryMatches(definition.mode, definition.queryTags, *source.tags)) return false;
    if (source.collected) *source.collected = true;
    return true;
}

const View *Frame::bind(const void *consumer, std::uintptr_t instance, const std::vector<Definition> &definitions, const Matrix &world,
                        double time, std::vector<Memory> *memory)
{
    auto &state = consumers_[consumer];
    auto inverse = kIdentity;
    if (!invert(world, inverse)) inverse = kIdentity;
    state.bindings.assign(definitions.size(), Binding{});
    for (std::size_t index = 0; index < definitions.size(); ++index)
    {
        const auto &definition = definitions[index];
        auto &binding = state.bindings[index];
        binding.kind = definition.kind;
        binding.radius = definition.radius;
        binding.shape = definition.shape;
        binding.time = time;
        auto ranks = std::unordered_map<MemoryKey, std::pair<std::uint32_t, double>, MemoryKeyHash>{};
        const auto remembers = definition.kind == Kind::CollectParticles && definition.memory && memory && index < memory->size();
        if (remembers)
        {
            auto matched = std::vector<const SourceSet *>{};
            for (const auto &source : sources_)
                if (collects(definition, source, instance)) matched.push_back(&source);
            ranks = remember((*memory)[index], definition, matched, world, inverse, time, binding.truncated);
        }
        if (definition.kind == Kind::CollectParticles && definition.shape == Shape::Ribbon)
        {
            auto matched = std::vector<const SourceSet *>{};
            for (const auto &source : sources_)
                if (collects(definition, source, instance)) matched.push_back(&source);
            buildRibbon(binding, matched, definition.maxSources);
        }
        else if (definition.kind == Kind::CollectParticles)
        {
            for (const auto &source : sources_)
            {
                if (!collects(definition, source, instance)) continue;
                const auto room = static_cast<std::size_t>(definition.maxSources) * 3 - binding.points.size();
                const auto take = std::min(room, source.points.size());
                binding.points.insert(binding.points.end(), source.points.begin(), source.points.begin() + static_cast<std::ptrdiff_t>(take));
                if (remembers)
                    for (std::size_t i = 0; i < take / 3; ++i)
                    {
                        const auto found = ranks.find(MemoryKey{source.instance, source.system, source.ids[i]});
                        binding.captureRank.push_back(found == ranks.end() ? kNotCaptured : found->second.first);
                        binding.capturedAt.push_back(found == ranks.end() ? 0.0 : found->second.second);
                    }
                if (take < source.points.size())
                {
                    binding.truncated = true;
                    break;
                }
            }
            buildGrid(binding);
        }
        else if (definition.kind == Kind::CollectFields)
        {
            for (const auto &attractor : attractors_)
            {
                if (definition.excludeSelf && attractor.instance == instance) continue;
                if (!queryMatches(definition.mode, definition.queryTags, *attractor.tags)) continue;
                if (binding.attractors.size() >= definition.maxSources)
                {
                    binding.truncated = true;
                    break;
                }
                binding.attractors.push_back(attractor);
            }
        }
    }
    state.view.bindings = &state.bindings;
    state.view.world = world;
    state.view.inverse = inverse;
    return &state.view;
}

namespace
{
std::uint32_t bits(double value) noexcept
{
    const auto f = static_cast<float>(value);
    std::uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}
} // namespace

void pack(const View &view, std::vector<std::uint32_t> &out)
{
    out.clear();
    const auto count = view.bindings ? view.bindings->size() : 0;
    out.resize(kPackHeaderWords + kPackFieldWords * count);
    out[0] = kPackMagic;
    out[1] = static_cast<std::uint32_t>(count);
    for (auto i = 0; i < 12; ++i)
    {
        out[2 + i] = bits(view.world[i]);
        out[14 + i] = bits(view.inverse[i]);
    }
    auto append = [&](const auto &values) {
        const auto offset = static_cast<std::uint32_t>(out.size());
        for (const auto value : values)
        {
            if constexpr (std::is_same_v<std::decay_t<decltype(value)>, std::uint32_t>) out.push_back(value);
            else out.push_back(bits(value));
        }
        return offset;
    };
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto &binding = (*view.bindings)[index];
        const auto base = kPackHeaderWords + kPackFieldWords * index;
        out[base + 0] = static_cast<std::uint32_t>(binding.kind);
        out[base + 1] = static_cast<std::uint32_t>(binding.shape);
        out[base + 2] = (binding.captureRank.empty() ? 0u : 1u) | (binding.truncated ? 2u : 0u);
        out[base + 3] = bits(binding.radius);
        out[base + 17] = bits(binding.time);
        if (binding.kind == Kind::CollectParticles && binding.shape == Shape::Ribbon)
        {
            auto segments = std::vector<float>{};
            auto cellStart = std::vector<std::uint32_t>{}, cellItems = std::vector<std::uint32_t>{};
            auto minimum = std::array<double, 3>{};
            auto cells = std::array<std::uint32_t, 3>{};
            auto cellSize = 1.0, total = 0.0;
            binding.polyline.exportGrid(segments, cellStart, cellItems, minimum, cells, cellSize, total);
            out[base + 4] = static_cast<std::uint32_t>(segments.size() / 8);
            out[base + 5] = append(segments);
            out[base + 6] = append(cellStart);
            out[base + 7] = append(cellItems);
            for (auto axis = 0; axis < 3; ++axis)
            {
                out[base + 8 + axis] = bits(minimum[axis]);
                out[base + 12 + axis] = cells[axis];
            }
            out[base + 11] = bits(cellSize);
            out[base + 15] = bits(total);
        }
        else if (binding.kind == Kind::CollectParticles)
        {
            auto points = std::vector<float>{};
            points.reserve(binding.points.size() / 3 * 4);
            for (std::size_t i = 0; i + 2 < binding.points.size(); i += 3)
                points.insert(points.end(), {float(binding.points[i]), float(binding.points[i + 1]), float(binding.points[i + 2]), 0.0f});
            out[base + 4] = static_cast<std::uint32_t>(binding.points.size() / 3);
            out[base + 5] = append(points);
            out[base + 6] = append(binding.cellStart);
            out[base + 7] = append(binding.cellItems);
            for (auto axis = 0; axis < 3; ++axis)
            {
                out[base + 8 + axis] = bits(binding.origin[axis]);
                out[base + 12 + axis] = static_cast<std::uint32_t>(binding.dims[axis]);
            }
            out[base + 11] = bits(binding.cell);
            if (!binding.captureRank.empty())
            {
                auto capture = std::vector<std::uint32_t>{};
                capture.reserve(binding.captureRank.size() * 2);
                for (std::size_t i = 0; i < binding.captureRank.size(); ++i)
                {
                    capture.push_back(binding.captureRank[i]);
                    capture.push_back(bits(binding.capturedAt[i]));
                }
                out[base + 16] = append(capture);
            }
        }
        else if (binding.kind == Kind::CollectFields)
        {
            auto attractors = std::vector<float>{};
            for (const auto &a : binding.attractors)
                attractors.insert(attractors.end(), {float(a.position[0]), float(a.position[1]), float(a.position[2]),
                    float(a.radius), float(a.strength), 0.0f, 0.0f, 0.0f});
            out[base + 4] = static_cast<std::uint32_t>(binding.attractors.size());
            out[base + 5] = append(attractors);
        }
    }
}

Sample sample(const View &view, std::size_t definition, const double effectPosition[3]) noexcept
{
    auto result = Sample{};
    if (!view.bindings || definition >= view.bindings->size()) return result;
    const auto &binding = (*view.bindings)[definition];
    double p[3];
    transformPoint(view.world, effectPosition, p);
    double worldDirection[3]{}, worldForce[3]{}, worldNearest[3]{p[0], p[1], p[2]};
    result.distance = binding.radius;
    if (binding.kind == Kind::CollectParticles && binding.shape == Shape::Ribbon)
    {
        auto settings = field::ProximitySettings{};
        settings.radius = binding.radius;
        auto proximity = field::ProximityResult{};
        // Bounded work per particle: a dense ribbon fails loudly instead of stalling the frame.
        constexpr std::size_t kSegmentBudget = 4096;
        const auto queried = binding.polyline.query(p, settings, kSegmentBudget, proximity);
        if (queried != Result::Ok) result.overBudget = true;
        else if (proximity.inside)
        {
            result.inside = 1;
            result.count = 1;
            result.influence = proximity.influence;
            result.distance = proximity.distance;
            result.along = proximity.parameter;
            for (auto axis = 0; axis < 3; ++axis)
            {
                worldDirection[axis] = proximity.direction[axis];
                worldNearest[axis] = p[axis] + proximity.direction[axis] * proximity.distance;
            }
            double tangent[3] = {proximity.tangent[0], proximity.tangent[1], proximity.tangent[2]};
            transformVector(view.inverse, tangent, result.tangent);
            normalize(result.tangent);
        }
    }
    else if (binding.kind == Kind::CollectParticles && !binding.cellItems.empty())
    {
        auto best = binding.radius * binding.radius;
        auto found = false;
        auto nearestIndex = std::uint32_t{};
        std::int64_t from[3]{}, to[3]{};
        auto overlaps = true;
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto lowCell = std::floor((p[axis] - binding.radius - binding.origin[axis]) / binding.cell);
            const auto highCell = std::floor((p[axis] + binding.radius - binding.origin[axis]) / binding.cell);
            if (!std::isfinite(lowCell) || !std::isfinite(highCell) || highCell < 0 ||
                lowCell > static_cast<double>(binding.dims[axis] - 1))
            {
                overlaps = false;
                break;
            }
            from[axis] = std::max<std::int64_t>(0, static_cast<std::int64_t>(lowCell));
            to[axis] = std::min<std::int64_t>(binding.dims[axis] - 1, static_cast<std::int64_t>(highCell));
        }
        if (!overlaps) to[0] = from[0] - 1;
        for (auto z = from[2]; z <= to[2]; ++z)
            for (auto y = from[1]; y <= to[1]; ++y)
                for (auto x = from[0]; x <= to[0]; ++x)
                {
                    const auto c = static_cast<std::size_t>((z * binding.dims[1] + y) * binding.dims[0] + x);
                    for (auto i = binding.cellStart[c]; i < binding.cellStart[c + 1]; ++i)
                    {
                        const auto *q = &binding.points[static_cast<std::size_t>(binding.cellItems[i]) * 3];
                        const double d[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};
                        const auto squared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                        if (squared > binding.radius * binding.radius) continue;
                        result.count += 1;
                        if (squared <= best)
                        {
                            best = squared;
                            found = true;
                            nearestIndex = binding.cellItems[i];
                            worldNearest[0] = q[0];
                            worldNearest[1] = q[1];
                            worldNearest[2] = q[2];
                        }
                    }
                }
        if (found)
        {
            const auto distance = std::sqrt(best);
            result.inside = 1;
            result.distance = distance;
            result.influence = std::clamp(1.0 - distance / binding.radius, 0.0, 1.0);
            if (nearestIndex < binding.captureRank.size() && binding.captureRank[nearestIndex] != kNotCaptured)
            {
                result.captured = 1;
                result.captureOrder = binding.captureRank[nearestIndex];
                result.sinceCaptured = binding.time - binding.capturedAt[nearestIndex];
            }
            if (distance > 0)
                for (auto axis = 0; axis < 3; ++axis) worldDirection[axis] = (worldNearest[axis] - p[axis]) / distance;
        }
    }
    else if (binding.kind == Kind::CollectFields)
    {
        for (const auto &attractor : binding.attractors)
        {
            const double d[3] = {attractor.position[0] - p[0], attractor.position[1] - p[1], attractor.position[2] - p[2]};
            const auto distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (!(distance < attractor.radius)) continue;
            const auto weight = 1.0 - distance / attractor.radius;
            result.influence = std::max(result.influence, weight);
            result.inside = 1;
            result.count += 1;
            if (distance < result.distance || result.count == 1)
            {
                result.distance = distance;
                for (auto axis = 0; axis < 3; ++axis) worldNearest[axis] = attractor.position[axis];
            }
            if (distance > 0)
                for (auto axis = 0; axis < 3; ++axis) worldForce[axis] += d[axis] / distance * attractor.strength * weight;
        }
        if (result.inside != 0 && result.distance > 0)
            for (auto axis = 0; axis < 3; ++axis) worldDirection[axis] = (worldNearest[axis] - p[axis]) / result.distance;
    }
    transformVector(view.inverse, worldDirection, result.direction);
    normalize(result.direction);
    transformVector(view.inverse, worldForce, result.force);
    transformPoint(view.inverse, worldNearest, result.nearest);
    return result;
}
} // namespace liberafx::world_field
