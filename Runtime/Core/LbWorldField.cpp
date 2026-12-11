#include "LbWorldField.h"
#include "LbWorldFieldFluids.h"
#include "LbWorldFieldSdf.h"
#include "LbWorldFieldKinds.h"
#include "LbWorldFieldInternal.h"
#include "liberafx/math/LbMatrixMath.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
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
    // Keep the source buffers for addSourceCopy. Growing the spare list can fail only before the frame reaches its
    // steady size; a buffer that cannot be kept is simply freed.
    for (auto &source : sources_)
    {
        source.points.clear();
        source.ids.clear();
        source.colors.clear();
        source.gatherValues.clear();
        try
        {
            spareSources_.push_back(std::move(source));
        }
        catch (const std::bad_alloc &)
        {
            break;
        }
    }
    sources_.clear();
    attractors_.clear();
    externals_.clear();
    fluids_.clear();
    particleGrids_.clear();
    gathered_.clear();
    physics_.clear();
    tagStore_.clear();
    linger_ = nullptr;
    consumers_.clear();
}

void Frame::addSource(std::uintptr_t instance, std::uintptr_t system, const std::vector<std::string> &tags,
                      std::vector<double> &&worldPoints, std::vector<std::uint64_t> &&ids, bool *collected,
                      std::vector<std::uint32_t> &&colors)
{
    if (colors.size() != worldPoints.size() / 3) colors.assign(worldPoints.size() / 3, 0xFFFFFFFFu);
    sources_.push_back({instance, system, &tags, std::move(worldPoints), std::move(ids), std::move(colors), collected});
}

void Frame::addSourceCopy(std::uintptr_t instance, std::uintptr_t system, const std::vector<std::string> &tags,
                          const std::vector<double> &worldPoints, const std::vector<std::uint64_t> &ids,
                          const std::vector<std::uint32_t> &colors, bool *collected)
{
    auto source = SourceSet{};
    if (!spareSources_.empty())
    {
        source = std::move(spareSources_.back());
        spareSources_.pop_back();
    }
    source.instance = instance;
    source.system = system;
    source.tags = &tags;
    source.collected = collected;
    source.points.assign(worldPoints.begin(), worldPoints.end());
    source.ids.assign(ids.begin(), ids.end());
    if (colors.size() == worldPoints.size() / 3)
    {
        source.colors.assign(colors.begin(), colors.end());
    }
    else
    {
        source.colors.assign(worldPoints.size() / 3, 0xFFFFFFFFu);
    }
    sources_.push_back(std::move(source));
}

std::uint32_t packColor(const double rgba[4]) noexcept
{
    auto packed = std::uint32_t{};
    for (auto lane = 0u; lane < 4; ++lane)
    {
        const auto value = std::isfinite(rgba[lane]) ? std::clamp(rgba[lane], 0.0, 1.0) : 0.0;
        packed |= static_cast<std::uint32_t>(std::lround(value * 255.0)) << (lane * 8);
    }
    return packed;
}

void unpackColor(std::uint32_t packed, double rgba[4]) noexcept
{
    for (auto lane = 0u; lane < 4; ++lane) rgba[lane] = static_cast<double>((packed >> (lane * 8)) & 0xFFu) / 255.0;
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
    velocity.clear();
    velocityDims = {};
    velocityTime = 0;
}

double timeScale(const Definition &definition, double time) noexcept
{
    time -= definition.delay;
    if (time < 0) return 0.0;
    switch (definition.timeShape)
    {
    case TimeShape::Burst: return time >= 0 && time < definition.duration ? 1.0 : 0.0;
    case TimeShape::Fade:
        return time >= 0 && time < definition.duration && definition.duration > 0 ? 1.0 - time / definition.duration : 0.0;
    default: return 1.0;
    }
}

double reachAt(const Definition &definition, double time) noexcept
{
    return std::max(0.0, definition.radius + definition.growth * std::max(0.0, time - definition.delay));
}

void Frame::addAttractor(std::uintptr_t instance, const Definition &definition, const Matrix &world, double time, bool firstBurst)
{
    const auto scale = timeScale(definition, time);
    const auto reach = reachAt(definition, time);
    if (!(scale > 0) || !(reach > 0)) return;
    tagStore_.push_back(definition.publishTags);
    auto attractor = Attractor{instance, &tagStore_.back(), {}, reach, definition.strength * scale};
    attractor.shell = definition.shell;
    attractor.definition = &definition;
    attractor.local = definition.local;
    transformPoint(world, definition.offset.data(), attractor.position.data());
    attractor.shape = definition.publishShape;
    attractor.forceMode = definition.forceMode;
    attractor.linger = definition.linger;
    for (auto axis = 0; axis < 3; ++axis)
    {
        const double unit[3] = {axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0};
        double out[3];
        transformVector(world, unit, out);
        const auto length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
        for (auto k = 0; k < 3; ++k) attractor.axes[axis][k] = length > 0 ? out[k] / length : unit[k];
        attractor.extent[axis] = definition.extent[axis] * length;
    }
    double direction[3];
    transformVector(world, definition.direction.data(), direction);
    const auto length = std::sqrt(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
    for (auto k = 0; k < 3; ++k) attractor.direction[k] = length > 0 ? direction[k] / length : 0.0;
    attractors_.push_back(attractor);
    // Physics (§8 part 3): a Burst sends one impulse; Always / Fade send a force every frame.
    if (!definition.physics || (definition.timeShape == TimeShape::Burst && !firstBurst)) return;
    auto event = PhysicsEvent{attractor.position, attractor.direction, attractor.radius, attractor.strength, attractor.forceMode,
                              definition.timeShape == TimeShape::Burst};
    if (attractor.shape == PublishShape::Box)
        event.radius += std::sqrt(attractor.extent[0] * attractor.extent[0] + attractor.extent[1] * attractor.extent[1] +
                                  attractor.extent[2] * attractor.extent[2]);
    else if (attractor.shape == PublishShape::Capsule)
        event.radius += attractor.extent[1];
    physics_.push_back(event);
}

void Frame::addExternal(const std::vector<std::string> &tags, const External &shape)
{
    externals_.push_back(shape);
    externals_.back().tags = &tags;
}

void Frame::addFluid(std::shared_ptr<const Fluid> fluid)
{
    if (fluid) fluids_.push_back(std::move(fluid));
}

double signedDistance(const External &shape, const double p[3], double normal[3], double nearest[3]) noexcept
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
    for (auto k = 0; k < 3; ++k) normal[k] = length > 0 ? r[k] / length : shape.axes[2][k];
    for (auto k = 0; k < 3; ++k) nearest[k] = core[k] + normal[k] * shape.extent[0];
    return length - shape.extent[0];
}

namespace world_field_detail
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
} // namespace world_field_detail
using namespace world_field_detail;

// Whether a Collect Libera Particles definition of `instance` takes `source`; marks the source collected.
static bool collects(const Definition &definition, const SourceSet &source, std::uintptr_t instance) noexcept
{
    if (definition.excludeSelf && source.instance == instance) return false;
    if (definition.selfOnly && source.instance != instance) return false;
    // Sources only a Derived Field reads (tags under kLbInternalTag) stay out of every other query, Match none included.
    if (!definition.selfOnly && !source.tags->empty() &&
        std::all_of(source.tags->begin(), source.tags->end(), [](const std::string &tag) { return tagMatches(tag, kLbInternalTag); }))
        return false;
    if (!queryMatches(definition.mode, definition.queryTags, *source.tags)) return false;
    if (source.collected) *source.collected = true;
    return true;
}

const View *Frame::bind(const void *consumer, std::uintptr_t instance, const std::vector<Definition> &definitions, const Matrix &world,
                        double time, std::vector<Memory> *memory)
{
    auto &state = consumers_[consumer];
    auto inverse = kLbIdentity;
    if (!invert(world, inverse)) inverse = kLbIdentity;
    state.bindings.assign(definitions.size(), Binding{});
    for (std::size_t index = 0; index < definitions.size(); ++index)
    {
        const auto &definition = definitions[index];
        auto &binding = state.bindings[index];
        binding.kind = definition.kind;
        binding.radius = definition.radius;
        binding.shape = definition.shape;
        binding.time = time;
        binding.strength = definition.strength;
        binding.combine = definition.combine;
        binding.pulls = definition.kind == Kind::CollectParticles && definition.selfOnly;
        binding.flow = definition.flow;
        binding.swirl = definition.swirl;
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
                binding.colors.insert(binding.colors.end(), source.colors.begin(), source.colors.begin() + static_cast<std::ptrdiff_t>(take / 3));
                if (remembers)
                    for (std::size_t i = 0; i < take / 3; ++i)
                    {
                        const auto found = ranks.find(MemoryKey{source.instance, source.system, source.ids[i]});
                        binding.captureRank.push_back(found == ranks.end() ? kLbNotCaptured : found->second.first);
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
                if (attractor.local || (definition.excludeSelf && attractor.instance == instance)) continue;
                if (!queryMatches(definition.mode, definition.queryTags, *attractor.tags)) continue;
                if (binding.attractors.size() >= definition.maxSources)
                {
                    binding.truncated = true;
                    break;
                }
                binding.attractors.push_back(attractor);
            }
            if (linger_ && linger_->size() != 0) linger_->block(definition.mode, definition.queryTags, binding);
        }
        else if (definition.kind == Kind::PublishAttractor)
        {
            // Its own published shape, so a Composite (or a World Field node) can read it without tags.
            for (const auto &attractor : attractors_)
                if (attractor.instance == instance && attractor.definition == &definition) binding.attractors.push_back(attractor);
        }
        else if (definition.kind == Kind::Composite)
        {
            binding.first = definition.first;
            binding.steps = definition.steps;
        }
        else if (definition.kind == Kind::Procedural) detail::bindProcedural(definition, world, binding);
        else if (definition.kind == Kind::Sdf) detail::bindSdf(definition, world, binding);
        else if (definition.kind == Kind::CollectFluids) detail::bindFluids(definition, fluids_, instance, binding);
        else if (definition.kind == Kind::Gather) binding.fluids.assign(1, gather(definition, static_cast<std::uint32_t>(index), instance, world, binding.truncated));
        else if (definition.kind == Kind::Simulation)
        {
            double offset[3] = {definition.offset[0], definition.offset[1], definition.offset[2]}, center[3];
            transformPoint(world, offset, center);
            for (auto k = 0; k < 3; ++k) binding.origin[k] = center[k];
        }
        else if (definition.kind == Kind::CollectExternal)
        {
            for (const auto &shape : externals_)
            {
                if (!queryMatches(definition.mode, definition.queryTags, *shape.tags)) continue;
                if (binding.externals.size() >= definition.maxSources)
                {
                    binding.truncated = true;
                    break;
                }
                binding.externals.push_back(shape);
            }
        }
    }
    state.view.bindings = &state.bindings;
    state.view.world = world;
    state.view.inverse = inverse;
    // Simulation Fields step after every other binding is ready: their source is sampled in the bind's world.
    auto inWorld = View{};
    inWorld.bindings = &state.bindings;
    for (std::size_t index = 0; index < definitions.size(); ++index)
        if (definitions[index].kind == Kind::Simulation)
            detail::stepSimulation(definitions[index], state.bindings[index],
                memory && index < memory->size() ? &(*memory)[index] : nullptr, inWorld, time);
    return &state.view;
}

namespace world_field_detail
{
std::uint32_t bits(double value) noexcept
{
    const auto f = static_cast<float>(value);
    std::uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}
} // namespace world_field_detail
using namespace world_field_detail;

void pack(const View &view, std::vector<std::uint32_t> &out)
{
    out.clear();
    const auto count = view.bindings ? view.bindings->size() : 0;
    out.resize(kLbPackHeaderWords + kLbPackFieldWords * count);
    out[0] = kLbPackMagic;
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
        const auto base = kLbPackHeaderWords + kLbPackFieldWords * index;
        out[base + 0] = static_cast<std::uint32_t>(binding.kind);
        out[base + 1] = static_cast<std::uint32_t>(binding.shape);
        out[base + 2] = (binding.captureRank.empty() ? 0u : 1u) | (binding.truncated ? 2u : 0u) | (binding.pulls ? 4u : 0u);
        out[base + 3] = bits(binding.radius);
        out[base + 17] = bits(binding.time);
        out[base + 18] = static_cast<std::uint32_t>(binding.combine);
        out[base + 19] = bits(binding.strength);
        out[base + 21] = bits(binding.flow);
        out[base + 22] = bits(binding.swirl);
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
            // Words, not floats: an RGBA8 colour with alpha 255 is a NaN pattern a float copy could change.
            auto points = std::vector<std::uint32_t>{};
            points.reserve(binding.points.size() / 3 * 4);
            for (std::size_t i = 0; i + 2 < binding.points.size(); i += 3)
                points.insert(points.end(), {bits(binding.points[i]), bits(binding.points[i + 1]), bits(binding.points[i + 2]),
                    i / 3 < binding.colors.size() ? binding.colors[i / 3] : 0xFFFFFFFFu});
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
        else if (binding.kind == Kind::CollectFields || binding.kind == Kind::PublishAttractor)
        {
            auto attractors = std::vector<float>{};
            for (const auto &a : binding.attractors)
                attractors.insert(attractors.end(), {float(a.position[0]), float(a.position[1]), float(a.position[2]), float(a.radius),
                    float(a.axes[0][0]), float(a.axes[0][1]), float(a.axes[0][2]), float(a.strength),
                    float(a.axes[1][0]), float(a.axes[1][1]), float(a.axes[1][2]), float(static_cast<int>(a.shape)),
                    float(a.axes[2][0]), float(a.axes[2][1]), float(a.axes[2][2]), float(static_cast<int>(a.forceMode)),
                    float(a.extent[0]), float(a.extent[1]), float(a.extent[2]), float(a.shell),
                    float(a.direction[0]), float(a.direction[1]), float(a.direction[2]), 0.0f});
            out[base + 4] = static_cast<std::uint32_t>(binding.attractors.size());
            out[base + 5] = append(attractors);
        }
        if ((binding.kind == Kind::CollectFields || binding.kind == Kind::Simulation) && !binding.linger.empty())
        {
            auto block = std::vector<float>{float(binding.lingerOrigin[0]), float(binding.lingerOrigin[1]),
                                            float(binding.lingerOrigin[2]), float(binding.lingerCell)};
            const auto offset = append(block);
            for (auto axis = 0; axis < 3; ++axis) out.push_back(static_cast<std::uint32_t>(binding.lingerDims[axis]));
            out.push_back(0);
            for (std::size_t i = 0; i + 2 < binding.linger.size(); i += 3)
                out.insert(out.end(), {bits(binding.linger[i]), bits(binding.linger[i + 1]), bits(binding.linger[i + 2]), 0u});
            out[base + 20] = offset;
        }
        else if (binding.kind == Kind::Composite)
        {
            auto steps = std::vector<std::uint32_t>{};
            for (const auto &step : binding.steps)
                steps.insert(steps.end(), {static_cast<std::uint32_t>(step.op), step.b, step.weight, bits(step.blend)});
            out[base + 4] = static_cast<std::uint32_t>(binding.steps.size());
            out[base + 5] = append(steps);
            out[base + 6] = binding.first;
        }
        else if (binding.kind == Kind::Procedural)
        {
            out[base + 1] = static_cast<std::uint32_t>(binding.pattern);
            for (auto axis = 0; axis < 3; ++axis)
            {
                out[base + 4 + axis] = bits(binding.end[axis]);
                out[base + 8 + axis] = bits(binding.origin[axis]);
            }
            out[base + 11] = bits(binding.frequency);
            out[base + 12] = binding.octaves;
            out[base + 13] = binding.seed;
            out[base + 14] = bits(binding.speed);
            out[base + 15] = bits(binding.falloff);
        }
        else if (binding.kind == Kind::CollectFluids || binding.kind == Kind::Gather) detail::packFluids(binding, out, base);
        else if (binding.kind == Kind::Sdf) detail::packSdf(binding, out, base);
        else if (binding.kind == Kind::CollectExternal)
        {
            auto shapes = std::vector<float>{};
            for (const auto &e : binding.externals)
                shapes.insert(shapes.end(), {float(e.center[0]), float(e.center[1]), float(e.center[2]), float(static_cast<int>(e.type)),
                    float(e.axes[0][0]), float(e.axes[0][1]), float(e.axes[0][2]), float(e.extent[0]),
                    float(e.axes[1][0]), float(e.axes[1][1]), float(e.axes[1][2]), float(e.extent[1]),
                    float(e.axes[2][0]), float(e.axes[2][1]), float(e.axes[2][2]), float(e.extent[2]),
                    float(e.velocity[0]), float(e.velocity[1]), float(e.velocity[2]), 0.0f});
            out[base + 4] = static_cast<std::uint32_t>(binding.externals.size());
            out[base + 5] = append(shapes);
        }
    }
}

namespace detail
{
// Combines one contribution (weight, force) into the result by the reader's rule.
struct Combiner final
{
    Combine rule = Combine::Add;
    double chosen = 0;
    bool any = false;
    void add(double weight, double magnitude, const double force[3], Sample &result, double worldForce[3]) noexcept
    {
        if (rule == Combine::Add)
        {
            result.influence = std::max(result.influence, weight);
            for (auto k = 0; k < 3; ++k) worldForce[k] += force[k];
            return;
        }
        const auto measure = weight * magnitude;
        if (any && (rule == Combine::Max ? !(measure > chosen) : !(measure < chosen))) return;
        any = true;
        chosen = measure;
        result.influence = weight;
        for (auto k = 0; k < 3; ++k) worldForce[k] = force[k];
    }
};

// Published Fields at world position p: core distance, nearest core point, and force.
void sampleAttractors(const std::vector<Attractor> &attractors, Combine combine, const double p[3], Sample &result,
                      double worldDirection[3], double worldForce[3], double worldNearest[3]) noexcept
{
    auto combiner = Combiner{combine};
    for (const auto &a : attractors)
    {
        double core[3] = {a.position[0], a.position[1], a.position[2]};
        if (a.shape != PublishShape::Sphere)
        {
            // Box: the nearest point of the box; Capsule: of the segment along axis 1 (Y).
            const double d[3] = {p[0] - a.position[0], p[1] - a.position[1], p[2] - a.position[2]};
            for (auto axis = 0; axis < 3; ++axis)
            {
                if (a.shape == PublishShape::Capsule && axis != 1) continue;
                const auto l = std::clamp(d[0] * a.axes[axis][0] + d[1] * a.axes[axis][1] + d[2] * a.axes[axis][2], -a.extent[axis], a.extent[axis]);
                for (auto k = 0; k < 3; ++k) core[k] += a.axes[axis][k] * l;
            }
        }
        const double d[3] = {core[0] - p[0], core[1] - p[1], core[2] - p[2]};
        const auto distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!(distance < a.radius)) continue;
        auto weight = 1.0 - distance / a.radius;
        if (a.shell > 0 && a.shell < a.radius)
        {
            // A shell: strongest halfway through the band [radius - shell, radius], 0 at its edges and inside it.
            const auto half = a.shell * 0.5;
            weight = 1.0 - std::abs(distance - (a.radius - half)) / half;
            if (!(weight > 0)) continue;
        }
        double force[3]{};
        if (a.forceMode == ForceMode::Direction)
            for (auto k = 0; k < 3; ++k) force[k] = a.direction[k];
        else if (a.forceMode == ForceMode::Vortex)
        {
            const double r[3] = {p[0] - a.position[0], p[1] - a.position[1], p[2] - a.position[2]};
            force[0] = a.direction[1] * r[2] - a.direction[2] * r[1];
            force[1] = a.direction[2] * r[0] - a.direction[0] * r[2];
            force[2] = a.direction[0] * r[1] - a.direction[1] * r[0];
            normalize(force);
        }
        else if (distance > 0)
            for (auto k = 0; k < 3; ++k) force[k] = d[k] / distance;
        else
        {
            // Inside a box core: toward its center.
            double c[3] = {a.position[0] - p[0], a.position[1] - p[1], a.position[2] - p[2]};
            normalize(c);
            for (auto k = 0; k < 3; ++k) force[k] = c[k];
        }
        for (auto &value : force) value *= a.strength * weight;
        result.inside = 1;
        result.count += 1;
        if (distance < result.distance || result.count == 1)
        {
            result.distance = distance;
            for (auto k = 0; k < 3; ++k) worldNearest[k] = core[k];
        }
        combiner.add(weight, std::abs(a.strength), force, result, worldForce);
    }
    if (result.inside != 0 && result.distance > 0)
        for (auto axis = 0; axis < 3; ++axis) worldDirection[axis] = (worldNearest[axis] - p[axis]) / result.distance;
}

// External shapes (W7a): signed distance to the nearest surface (negative inside),
// Inside = within a shape, Direction = its outward normal, Force pushes out.
void sampleExternals(const Binding &binding, const double p[3], Sample &result, double worldDirection[3], double worldForce[3],
                     double worldNearest[3], double worldVelocity[3]) noexcept
{
    auto combiner = Combiner{binding.combine};
    auto best = std::numeric_limits<double>::infinity();
    for (const auto &shape : binding.externals)
    {
        double normal[3], nearest[3];
        const auto distance = signedDistance(shape, p, normal, nearest);
        if (!(distance < binding.radius)) continue;
        const auto weight = distance <= 0 ? 1.0 : 1.0 - distance / binding.radius;
        double force[3];
        for (auto k = 0; k < 3; ++k) force[k] = normal[k] * binding.strength * weight;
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
        }
        combiner.add(weight, std::abs(binding.strength), force, result, worldForce);
    }
    if (result.count > 0)
    {
        result.distance = best;
        result.inside = best <= 0 ? 1 : 0;
    }
}
// Trilinear lookup of a binding's lingering wind block at world position p, added to out.
void lingerLookup(const Binding &binding, const double p[3], double out[3]) noexcept
{
    if (binding.linger.empty()) return;
    double u[3];
    std::int64_t i0[3];
    for (auto axis = 0; axis < 3; ++axis)
    {
        u[axis] = (p[axis] - binding.lingerOrigin[axis]) / binding.lingerCell - 0.5;
        if (!(u[axis] > -1) || !(u[axis] < static_cast<double>(binding.lingerDims[axis]))) return;
        i0[axis] = static_cast<std::int64_t>(std::floor(u[axis]));
        u[axis] -= static_cast<double>(i0[axis]);
    }
    for (auto corner = 0; corner < 8; ++corner)
    {
        std::int64_t c[3];
        auto weight = 1.0;
        auto valid = true;
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto high = (corner >> axis) & 1;
            c[axis] = i0[axis] + high;
            weight *= high ? u[axis] : 1.0 - u[axis];
            valid = valid && c[axis] >= 0 && c[axis] < binding.lingerDims[axis];
        }
        if (!valid || weight == 0) continue;
        const auto index = static_cast<std::size_t>((c[2] * binding.lingerDims[1] + c[1]) * binding.lingerDims[0] + c[0]) * 3;
        for (auto k = 0; k < 3; ++k) out[k] += binding.linger[index + k] * weight;
    }
}
} // namespace detail
using detail::lingerLookup;
using detail::sampleAttractors;
using detail::sampleExternals;

void Frame::settle(LingerGrid *grid, double dt)
{
    linger_ = grid;
    if (!grid) return;
    grid->step(dt);
    for (const auto &attractor : attractors_)
        if (attractor.linger > 0) grid->deposit(attractor, *attractor.tags, dt);
}

Sample Frame::query(QueryMode mode, const std::vector<std::string> &tags, Combine combine, const double worldPosition[3]) const
{
    auto matched = std::vector<Attractor>{};
    for (const auto &attractor : attractors_)
        if (!attractor.local && queryMatches(mode, tags, *attractor.tags)) matched.push_back(attractor);
    auto result = Sample{};
    double nearest[3] = {worldPosition[0], worldPosition[1], worldPosition[2]};
    sampleAttractors(matched, combine, worldPosition, result, result.direction, result.force, nearest);
    if (linger_ && linger_->size() != 0) linger_->sample(mode, tags, worldPosition, result.force);
    normalize(result.direction);
    for (auto k = 0; k < 3; ++k) result.nearest[k] = nearest[k];
    return result;
}

Sample sample(const View &view, std::size_t definition, const double effectPosition[3]) noexcept
{
    auto result = Sample{};
    if (!view.bindings || definition >= view.bindings->size()) return result;
    const auto &binding = (*view.bindings)[definition];
    if (binding.kind == Kind::Composite)
    {
        // The compiler never puts a Composite in first, b or weight, so this goes one level deep.
        auto isLeaf = [&](std::uint32_t index) {
            return index < view.bindings->size() && index != definition && (*view.bindings)[index].kind != Kind::Composite;
        };
        if (!isLeaf(binding.first)) return result;
        result = sample(view, binding.first, effectPosition);
        for (const auto &step : binding.steps)
        {
            if (!isLeaf(step.b)) continue;
            const auto t = isLeaf(step.weight) ? sample(view, step.weight, effectPosition).influence : step.blend;
            detail::combine(result, sample(view, step.b, effectPosition), step.op, t);
        }
        return result;
    }
    double p[3];
    transformPoint(view.world, effectPosition, p);
    double worldDirection[3]{}, worldForce[3]{}, worldNearest[3]{p[0], p[1], p[2]}, lineTangent[3]{};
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
            std::copy_n(tangent, 3, lineTangent);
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
            if (nearestIndex < binding.colors.size()) unpackColor(binding.colors[nearestIndex], result.color);
            if (nearestIndex < binding.captureRank.size() && binding.captureRank[nearestIndex] != kLbNotCaptured)
            {
                result.captured = 1;
                result.captureOrder = binding.captureRank[nearestIndex];
                result.sinceCaptured = binding.time - binding.capturedAt[nearestIndex];
            }
            if (distance > 0)
                for (auto axis = 0; axis < 3; ++axis) worldDirection[axis] = (worldNearest[axis] - p[axis]) / distance;
        }
    }
    else if (binding.kind == Kind::CollectFields || binding.kind == Kind::PublishAttractor)
    {
        sampleAttractors(binding.attractors, binding.combine, p, result, worldDirection, worldForce, worldNearest);
        lingerLookup(binding, p, worldForce);
    }
    else if (binding.kind == Kind::Procedural)
    {
        double worldTangent[3]{};
        auto hasTangent = false;
        detail::sampleProcedural(binding, p, result, worldDirection, worldForce, worldNearest, worldTangent, hasTangent);
        if (hasTangent)
        {
            transformVector(view.inverse, worldTangent, result.tangent);
            normalize(result.tangent);
        }
    }
    else if (binding.kind == Kind::Simulation)
    {
        double worldVelocity[3]{};
        detail::sampleSimulation(binding, p, result, worldDirection, worldForce, worldVelocity);
        transformVector(view.inverse, worldVelocity, result.velocity);
    }
    else if (binding.kind == Kind::Sdf) detail::sampleSdf(binding, p, result, worldDirection, worldForce, worldNearest);
    else if (binding.kind == Kind::CollectFluids || binding.kind == Kind::Gather)
    {
        double worldVelocity[3]{};
        detail::sampleFluids(binding, p, result, worldDirection, worldForce, worldVelocity);
        transformVector(view.inverse, worldVelocity, result.velocity);
    }
    else if (binding.kind == Kind::CollectExternal)
    {
        double worldVelocity[3]{};
        sampleExternals(binding, p, result, worldDirection, worldForce, worldNearest, worldVelocity);
        transformVector(view.inverse, worldVelocity, result.velocity);
    }
    if (binding.pulls)
    {
        normalize(lineTangent);
        const double around[3] = {lineTangent[1] * worldDirection[2] - lineTangent[2] * worldDirection[1],
            lineTangent[2] * worldDirection[0] - lineTangent[0] * worldDirection[2],
            lineTangent[0] * worldDirection[1] - lineTangent[1] * worldDirection[0]};
        for (auto axis = 0; axis < 3; ++axis)
            worldForce[axis] = (worldDirection[axis] * binding.strength + lineTangent[axis] * binding.flow + around[axis] * binding.swirl) *
                result.influence;
    }
    transformVector(view.inverse, worldDirection, result.direction);
    normalize(result.direction);
    transformVector(view.inverse, worldForce, result.force);
    transformPoint(view.inverse, worldNearest, result.nearest);
    return result;
}
} // namespace liberafx::world_field
