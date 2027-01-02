#include "LbWorldField.h"
#include "../Host/LbCostTiming.h"
#include "../Host/LbPhaseTimers.h"
#include "LbWorldFieldFluids.h"
#include "LbWorldFieldSdf.h"
#include "LbWorldFieldKinds.h"
#include "LbWorldFieldInternal.h"
#include "../Math/LbMatrixMath.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <sstream>
#include <string_view>
#include <type_traits>

namespace liberafx::world_field
{

namespace
{

// Whether a field pushes in a band alone. Decided here for the GPU as well: in float a growing reach can be equal to its shell where
// it is a last bit more in double, and a point at the centre is pushed fully by the whole reach and hardly by the band.
bool isShell(const Attractor &a) noexcept { return a.shell > 0 && a.shell < a.radius; }
float packedShell(const Attractor &a) noexcept { return isShell(a) ? float(a.shell) : 0.0f; }

} // namespace

bool queryMatches(QueryMode mode, const TagList &query, const TagList &tags) noexcept
{
    const auto has = [&](NameId tag) { return tags.under(tag); };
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

Matrix multiply(const Matrix &left, const Matrix &right) noexcept
{
    auto out = kLbIdentity;
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 4; ++column)
        {
            auto sum = left[row * 4] * right[column] + left[row * 4 + 1] * right[4 + column] + left[row * 4 + 2] * right[8 + column];
            if (column == 3) sum += left[row * 4 + 3];
            out[row * 4 + column] = sum;
        }
    return out;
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
    // Keep the source slots and their buffers for addSourceCopy.
    for (std::size_t index = 0; index < sourceCount_; ++index)
    {
        auto &source = sources_[index];
        source.instance = 0;
        source.system = 0;
        source.tags = nullptr;
        source.collected = nullptr;
        source.points.clear();
        source.ids.clear();
        source.colors.clear();
        source.velocities.clear();
    }
    try
    {
        spareValues_.clear();
        for (std::size_t index = 0; index < sourceCount_; ++index)
            for (auto &values : sources_[index].gatherValues) spareValues_.push_back(std::move(values.second));
        spareGrids_.clear();
        for (auto &gathered : gathered_) spareGrids_.push_back(std::move(gathered.grid));
    }
    catch (...) {} // what is not kept is made again
    for (std::size_t index = 0; index < sourceCount_; ++index) sources_[index].gatherValues.clear();
    sourceCount_ = 0;
    attractors_.clear();
    externals_.clear();
    fluids_.clear();
    particleGrids_.clear();
    gathered_.clear();
    physics_.clear();
    fewTags_ = tagStore_.size() > 64 && tagCount_ <= tagStore_.size() / 4 ? fewTags_ + 1 : 0;
    if (fewTags_ >= kLbSpareFrames)
    {
        tagStore_.resize(tagCount_);
        fewTags_ = 0;
    }
    tagCount_ = 0;
    linger_ = nullptr;
    for (auto it = consumers_.begin(); it != consumers_.end();)
    {
        if (frame_ - it->second.boundIn >= kLbSpareFrames)
        {
            it = consumers_.erase(it);
            continue;
        }
        // What a binding shares with others goes now: a grid is used again when nobody holds it.
        if (it->second.boundIn == frame_)
            for (auto &binding : it->second.bindings)
            {
                binding.fluids.clear();
                for (auto &shape : binding.sdfShapes) shape.grid.reset();
            }
        ++it;
    }
    ++frame_;
}

void Binding::reuse() noexcept
{
    kept.reuse(points, cellStart, cellItems, captureRank, capturedAt, colors, lineVelocities, attractors, linger, externals, steps,
               fluids, sdfShapes);
    auto fresh = Binding{};
    fresh.kept = kept;
    fresh.points.swap(points);
    fresh.cellStart.swap(cellStart);
    fresh.cellItems.swap(cellItems);
    fresh.captureRank.swap(captureRank);
    fresh.capturedAt.swap(capturedAt);
    fresh.colors.swap(colors);
    fresh.lineVelocities.swap(lineVelocities);
    fresh.attractors.swap(attractors);
    fresh.linger.swap(linger);
    fresh.externals.swap(externals);
    fresh.steps.swap(steps);
    fresh.fluids.swap(fluids);
    fresh.sdfShapes.swap(sdfShapes);
    polyline.reuse();
    fresh.polyline = std::move(polyline);
    *this = std::move(fresh);
}

SourceSet &Frame::nextSourceSlot()
{
    if (sourceCount_ == sources_.size()) sources_.emplace_back();
    return sources_[sourceCount_++];
}

void Frame::addSource(EffectId instance, std::uintptr_t system, const TagList &tags,
                      std::vector<double> &&worldPoints, std::vector<std::uint64_t> &&ids, bool *collected,
                      std::vector<std::uint32_t> &&colors)
{
    if (colors.size() != worldPoints.size() / 3) colors.assign(worldPoints.size() / 3, 0xFFFFFFFFu);
    auto &source = nextSourceSlot();
    source.instance = instance;
    source.system = system;
    source.tags = &tags;
    source.collected = collected;
    source.points = std::move(worldPoints);
    source.ids = std::move(ids);
    source.colors = std::move(colors);
}

void Frame::addSourceCopy(EffectId instance, std::uintptr_t system, const TagList &tags,
                          const std::vector<double> &worldPoints, const std::vector<std::uint64_t> &ids,
                          const std::vector<std::uint32_t> &colors, bool *collected)
{
    auto &source = nextSourceSlot();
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
}

SourceSet &Frame::beginSource(EffectId instance, std::uintptr_t system, const TagList &tags,
                              bool *collected)
{
    auto &source = nextSourceSlot();
    source.instance = instance;
    source.system = system;
    source.tags = &tags;
    source.collected = collected;
    source.points.clear();
    source.ids.clear();
    source.colors.clear();
    source.velocities.clear();
    source.gatherValues.clear();
    return source;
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
    capturedColors.clear();
    velocity.clear();
    velocityDims = {};
    velocityTime = 0;
}

void Frame::addAttractor(EffectId instance, const Definition &definition, const Matrix &world, double time, bool firstBurst,
                         std::uint32_t row, std::vector<std::uint32_t> *tooLargeToLinger)
{
    const auto scale = timeScale(definition, time);
    const auto reach = reachAt(definition, time);
    if (!(scale > 0) || !(reach > 0)) return;
    if (tagCount_ == tagStore_.size()) tagStore_.emplace_back();
    auto &tags = tagStore_[tagCount_++];
    tags = definition.publishTags;
    auto attractor = Attractor{instance, &tags, {}, reach, definition.strength * scale};
    attractor.shell = definition.shell;
    attractor.definition = &definition;
    attractor.row = row;
    attractor.local = definition.local;
    transformPoint(world, definition.offset.data(), attractor.position.data());
    attractor.shape = definition.publishShape;
    attractor.forceMode = definition.forceMode;
    attractor.linger = definition.linger;
    attractor.tooLargeToLinger = tooLargeToLinger;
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
                              definition.timeShape == TimeShape::Burst, instance};
    if (attractor.shape == PublishShape::Box)
        event.radius += std::sqrt(attractor.extent[0] * attractor.extent[0] + attractor.extent[1] * attractor.extent[1] +
                                  attractor.extent[2] * attractor.extent[2]);
    else if (attractor.shape == PublishShape::Capsule)
        event.radius += attractor.extent[1];
    physics_.push_back(event);
}

void Frame::addExternal(const TagList &tags, const External &shape)
{
    externals_.push_back(shape);
    externals_.back().tags = &tags;
}

void Frame::addFluid(std::shared_ptr<const Fluid> fluid)
{
    if (fluid) fluids_.push_back(std::move(fluid));
}

namespace world_field_detail
{
// Not longer than least: no direction.
void normalize(double v[3], double least = 0) noexcept
{
    const auto length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (auto axis = 0; axis < 3; ++axis) v[axis] = length > least ? v[axis] / length : 0;
}

std::int64_t cellOf(double value, double origin, double cell, std::int64_t limit) noexcept
{
    const auto index = static_cast<std::int64_t>(std::floor((value - origin) / cell));
    return std::clamp<std::int64_t>(index, 0, limit - 1);
}

// Uniform grid, cell >= radius (and at most 64 cells per axis), so a query
// sphere touches only the 3x3x3 cells around the query point.
void buildGrid(Binding &binding, BindScratch &scratch)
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
    auto &cellOfPoint = scratch.cellOfPoint;
    cellOfPoint.resize(count);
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
    auto &cursor = scratch.cursor;
    cursor = binding.cellStart;
    for (std::size_t i = 0; i < count; ++i) binding.cellItems[cursor[cellOfPoint[i]]++] = static_cast<std::uint32_t>(i);
}
// Ribbon shape: each source's points in id order; consecutive ids form one
// strip, so separate trails (and separate systems) never join.
void buildRibbon(Binding &binding, BindScratch &scratch, std::uint32_t maxPoints, bool velocities)
{
    auto &strips = scratch.strips;
    auto &order = scratch.order;
    strips.clear();
    for (const auto *source : scratch.matched)
    {
        const auto count = source->ids.size();
        order.resize(count);
        if (velocities)
            binding.lineVelocities.reserve(binding.lineVelocities.size() + std::min(count, std::size_t{maxPoints}) * 8);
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
            if (velocities && joined)
                for (const auto end : {order[k - 1], i})
                {
                    const auto *v = source->velocities.size() == count * 3 ? &source->velocities[std::size_t{end} * 3] : nullptr;
                    for (auto axis = 0; axis < 3; ++axis) binding.lineVelocities.push_back(v ? static_cast<float>(v[axis]) : 0.0f);
                    binding.lineVelocities.push_back(0.0f);
                }
            if (joined) ++strips.back();
            else strips.push_back(1);
            binding.points.insert(binding.points.end(), source->points.begin() + i * 3, source->points.begin() + i * 3 + 3);
        }
        if (binding.truncated) break;
    }
    const auto built = binding.polyline.build(binding.points.data(), binding.points.size() / 3, strips.data(),
                                              strips.size(), binding.radius);
    if (built != Result::Ok)
    {
        binding.polyline.reuse();
        binding.lineVelocities.clear();
    }
}

// Updates one Field's memory from the frame's matched sources and writes the capture rank into the entries of the
// particles inside it (capturedNow). The captured points count from the Field's own place (#396: that of the placed effect
// it belongs to).
void remember(Memory &memory, const Definition &definition, BindScratch &scratch, const Matrix &place, double time, bool &truncated)
{
    ++memory.binding;
    // Going back in time (seek, restart) forgets everything.
    if (memory.started && time < memory.time) memory.clear();
    memory.started = true;
    memory.time = time;
    double center[3];
    transformPoint(place, definition.offset.data(), center);
    memory.center = definition.offset;
    auto inverse = kLbIdentity;
    if (!invert(place, inverse)) inverse = kLbIdentity;
    auto &present = scratch.present;
    present.clear();
    const auto radius2 = definition.radius * definition.radius;
    for (const auto *source : scratch.matched)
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
            // One that the bind before found inside was never away, also when forget is shorter than a frame.
            if (inserted || (entry.binding + 1 != memory.binding && time - entry.lastSeen > definition.forget))
            {
                entry.capturedAt = time;
                entry.order = memory.nextOrder++;
            }
            entry.lastSeen = time;
            present.push_back({entry.capturedAt, p, &entry, i < source->colors.size() ? source->colors[i] : 0xFFFFFFFFu});
        }
    for (auto it = memory.entries.begin(); it != memory.entries.end();)
        it = time - it->second.lastSeen > definition.forget ? memory.entries.erase(it) : std::next(it);
    std::sort(present.begin(), present.end(), [](const auto &a, const auto &b) { return a.entry->order < b.entry->order; });
    memory.capturedPoints.resize(present.size() * 3);
    memory.capturedAt.resize(present.size());
    memory.capturedOrder.resize(present.size());
    memory.capturedColors.resize(present.size());
    for (std::size_t rank = 0; rank < present.size(); ++rank)
    {
        transformPoint(inverse, present[rank].point, &memory.capturedPoints[rank * 3]);
        memory.capturedAt[rank] = present[rank].capturedAt;
        memory.capturedColors[rank] = present[rank].color;
        auto &entry = *present[rank].entry;
        memory.capturedOrder[rank] = entry.order;
        if (entry.binding == memory.binding) continue; // the same particle twice: its first rank counts
        entry.binding = memory.binding;
        entry.rank = static_cast<std::uint32_t>(rank);
    }
}

// The entry of a particle that the last remember found inside, or null.
auto capturedNow(const Memory &memory, const MemoryKey &key) noexcept -> const Memory::Entry *
{
    const auto found = memory.entries.find(key);
    return found != memory.entries.end() && found->second.binding == memory.binding ? &found->second : nullptr;
}
} // namespace world_field_detail
using namespace world_field_detail;

// Whether a Collect Libera Particles definition of `instance` asks for `source`.
static bool asksFor(const Definition &definition, const SourceSet &source, EffectId instance) noexcept
{
    if (definition.excludeSelf && source.instance == instance) return false;
    if (definition.selfOnly && source.instance != instance) return false;
    if (!definition.selfOnly && source.tags->internalOnly()) return false;
    return queryMatches(definition.mode, definition.queryTags, *source.tags);
}

// The same; marks the source collected.
static bool collects(const Definition &definition, const SourceSet &source, EffectId instance) noexcept
{
    if (!asksFor(definition, source, instance)) return false;
    if (source.collected) *source.collected = true;
    return true;
}

auto crowdedSegments(const Binding &binding) noexcept -> std::size_t
{
    return binding.kind == Kind::CollectParticles && binding.shape == Shape::Ribbon ? binding.polyline.mostInReach(kLbMostSegmentsInReach) : 0;
}

// Writes the tags that an author chose, and Radius.
static void writeSettings(std::ostringstream &text, const Definition &definition)
{
    auto named = false;
    for (std::size_t index = 0; index < definition.queryTags.size(); ++index)
    {
        const auto *tag = sharedText(definition.queryTags[index]);
        if (!tag || TagList{std::string_view(tag)}.internalOnly()) continue; // the converter's own, for a Derived Field
        text << (named ? ", " : " the tag ") << tag;
        named = true;
    }
    text << (named ? " and Radius " : " Radius ") << definition.radius;
}

auto crowdedText(const Definition &definition, std::size_t segments) -> std::string
{
    auto text = std::ostringstream{};
    text << "The World Field that reads ribbons with";
    writeSettings(text, definition);
    text << " has " << segments
         << " ribbon segments in reach of one place, and GPU particles read at most " << kLbMostSegmentsInReach
         << ". The effect plays on: that Field does nothing there. Make Radius smaller, or let the ribbons have fewer points.";
    return text.str();
}

auto leftOutText(const Definition &definition, std::size_t points) -> std::string
{
    auto text = std::ostringstream{};
    text << "The World Field that reads particles or lines with";
    writeSettings(text, definition);
    text << " takes at most " << definition.maxSources << " points, and left " << points << " out. The effect plays on without them. "
         << (!definition.queryTags.internalOnly() ? "Raise Max particles of that Collect Libera Particles, or give the tag to fewer particles."
                      : "Use fewer particles, fewer points for each Trail, or fewer Pieces per link of an Interpolate.");
    return text.str();
}

const View *Frame::bind(const void *consumer, EffectId instance, const std::vector<Definition> &definitions, const Matrix &world,
                        double time, std::vector<Memory> *memory, const Matrix *place, const std::vector<std::uint64_t> *scopes)
{
    const auto &at = place ? *place : world;
    auto &state = consumers_[consumer];
    auto inverse = kLbIdentity;
    if (!invert(world, inverse)) inverse = kLbIdentity;
    state.boundIn = frame_;
    if (state.bindings.size() > definitions.size()) state.bindings.erase(state.bindings.begin() + static_cast<std::ptrdiff_t>(definitions.size()), state.bindings.end());
    for (auto &binding : state.bindings) binding.reuse();
    if (state.bindings.size() < definitions.size()) state.bindings.resize(definitions.size());
    bindScratch_.reuse();
    auto &matched = bindScratch_.matched;
    const auto match = [&](const Definition &definition) {
        matched.clear();
        for (std::size_t source = 0; source < sourceCount_; ++source)
            if (collects(definition, sources_[source], instance)) matched.push_back(&sources_[source]);
    };
    const auto pointsAsked = [&](const Definition &definition) {
        std::size_t points = 0;
        for (std::size_t source = 0; source < sourceCount_; ++source)
            if (asksFor(definition, sources_[source], instance)) points += sources_[source].points.size() / 3;
        return points;
    };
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
        binding.pulls = definition.kind == Kind::CollectParticles && definition.selfOnly && !definition.lineVelocity;
        binding.flow = definition.flow;
        binding.swirl = definition.swirl;
        // Without its numbers, or without a reach, it gives nothing: a binding of no kind answers like an empty one.
        const auto reaches = definition.kind == Kind::CollectParticles || definition.kind == Kind::CollectExternal || definition.kind == Kind::Sdf ||
            (definition.kind == Kind::Procedural && definition.pattern == Pattern::Radial);
        if (definition.waiting || (reaches && !(definition.radius > 0)))
        {
            binding.kind = Kind::None;
            binding.pulls = false;
            continue;
        }
        const auto remembers = definition.kind == Kind::CollectParticles && definition.memory && memory && index < memory->size();
        if (remembers)
        {
            match(definition);
            remember((*memory)[index], definition, bindScratch_, at, time, binding.truncated);
        }
        if (definition.kind == Kind::CollectParticles && definition.shape == Shape::Ribbon)
        {
            match(definition);
            buildRibbon(binding, bindScratch_, definition.maxSources, definition.lineVelocity);
            if (binding.truncated) binding.leftOut = pointsAsked(definition) - binding.points.size() / 3;
        }
        else if (definition.kind == Kind::CollectParticles)
        {
            phase_timers::Scope pointsPhase{phase_timers::Phase::FieldBindPoints};
            for (std::size_t slot = 0; slot < sourceCount_; ++slot)
            {
                const auto &source = sources_[slot];
                if (!collects(definition, source, instance)) continue;
                const auto room = static_cast<std::size_t>(definition.maxSources) * 3 - binding.points.size();
                const auto take = std::min(room, source.points.size());
                binding.points.insert(binding.points.end(), source.points.begin(), source.points.begin() + static_cast<std::ptrdiff_t>(take));
                binding.colors.insert(binding.colors.end(), source.colors.begin(), source.colors.begin() + static_cast<std::ptrdiff_t>(take / 3));
                if (remembers)
                    for (std::size_t i = 0; i < take / 3; ++i)
                    {
                        const auto *found = capturedNow((*memory)[index], MemoryKey{source.instance, source.system, source.ids[i]});
                        binding.captureRank.push_back(found ? found->rank : kLbNotCaptured);
                        binding.capturedAt.push_back(found ? found->capturedAt : 0.0);
                    }
                if (take < source.points.size())
                {
                    binding.truncated = true;
                    break;
                }
            }
            if (binding.truncated) binding.leftOut = pointsAsked(definition) - binding.points.size() / 3;
            buildGrid(binding, bindScratch_);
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
            phase_timers::Scope lingerPhase{phase_timers::Phase::FieldBindLinger};
            if (linger_ && linger_->size() != 0)
            {
                const double stands[3] = {at[3], at[7], at[11]};
                linger_->block(definition.mode, definition.queryTags, stands, binding);
            }
        }
        else if (definition.kind == Kind::PublishAttractor)
        {
            // Its own published shape, so a Composite (or a World Field node) can read it without tags.
            for (const auto &attractor : attractors_)
                if (attractor.instance == instance &&
                    (attractor.definition == &definition || (!definition.local && !attractor.local && attractor.row == index)))
                    binding.attractors.push_back(attractor);
        }
        else if (definition.kind == Kind::Composite)
        {
            binding.first = definition.first;
            binding.steps = definition.steps;
            for (auto &step : binding.steps)
                if (step.op == CompositeOp::Carry)
                {
                    const auto &play = definition.play;
                    const auto turned = play.changed ? play.moved + (time - play.movedFrom) / step.blend : time / step.blend;
                    const auto turns = std::floor(turned);
                    step.phase = turned - turns;
                    step.turn = static_cast<std::uint32_t>(static_cast<std::int64_t>(turns)) & 0xffffffu; // as much as is packed
                }
        }
        else if (definition.kind == Kind::Procedural)
        {
            detail::bindProcedural(definition, at, binding);
            if (definition.play.changed)
            {
                // A reader multiplies speed and time: now the metres moved, at 1 m/s.
                binding.time = definition.play.moved + definition.speed * (time - definition.play.movedFrom);
                binding.speed = 1;
            }
        }
        else if (definition.kind == Kind::Sdf) detail::bindSdf(definition, at, binding);
        else if (definition.kind == Kind::CollectFluids) detail::bindFluids(definition, fluids_, instance, scopes, binding);
        else if (definition.kind == Kind::Gather) binding.fluids.assign(1, gather(definition, static_cast<std::uint32_t>(index), instance, at, binding.truncated));
        else if (definition.kind == Kind::Simulation)
        {
            double offset[3] = {definition.offset[0], definition.offset[1], definition.offset[2]}, center[3];
            transformPoint(at, offset, center);
            for (auto k = 0; k < 3; ++k) binding.origin[k] = center[k];
        }
        else if (definition.kind == Kind::CollectExternal) detail::bindExternals(definition, externals_, instance, binding);
    }
    state.view.bindings = &state.bindings;
    state.view.world = world;
    state.view.inverse = inverse;
    // Simulation Fields step after every other binding is ready: their source is sampled in the bind's world.
    auto inWorld = View{};
    inWorld.bindings = &state.bindings;
    for (std::size_t index = 0; index < definitions.size(); ++index)
        if (definitions[index].kind == Kind::Simulation && !definitions[index].waiting)
        {
            phase_timers::Scope simulationPhase{phase_timers::Phase::FieldSimulation};
            const auto costPart = cost_timing::PartScope{cost_timing::Part::SimulationFields};
            detail::stepSimulation(definitions[index], state.bindings[index],
                memory && index < memory->size() ? &(*memory)[index] : nullptr, inWorld, time, simulationScratch_);
        }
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
    const auto count = view.bindings ? view.bindings->size() : 0;
    auto still = detail::packSdfGrids(view.bindings, kLbPackHeaderWords + kLbPackFieldWords * count, out);
    out[0] = kLbPackMagic;
    out[1] = static_cast<std::uint32_t>(still != 0 ? count << 16 | count : count);
    for (auto i = 0; i < 12; ++i)
    {
        out[2 + i] = bits(view.world[i]);
        out[14 + i] = bits(view.inverse[i]);
    }
    // #144 stage 5: the consumer's offset into the Field space (O - F); world_field_pack::setConsumerMatrix folds it
    // into the Draw Matrix an engine writes over the header.
    for (auto axis = 0; axis < 3; ++axis) out[28 + axis] = bits(view.world[axis * 4 + 3]);
    auto append = [&](const auto &values) {
        const auto offset = static_cast<std::uint32_t>(out.size());
        for (const auto value : values)
        {
            if constexpr (std::is_same_v<std::decay_t<decltype(value)>, std::uint32_t>) out.push_back(value);
            else out.push_back(bits(value));
        }
        return offset;
    };
    auto grids = std::vector<detail::FluidGridWant>{};
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto &binding = (*view.bindings)[index];
        const auto base = kLbPackHeaderWords + kLbPackFieldWords * index;
        out[base + 0] = static_cast<std::uint32_t>(binding.kind);
        out[base + 1] = static_cast<std::uint32_t>(binding.shape);
        out[base + 2] = (binding.captureRank.empty() ? 0u : 1u) | (binding.truncated ? 2u : 0u) | (binding.pulls ? 4u : 0u) |
                        (binding.lineVelocities.empty() ? 0u : 8u);
        out[base + 3] = bits(binding.radius);
        out[base + 17] = bits(binding.time);
        out[base + 18] = static_cast<std::uint32_t>(binding.combine);
        out[base + 19] = bits(binding.strength);
        out[base + 21] = bits(binding.flow);
        out[base + 22] = bits(binding.swirl);
        if (binding.kind == Kind::CollectParticles && binding.shape == Shape::Ribbon)
        {
            auto offsets = std::array<std::uint32_t, 3>{};
            auto minimum = std::array<double, 3>{};
            auto cells = std::array<std::uint32_t, 3>{};
            auto cellSize = 1.0, total = 0.0;
            binding.polyline.exportGrid(out, offsets, minimum, cells, cellSize, total);
            out[base + 4] = static_cast<std::uint32_t>(binding.polyline.segmentCount());
            for (auto part = 0; part < 3; ++part) out[base + 5 + part] = offsets[part];
            for (auto axis = 0; axis < 3; ++axis)
            {
                out[base + 8 + axis] = bits(minimum[axis]);
                out[base + 12 + axis] = cells[axis];
            }
            out[base + 11] = bits(cellSize);
            out[base + 15] = bits(total);
            if (!binding.lineVelocities.empty()) out[base + 23] = append(binding.lineVelocities);
        }
        else if (binding.kind == Kind::CollectParticles)
        {
            // Words, not floats: an RGBA8 colour with alpha 255 is a NaN pattern a float copy could change.
            out[base + 5] = static_cast<std::uint32_t>(out.size());
            for (std::size_t i = 0; i + 2 < binding.points.size(); i += 3)
                out.insert(out.end(), {bits(binding.points[i]), bits(binding.points[i + 1]), bits(binding.points[i + 2]),
                    i / 3 < binding.colors.size() ? binding.colors[i / 3] : 0xFFFFFFFFu});
            out[base + 4] = static_cast<std::uint32_t>(binding.points.size() / 3);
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
                out[base + 16] = static_cast<std::uint32_t>(out.size());
                for (std::size_t i = 0; i < binding.captureRank.size(); ++i)
                {
                    out.push_back(binding.captureRank[i]);
                    out.push_back(bits(binding.capturedAt[i]));
                }
            }
        }
        else if (binding.kind == Kind::CollectFields || binding.kind == Kind::PublishAttractor)
        {
            out[base + 5] = static_cast<std::uint32_t>(out.size());
            for (const auto &a : binding.attractors)
                for (const auto value : {float(a.position[0]), float(a.position[1]), float(a.position[2]), float(a.radius),
                    float(a.axes[0][0]), float(a.axes[0][1]), float(a.axes[0][2]), float(a.strength),
                    float(a.axes[1][0]), float(a.axes[1][1]), float(a.axes[1][2]), float(static_cast<int>(a.shape)),
                    float(a.axes[2][0]), float(a.axes[2][1]), float(a.axes[2][2]), float(static_cast<int>(a.forceMode)),
                    float(a.extent[0]), float(a.extent[1]), float(a.extent[2]), packedShell(a),
                    float(a.direction[0]), float(a.direction[1]), float(a.direction[2]), 0.0f})
                    out.push_back(bits(value));
            out[base + 4] = static_cast<std::uint32_t>(binding.attractors.size());
        }
        if ((binding.kind == Kind::CollectFields || binding.kind == Kind::Simulation) && !binding.linger.empty())
        {
            const auto offset = append(std::array{float(binding.lingerOrigin[0]), float(binding.lingerOrigin[1]),
                                                  float(binding.lingerOrigin[2]), float(binding.lingerCell)});
            for (auto axis = 0; axis < 3; ++axis) out.push_back(static_cast<std::uint32_t>(binding.lingerDims[axis]));
            out.push_back(0);
            for (std::size_t i = 0; i + 2 < binding.linger.size(); i += 3)
                out.insert(out.end(), {bits(binding.linger[i]), bits(binding.linger[i + 1]), bits(binding.linger[i + 2]), 0u});
            out[base + 20] = offset;
        }
        else if (binding.kind == Kind::Composite)
        {
            const auto steps = out.size();
            for (const auto &step : binding.steps)
            {
                const auto carry = step.op == CompositeOp::Carry;
                out.insert(out.end(), {static_cast<std::uint32_t>(step.op) | (carry ? step.turn : static_cast<std::uint32_t>(step.by)) << 8, step.b,
                                           carry ? bits(step.phase) : step.weight, bits(step.blend)});
                if (carry) out[base + 7] = static_cast<std::uint32_t>((out.size() - steps) / 4);
            }
            out[base + 4] = static_cast<std::uint32_t>(binding.steps.size());
            out[base + 5] = static_cast<std::uint32_t>(steps);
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
        else if (binding.kind == Kind::CollectFluids || binding.kind == Kind::Gather) detail::packFluids(binding, out, base, grids);
        else if (binding.kind == Kind::Sdf) detail::packSdf(binding, out, base, still);
        else if (binding.kind == Kind::CollectExternal) detail::packExternals(binding, out, base);
    }
    detail::packFluidGrids(grids, out);
}

namespace detail
{

// Published Fields at world position p: core distance, nearest core point, and force.
void sampleAttractors(const std::vector<Attractor> &attractors, Combine combine, const double p[3], Sample &result,
                      double worldDirection[3], double worldForce[3], double worldNearest[3], double centre) noexcept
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
        if (isShell(a))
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
            normalize(force, centre);
        }
        else if (distance > centre)
            for (auto k = 0; k < 3; ++k) force[k] = d[k] / distance;
        else
        {
            // Inside a box core: toward its center.
            double c[3] = {a.position[0] - p[0], a.position[1] - p[1], a.position[2] - p[2]};
            normalize(c, centre);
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
    if (result.inside != 0 && result.distance > centre)
        for (auto axis = 0; axis < 3; ++axis) worldDirection[axis] = (worldNearest[axis] - p[axis]) / result.distance;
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
    const auto costPart = cost_timing::PartScope{cost_timing::Part::LingeringWind};
    {
        phase_timers::Scope stepPhase{phase_timers::Phase::FieldLingerStep};
        grid->step(dt);
    }
    phase_timers::Scope depositPhase{phase_timers::Phase::FieldLingerDeposit};
    for (const auto &attractor : attractors_)
        if (attractor.linger > 0 && !grid->deposit(attractor, *attractor.tags, dt) && attractor.tooLargeToLinger)
            attractor.tooLargeToLinger->push_back(attractor.row);
}

Sample Frame::query(QueryMode mode, const TagList &tags, Combine combine, const double worldPosition[3]) const
{
    auto matched = std::vector<Attractor>{};
    for (const auto &attractor : attractors_)
        if (!attractor.local && queryMatches(mode, tags, *attractor.tags)) matched.push_back(attractor);
    auto result = Sample{};
    double nearest[3] = {worldPosition[0], worldPosition[1], worldPosition[2]};
    sampleAttractors(matched, combine, worldPosition, result, result.direction, result.force, nearest, detail::kLbCentreSize);
    if (linger_ && linger_->size() != 0) linger_->sample(mode, tags, worldPosition, result.force);
    normalize(result.direction);
    for (auto k = 0; k < 3; ++k) result.nearest[k] = nearest[k];
    return result;
}

static Sample sampleField(const View &view, std::size_t definition, const double effectPosition[3], std::uint32_t needs,
                          const detail::AnewReading *anew) noexcept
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
        // Every fold may choose a side by its distance or influence, whatever the reader uses.
        const auto foldNeeds = needs | NeedInfluence | NeedDistance;
        const auto answer = [](const Sample &from, CompositeBy by) {
            return by == CompositeBy::Density ? from.density : by == CompositeBy::Temperature ? from.temperature : from.influence;
        };
        const auto need = [](CompositeBy by) {
            return by == CompositeBy::Density ? NeedDensity : by == CompositeBy::Temperature ? NeedTemperature : NeedInfluence;
        };
        const auto fold = [&](std::size_t from, std::size_t to, const double at[3], Sample &into,
                              const detail::AnewReading *part) {
            for (auto index = from; index < to; ++index)
            {
                const auto &step = binding.steps[index];
                if (!isLeaf(step.b)) continue;
                const auto multiplies = step.op == CompositeOp::Multiply;
                const auto b = sampleField(view, step.b, at, foldNeeds | (multiplies ? need(step.by) : 0u), part);
                const auto t = multiplies ? answer(b, step.by)
                    : isLeaf(step.weight) ? answer(sampleField(view, step.weight, at, need(step.by), part), step.by) : step.blend;
                detail::combine(into, b, step.op, t);
            }
        };
        const auto carry = std::find_if(binding.steps.begin(), binding.steps.end(),
                                        [](const CompositeStep &step) { return step.op == CompositeOp::Carry; });
        const auto before = static_cast<std::size_t>(carry - binding.steps.begin());
        const auto carried = carry != binding.steps.end() && isLeaf(carry->b);
        const auto flow = carried ? sampleField(view, carry->b, effectPosition, NeedVelocity, nullptr) : Sample{};
        auto reach = 0.0;
        if (carried)
        {
            // In the bind's world, where a Noise is read.
            const double upstream[3] = {effectPosition[0] - flow.velocity[0] * carry->blend, effectPosition[1] - flow.velocity[1] * carry->blend,
                                        effectPosition[2] - flow.velocity[2] * carry->blend};
            double from[3], to[3];
            transformPoint(view.world, upstream, from);
            transformPoint(view.world, effectPosition, to);
            for (auto k = 0; k < 3; ++k) reach += (to[k] - from[k]) * (to[k] - from[k]);
            reach = std::sqrt(reach);
        }
        // Carried: two readings half a turn apart, so that the one that starts again has no weight. The velocity and the
        // place are both in the consumer's space.
        for (auto reading = 0; reading < (carried ? 2 : 1); ++reading)
        {
            const auto turn = carried ? carry->phase + 0.5 * reading : 0.0;
            const auto age = carried ? (turn - std::floor(turn)) * carry->blend : 0.0;
            const double at[3] = {effectPosition[0] - flow.velocity[0] * age, effectPosition[1] - flow.velocity[1] * age,
                                  effectPosition[2] - flow.velocity[2] * age};
            const auto anewPart = carried ? detail::anewReading(2 * (carry->turn + static_cast<std::uint32_t>(std::floor(turn))) +
                                                                    static_cast<std::uint32_t>(reading), reach,
                                                                std::abs(2 * carry->phase - 1)) : detail::AnewReading{};
            const auto *own = carried ? &anewPart : nullptr;
            auto part = sampleField(view, binding.first, at, foldNeeds, own);
            fold(0, before, at, part, own);
            if (reading == 0) result = part;
            else detail::combine(result, part, CompositeOp::Blend, std::abs(2 * carry->phase - 1));
        }
        if (carry != binding.steps.end()) fold(before + 1, binding.steps.size(), effectPosition, result, nullptr);
        return result;
    }
    if ((needs & NeedDensity) != 0) needs |= NeedInfluence;
    // A pull is built from the direction and the influence.
    if (binding.pulls && (needs & NeedForce) != 0) needs |= NeedDirection | NeedInfluence;
    double p[3];
    transformPoint(view.world, effectPosition, p);
    const auto centre = detail::centreSize(effectPosition);
    double worldDirection[3]{}, worldForce[3]{}, worldNearest[3]{p[0], p[1], p[2]}, lineTangent[3]{};
    result.distance = binding.radius;
    if (binding.kind == Kind::CollectParticles && binding.shape == Shape::Ribbon)
    {
        auto settings = field::ProximitySettings{};
        settings.radius = binding.radius;
        auto proximity = field::ProximityResult{};
        // Bounded work per particle: a dense ribbon fails loudly instead of stalling the frame.
        const auto queried = binding.polyline.query(p, settings, kLbMostSegmentsInReach, proximity);
        if (queried != Result::Ok) result.overBudget = true;
        else if (proximity.inside)
        {
            result.inside = 1;
            result.count = 1;
            result.influence = proximity.influence;
            result.distance = proximity.distance;
            result.along = proximity.parameter;
            for (auto axis = 0; axis < 3 && proximity.distance > centre; ++axis)
            {
                worldDirection[axis] = proximity.direction[axis];
                worldNearest[axis] = p[axis] + proximity.direction[axis] * proximity.distance;
            }
            double tangent[3] = {proximity.tangent[0], proximity.tangent[1], proximity.tangent[2]};
            std::copy_n(tangent, 3, lineTangent);
            if ((needs & NeedTangent) != 0)
            {
                transformVector(view.inverse, tangent, result.tangent);
                normalize(result.tangent);
            }
            if (!binding.lineVelocities.empty() && (needs & (NeedVelocity | NeedForce)) != 0)
            {
                const auto *ends = &binding.lineVelocities[std::size_t{proximity.segment} * 8];
                double velocity[3];
                for (auto axis = 0; axis < 3; ++axis)
                {
                    velocity[axis] = ends[axis] + (static_cast<double>(ends[4 + axis]) - ends[axis]) * proximity.segmentT;
                    worldForce[axis] = velocity[axis] * binding.strength;
                }
                transformVector(view.inverse, velocity, result.velocity);
            }
        }
    }
    else if (binding.kind == Kind::CollectParticles && !binding.cellItems.empty())
        detail::samplePoints(binding, p, result, worldDirection, worldNearest, needs, centre);
    else if (binding.kind == Kind::CollectFields || binding.kind == Kind::PublishAttractor)
    {
        sampleAttractors(binding.attractors, binding.combine, p, result, worldDirection, worldForce, worldNearest, centre);
        lingerLookup(binding, p, worldForce);
    }
    else if (binding.kind == Kind::Procedural)
    {
        double worldTangent[3]{};
        auto hasTangent = false;
        detail::sampleProcedural(binding, p, result, worldDirection, worldForce, worldNearest, worldTangent, hasTangent, needs, anew, centre);
        if (hasTangent && (needs & NeedTangent) != 0)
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
    else if (binding.kind == Kind::Sdf) detail::sampleSdf(binding, p, result, worldDirection, worldForce, worldNearest, needs);
    else if (binding.kind == Kind::CollectFluids || binding.kind == Kind::Gather)
    {
        double worldVelocity[3]{};
        detail::sampleFluids(binding, p, result, worldDirection, worldForce, worldVelocity);
        transformVector(view.inverse, worldVelocity, result.velocity);
    }
    else if (binding.kind == Kind::CollectExternal)
    {
        double worldVelocity[3]{};
        sampleExternals(binding, p, result, worldDirection, worldForce, worldNearest, worldVelocity, centre);
        transformVector(view.inverse, worldVelocity, result.velocity);
    }
    if (binding.kind != Kind::CollectFluids && binding.kind != Kind::Gather) result.density = result.influence;
    if (binding.pulls && (needs & NeedForce) != 0)
    {
        normalize(lineTangent);
        const double around[3] = {lineTangent[1] * worldDirection[2] - lineTangent[2] * worldDirection[1],
            lineTangent[2] * worldDirection[0] - lineTangent[0] * worldDirection[2],
            lineTangent[0] * worldDirection[1] - lineTangent[1] * worldDirection[0]};
        for (auto axis = 0; axis < 3; ++axis)
            worldForce[axis] = (worldDirection[axis] * binding.strength + lineTangent[axis] * binding.flow + around[axis] * binding.swirl) *
                result.influence;
    }
    if ((needs & NeedDirection) != 0)
    {
        transformVector(view.inverse, worldDirection, result.direction);
        normalize(result.direction);
    }
    if ((needs & NeedForce) != 0) transformVector(view.inverse, worldForce, result.force);
    if ((needs & NeedNearest) != 0) transformPoint(view.inverse, worldNearest, result.nearest);
    return result;
}

Sample sample(const View &view, std::size_t definition, const double effectPosition[3], std::uint32_t needs) noexcept
{
    return sampleField(view, definition, effectPosition, needs, nullptr);
}

Sample nothingNear(const View &view, std::size_t definition, const double effectPosition[3]) noexcept
{
    auto result = Sample{};
    for (auto k = 0; k < 3; ++k) result.nearest[k] = effectPosition[k];
    if (!view.bindings || definition >= view.bindings->size()) return result;
    const auto &binding = (*view.bindings)[definition];
    if (binding.kind != Kind::Composite) result.distance = binding.radius;
    else if (binding.first < view.bindings->size()) result.distance = (*view.bindings)[binding.first].radius;
    return result;
}
} // namespace liberafx::world_field
