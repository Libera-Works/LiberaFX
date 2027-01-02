#include "LbCpuParticlesInternal.h"
#include "../Vm/LbVfxProgramAccess.h"
#include "../Host/LbCostTiming.h"
#include "../Host/LbPhaseTimers.h"
#include "../Math/LbRandomMath.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include <sstream>

namespace liberafx {
using namespace cpu_particle_detail;

CpuParticleWorld::CpuParticleWorld(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

bool CpuParticleWorld::usesWorldFields() const noexcept { return impl_->usesWorldFields; }
bool CpuParticleWorld::usesSceneDepth() const noexcept { return impl_->usesSceneDepth; }
bool CpuParticleWorld::systemUsesSceneDepth(std::size_t index) const noexcept
{
    return index < impl_->systems.size() && impl_->systems[index]->usesSceneDepth;
}

bool CpuParticleWorld::publishesFields(double time) const noexcept
{
    return std::any_of(impl_->worldFields.begin(), impl_->worldFields.end(), [&](const auto& field) {
        // A Local Field (#120) is read only inside the effect, so it never keeps an idle effect alive.
        // One that still waits for its Delay is to come, as a Signal behind a Delay is (#393).
        return field.kind == world_field::Kind::PublishAttractor && !field.local &&
            (field.waiting || (!field.play.begun && time < field.delay) || world_field::timeScale(field, time) > 0);
    });
}

bool CpuParticleWorld::hasFieldNumbers() const noexcept { return impl_->fieldNumbers; }

void CpuParticleWorld::readFieldNumbers(const FieldValues& values, bool world, double age, double clock) noexcept
{
    for (auto& field : impl_->worldFields)
    {
        if (field.live.empty() || (field.local ? field.localDepth != 0 : !world)) continue;
        (void)world_field::startAgain(field, age);
        const auto read = [&](const world_field::LiveNumber& live, double out[4]) {
            auto width = std::uint8_t{};
            return values.read(values.scope, live.node.data(), out, width) == Result::Ok && width == world_field::numberWidth(live.number);
        };
        double value[4]{};
        // Before the first step of its scope no node has a value.
        if (field.waiting && !std::all_of(field.live.begin(), field.live.end(), [&](const auto& live) { return read(live, value); })) continue;
        for (const auto& live : field.live)
        {
            if (!read(live, value)) continue; // the scope is over: the last number stays
            if (!world_field::allowNumber(live.number, value) && values.notes)
            {
                std::uint8_t nodes[2][16];
                std::copy_n(live.node.data(), 16, nodes[0]);
                std::copy_n(live.card.data(), 16, nodes[1]);
                tellValue(*values.notes, nodes, 2, value_notes::kLbFieldNumber);
            }
            world_field::setNumber(field, live.number, live.index, value, age, clock);
        }
        field.waiting = false;
        world_field::passTime(field, age);
    }
}

void CpuParticleWorld::takeFieldNumbers(const CpuParticleWorld& owner, bool world, std::size_t depth)
{
    const auto count = std::min(impl_->worldFields.size(), owner.impl_->worldFields.size());
    for (auto row = std::size_t{}; row < count; ++row)
    {
        auto& field = impl_->worldFields[row];
        if (!field.live.empty() && (field.local ? !world && field.localDepth == depth : world))
            world_field::takeNumbers(field, owner.impl_->worldFields[row]);
    }
}

namespace cpu_particle_detail {
// #153: a recycled frame buffer (Frame::beginSource) serves whichever source takes its slot next frame, so it grows
// at least geometrically: a steady scene stops reallocating after a few frames.
template <class T>
void reserveGrowing(std::vector<T>& values, std::size_t count)
{
    if (values.capacity() < count) values.reserve(std::max(count, values.capacity() * 2));
}
} // namespace cpu_particle_detail

// Owner thread, between steps: publish this world's tagged particles (effect world: each system's
// positions through its Draw Matrix, #92) and attractor fields (authored in effect world) into the
// frame snapshot.
void CpuParticleWorld::captureWorldFields(world_field::Frame& frame, world_field::EffectId instance, double time,
    const std::vector<double>* scopeTimes, const double* fieldWorld, const double* fieldPlace)
{
    // #144 stage 5: effect space -> the frame's Field space (O - F), folded into every placement in double.
    auto world = world_field::kLbIdentity;
    if (fieldWorld) std::copy_n(fieldWorld, 16, world.data());
    const auto pointSetPlacement = world_field::multiply(world, impl_->pointSets->placement);
    auto place = world;
    if (fieldPlace) std::copy_n(fieldPlace, 16, place.data());
    // #153: the points go straight into the frame's recycled source buffers (Frame::beginSource), which grow to the
    // largest source once and are reused; no per-world staging copy sized to the system's capacity.
    for (const auto& system : impl_->systems)
    {
        if (system->program->tags.empty()) continue;
        auto& source = frame.beginSource(instance, reinterpret_cast<std::uintptr_t>(system.get()), system->program->tags);
        auto& points = source.points;
        auto& ids = source.ids;
        auto& colors = source.colors;
        reserveGrowing(points, system->live * 3);
        reserveGrowing(ids, system->live);
        reserveGrowing(colors, system->live);
        const auto slots = std::min<std::size_t>(system->capacity, system->particleData.slots);
        const auto placement = world_field::multiply(world, system->drawMatrix());
        for (auto slot = std::size_t{}; slot < slots; ++slot)
        {
            if (!system->particleData.active[slot]) continue;
            const double local[3] = {system->particleData.position[0][slot], system->particleData.position[1][slot],
                system->particleData.position[2][slot]};
            if (!std::isfinite(local[0]) || !std::isfinite(local[1]) || !std::isfinite(local[2])) continue;
            double out[3];
            world_field::transformPoint(placement, local, out);
            points.insert(points.end(), out, out + 3);
            ids.push_back(system->particleData.id[slot]);
            const double color[4] = {system->particleData.color[0][slot], system->particleData.color[1][slot],
                system->particleData.color[2][slot], system->particleData.color[3][slot]};
            colors.push_back(world_field::packColor(color));
        }
        captureGatherValues(*system, impl_->worldFields, frame);
    }
    // Tagged Point Sets (#103): their points, as of this time, are a source like a tagged system.
    if (impl_->hasPointSets && std::any_of(impl_->pointSets->sources.begin(), impl_->pointSets->sources.end(),
            [](const auto& source) { return !source->tags.empty(); }))
    {
        if (impl_->pointSets->refresh(time) == Result::Ok)
            for (const auto& source : impl_->pointSets->sources)
            {
                if (source->tags.empty() || !source->set) continue;
                const auto count = source->set->count(point_set::Domain::Point);
                auto& captured = frame.beginSource(instance, reinterpret_cast<std::uintptr_t>(source.get()), source->tags);
                auto& points = captured.points;
                auto& ids = captured.ids;
                auto& colors = captured.colors;
                if (source->set->curve())
                {
                    // A curve (#105, Curve Field) publishes points along it, kCurveSampleSteps a segment, so a ribbon
                    // read follows the curve and not the knots.
                    constexpr auto kCurveSampleSteps = 8u;
                    const auto segments = source->set->count(point_set::Domain::Primitive);
                    auto add = [&](std::uint32_t segment, float u) {
                        const auto at = point_set::Location{0, point_set::Domain::Primitive, segment, u, 0};
                        double position[4], placedPosition[3], color[4] = {1, 1, 1, 1};
                        if (source->set->read(at, 0, position) != Result::Ok) return;
                        world_field::transformPoint(pointSetPlacement, position, placedPosition);
                        points.insert(points.end(), placedPosition, placedPosition + 3);
                        ids.push_back(ids.size() + 1);
                        source->set->read(at, 5, color);
                        colors.push_back(world_field::packColor(color));
                    };
                    for (auto segment = 0u; segment < segments; ++segment)
                        for (auto step = 0u; step < kCurveSampleSteps; ++step)
                            add(segment, static_cast<float>(step) / kCurveSampleSteps);
                    if (segments > 0) add(segments - 1, 1.0f);
                    continue;
                }
                reserveGrowing(points, std::size_t{count} * 3);
                reserveGrowing(ids, count);
                reserveGrowing(colors, count);
                if (source->lineVelocity) reserveGrowing(captured.velocities, std::size_t{count} * 3);
                auto merged = 0u;
                for (auto index = 0u; index < count; ++index)
                {
                    double position[4];
                    if (source->set->mergedInto(index) != index) // #479, and the ids count on: a gap would part a line
                    {
                        ++merged;
                        continue;
                    }
                    if (source->set->read({0, point_set::Domain::Point, index, 0, 0}, 0, position) != Result::Ok) continue;
                    double placedPosition[3];
                    world_field::transformPoint(pointSetPlacement, position, placedPosition);
                    points.insert(points.end(), placedPosition, placedPosition + 3);
                    // Topology Points skip one id between strips, so a ribbon read (a Derived Field) never joins two lines.
                    const auto strip = source->topology && index < source->topologyVertices.size()
                        ? static_cast<std::uint64_t>(source->topologyVertices[index].uv2[1]) : 0;
                    ids.push_back(std::uint64_t{index} - merged + 1 + strip);
                    double color[4] = {1, 1, 1, 1};
                    source->set->read({0, point_set::Domain::Point, index, 0, 0}, 5, color);
                    colors.push_back(world_field::packColor(color));
                    if (source->lineVelocity)
                    {
                        double velocity[3]{}, placed[3];
                        const auto at = std::size_t{index} * topology::LineVelocity::kStride;
                        if (at + 3 <= source->lineVelocities.size())
                            for (auto axis = std::size_t{}; axis < 3; ++axis) velocity[axis] = source->lineVelocities[at + axis];
                        world_field::transformVector(pointSetPlacement, velocity, placed);
                        captured.velocities.insert(captured.velocities.end(), placed, placed + 3);
                    }
                }
            }
    }
    impl_->tooLargeToLinger.clear();
    for (std::size_t index = 0; index < impl_->worldFields.size(); ++index)
    {
        auto& field = impl_->worldFields[index];
        if (field.kind != world_field::Kind::PublishAttractor || field.waiting) continue;
        // A World Primitive Field is the effect's: its root (#377: a placed effect's too) publishes it once, on the effect's
        // time. The root always has the
        // table when there is one (WorldFieldTable.NeedsWorld).
        if (!field.local && scopeTimes) continue;
        // A Local Primitive Field (#120) lives on its owner scope's age; one this scope cannot read is not made.
        auto at = time;
        if (field.local && field.localDepth != 0)
        {
            if (field.localDepth == world_field::kLbLocalHidden || !scopeTimes || field.localDepth >= scopeTimes->size()) continue;
            at = (*scopeTimes)[field.localDepth];
        }
        if (field.live.empty()) world_field::passTime(field, at); // else readFieldNumbers has done it
        const auto first = !frame.alone() && field.physics && field.timeShape == world_field::TimeShape::Burst && !field.play.pushed &&
            world_field::timeScale(field, at) > 0;
        if (first) field.play.pushed = true;
        frame.addAttractor(instance, field, place, at, first, static_cast<std::uint32_t>(index), &impl_->tooLargeToLinger);
    }
}

// One message for each Field. It names the settings, which do not change: an engine tells the same text of an effect once.
void CpuParticleWorld::Impl::tellTooLargeToLinger()
{
    for (const auto row : tooLargeToLinger)
    {
        if (std::find(toldTooLarge.begin(), toldTooLarge.end(), row) != toldTooLarge.end()) continue;
        toldTooLarge.push_back(row);
        const auto& field = worldFields[row];
        auto text = std::ostringstream{};
        text << "The Primitive Field with";
        for (std::size_t index = 0; index < field.publishTags.size(); ++index)
        {
            const auto* tag = sharedText(field.publishTags[index]);
            text << (index == 0 ? " the tag " : ", ") << (tag ? tag : "");
        }
        text << (field.publishTags.empty() ? " Radius " : " and Radius ") << field.radius
             << " is too large to linger, so its wind ends with it. A Field that reaches at most 15 m to every side always lingers. "
                "Make Radius, Growth, Half size or the scale of the owner smaller, or set Linger to 0.";
        messages->add(text.str());
    }
}

void CpuParticleWorld::Impl::tellCrowdedFields(const std::vector<world_field::Binding>& bindings)
{
    for (auto row = std::uint32_t{}; row < bindings.size() && row < worldFields.size(); ++row)
    {
        if (!worldFields[row].gpu || std::find(toldCrowded.begin(), toldCrowded.end(), row) != toldCrowded.end()) continue;
        const auto segments = world_field::crowdedSegments(bindings[row]);
        if (segments == 0) continue;
        toldCrowded.push_back(row);
        messages->add(world_field::crowdedText(worldFields[row], segments));
    }
}

void CpuParticleWorld::Impl::tellLeftOutPoints(const std::vector<world_field::Binding>& bindings)
{
    for (auto row = std::uint32_t{}; row < bindings.size() && row < worldFields.size(); ++row)
    {
        if (bindings[row].leftOut == 0 || std::find(toldLeftOut.begin(), toldLeftOut.end(), row) != toldLeftOut.end()) continue;
        toldLeftOut.push_back(row);
        messages->add(world_field::leftOutText(worldFields[row], bindings[row].leftOut));
    }
}

// Owner thread: resolve this world's Field definitions against the frame and
// let every system sample them during the next advance. A null frame unbinds.
// Bindings resolve once in effect world; each system samples them through its own Draw Matrix (#92).
// The GPU block keeps an identity header: engines set each GPU consumer's matrix (LbWorldFieldPack.h).
void CpuParticleWorld::bindWorldFields(world_field::Frame* frame, world_field::EffectId instance, double time,
    const double* fieldWorld, const double* fieldPlace, const std::vector<std::uint64_t>* scopes)
{
    auto world = world_field::kLbIdentity;
    if (fieldWorld) std::copy_n(fieldWorld, 16, world.data());
    const world_field::View* view = nullptr;
    if (frame && impl_->messages && !impl_->tooLargeToLinger.empty()) impl_->tellTooLargeToLinger();
    if (impl_->ownPointSets) impl_->pointSets->fieldBindings = nullptr;
    if (frame && !impl_->worldFields.empty())
    {
        impl_->fieldMemory.resize(impl_->worldFields.size());
        auto place = world_field::Matrix{};
        if (fieldPlace) std::copy_n(fieldPlace, 16, place.data());
        view = frame->bind(this, instance, impl_->worldFields, world, time, &impl_->fieldMemory, fieldPlace ? &place : nullptr,
            scopes);
        // #128: count every bind that left sources out; truncation is never silent.
        if (view && view->bindings)
            for (const auto& binding : *view->bindings)
                if (binding.truncated)
                    ++(binding.kind == world_field::Kind::Gather ? impl_->particleFieldTruncations : impl_->fieldTruncations);
        if (view && view->bindings && impl_->messages) impl_->tellLeftOutPoints(*view->bindings);
        if (impl_->gpuFields)
        {
            world_field::pack(*view, impl_->gpuFieldPack);
            impl_->rebuildGpuData();
            if (impl_->messages) impl_->tellCrowdedFields(*view->bindings);
        }
    }
    if (view && impl_->ownPointSets)
    {
        // #193 Constrain Points' Field reads where the points are in the world.
        impl_->pointSets->fieldBindings = view->bindings;
        impl_->pointSets->fieldWorld = world;
    }
    for (auto& system : impl_->systems)
    {
        if (!system->fieldSpace) continue;
        auto& space = *system->fieldSpace;
        // #175: Collide Scene Depth reads the frame's scene depth through its own space (Draw Matrix included).
        space.sceneDepth = nullptr;
        if (frame && system->usesSceneDepth && frame->sceneDepth())
        {
            space.sceneWorld = world_field::multiply(world, system->drawMatrix());
            if (world_field::invert(space.sceneWorld, space.sceneInverse)) space.sceneDepth = frame->sceneDepth();
        }
        if (!view) { space.worldView = nullptr; continue; }
        space.ownView.bindings = view->bindings;
        space.ownView.world = world_field::multiply(world, system->drawMatrix());
        if (!world_field::invert(space.ownView.world, space.ownView.inverse))
        {
            // A degenerate Draw Matrix (zero scale) cannot map world back: sample in effect world.
            space.ownView.world = world;
            if (!world_field::invert(world, space.ownView.inverse)) space.ownView.world = space.ownView.inverse = world_field::kLbIdentity;
        }
        space.worldView = &space.ownView;
    }
}
Result CpuParticleWorld::readBrokenLinks(const std::uint8_t system[16], std::int64_t field, std::uint32_t constraints,
    std::vector<std::uint64_t>& pairs) const noexcept
{
    pairs.clear();
    try
    {
        if (field >= 0)
        {
            const auto set = static_cast<std::size_t>(field) - kLbPointSetTopologySource;
            if (static_cast<std::size_t>(field) < kLbPointSetTopologySource || set >= impl_->pointSets->sources.size()) return Result::InvalidArgument;
            if (const auto& constrained = impl_->pointSets->sources[set]->constrained) constrained->readBrokenLinks(pairs);
            return Result::Ok;
        }
        if (!system) return Result::InvalidArgument;
        for (const auto& item : impl_->systems)
            if (std::equal(item->id.begin(), item->id.end(), system))
            {
                if (item->constraints) item->constraints->brokenLinks(constraints, pairs);
                return Result::Ok;
            }
        return Result::InvalidHandle;
    }
    catch (const std::bad_alloc&) { pairs.clear(); return Result::InsufficientWork; }
}
// Field topology (W4): the particles a Field with memory holds this frame, in
// capture order. id = capture order (stable while remembered), position in
// effect space, color white, size 1; timing.age = time since captured.
Result CpuParticleWorld::readField(std::size_t field, std::size_t first, CpuParticleSnapshot* snapshots,
    CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept
{
    written = 0;
    if (field >= kLbPointSetTopologySource)
    {
        // Point Set topology (#103): the set's points as of the last advance, in its order; Color is its Color attribute.
        const auto index = field - kLbPointSetTopologySource;
        if (index >= impl_->pointSets->sources.size()) return Result::InvalidArgument;
        const auto set = impl_->pointSets->sources[index]->set;
        if (!set) return Result::Ok;
        // #193 Shared Points that a Constraint owns: only the points that exist, chain after chain (the id's high word is
        // the chain). Without a Constraint the points of every source are one strip, in the order of their slots.
        // #165: a bone slot leaves out the bones that are missing, with or without a Constraint.
        const auto* chains = set->chains();
        if (chains && !chains->leaveOutGone && !impl_->pointSets->sources[index]->constrained) chains = nullptr;
        const auto count = chains ? chains->points.size() : std::size_t{set->count(point_set::Domain::Point)};
        for (auto place = first; place < count && written < capacity; ++place)
        {
            const auto point = chains ? std::size_t{chains->points[place]} : place;
            const auto location = point_set::Location{0, point_set::Domain::Point, static_cast<std::uint32_t>(point), 0, 0};
            auto& out = snapshots[written];
            out = {};
            double position[4]{};
            if (set->read(location, 0, position) != Result::Ok) return Result::InvalidBinary;
            for (auto axis = 0u; axis < 3; ++axis) out.position[axis] = static_cast<float>(position[axis]);
            double color[4]{1, 1, 1, 1};
            if (set->read(location, 5, color) == Result::Ok)
                for (auto lane = 0u; lane < 4; ++lane) out.color[lane] = static_cast<float>(color[lane]);
            // #183: the strip Sort Points gave the point rides in the id's high word (Point Order splits there).
            out.id = (std::uint64_t{chains ? chains->strips[place] : set->strip(static_cast<std::uint32_t>(point))} << 32) | (place + 1);
            out.random = math::particleRandom(static_cast<std::uint32_t>(place + 1)); // a point has no Seed: its number, so each has its own
            if (timings) timings[written] = {0, 0};
            ++written;
        }
        return Result::Ok;
    }
    if (field >= impl_->worldFields.size() || !impl_->worldFields[field].memory) return Result::InvalidArgument;
    if (field >= impl_->fieldMemory.size()) return Result::Ok;
    const auto& memory = impl_->fieldMemory[field];
    const auto count = memory.capturedOrder.size();
    for (auto index = first; index < count && written < capacity; ++index, ++written)
    {
        auto& out = snapshots[written];
        out = {};
        out.id = memory.capturedOrder[index];
        out.random = math::particleRandom(static_cast<std::uint32_t>(out.id));
        for (auto axis = 0; axis < 3; ++axis) out.position[axis] = static_cast<float>(memory.capturedPoints[index * 3 + axis]);
        double color[4]; // #654: a line through collected particles has their colours, as in their own effect
        world_field::unpackColor(memory.capturedColors[index], color);
        for (auto lane = 0u; lane < 4; ++lane) out.color[lane] = static_cast<float>(color[lane]);
        out.size[0] = out.size[1] = 1;
        if (timings) timings[written] = {memory.time - memory.capturedAt[index], 0};
    }
    return Result::Ok;
}

Result CpuParticleWorld::sampleWorldField(world_field::Frame& frame, world_field::EffectId instance, double time, std::size_t field,
    const double* positions, std::size_t count, double* out)
{
    if ((count && (!positions || !out)) || field >= impl_->worldFields.size()) return Result::InvalidArgument;
    impl_->fieldMemory.resize(impl_->worldFields.size());
    const auto* view = frame.bind(this, instance, impl_->worldFields, world_field::kLbIdentity, time, &impl_->fieldMemory);
    if (!view) return Result::NotReady;
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto sample = world_field::sample(*view, field, positions + index * 3);
        auto* row = out + index * 8;
        for (auto k = 0; k < 3; ++k)
        {
            row[k] = sample.force[k];
            row[5 + k] = sample.direction[k];
        }
        row[3] = sample.influence;
        row[4] = sample.distance;
    }
    return Result::Ok;
}

Result CpuParticleWorld::fieldGrid(std::size_t field, std::uint32_t dims[3], double& cell, std::vector<float>& xyz) const
{
    if (!dims || field >= impl_->worldFields.size() || impl_->worldFields[field].kind != world_field::Kind::Simulation)
        return Result::InvalidArgument;
    if (field >= impl_->fieldMemory.size() || impl_->fieldMemory[field].velocity.empty()) return Result::NotReady;
    const auto& memory = impl_->fieldMemory[field];
    for (auto k = 0; k < 3; ++k) dims[k] = static_cast<std::uint32_t>(memory.velocityDims[k]);
    cell = impl_->worldFields[field].cell;
    xyz = memory.velocity;
    return Result::Ok;
}

const std::vector<std::uint32_t>& CpuParticleWorld::gpuFieldData() const noexcept { return impl_->gpuFieldData; }

void CpuParticleWorld::useEmitterJump(const bool* jumped, const double* wayShare, const std::uint64_t* step) noexcept
{
    impl_->emitterJumped = jumped;
    impl_->wayShare = wayShare;
    impl_->hostStep = step;
}

void CpuParticleWorld::noteEmitterRest() noexcept { impl_->emitterRestedAlone = true; }

void CpuParticleWorld::rehearse(bool on) noexcept
{
    for (const auto& system : impl_->systems) system->rehearsal = on;
}

void CpuParticleWorld::tellsValuesTo(const SpawnablePackage& package, PointSetMessages* messages, const std::uint8_t* group) noexcept
{
    for (const auto& system : impl_->systems)
    {
        auto& tables = *system->tables;
        if (tables.notePlace.package == &package) continue; // the worlds of a group share them
        if (group) std::copy_n(group, 16, tables.noteGroup.data());
        tables.notePlace = {&package, messages, system->program->id.data(), group ? tables.noteGroup.data() : nullptr};
    }
}

void CpuParticleWorld::usePointSetMeshes(const std::shared_ptr<const PointSetMeshes>* slot, PointSetMessages* messages) noexcept
{
    impl_->messages = messages;
    if (!impl_->ownPointSets) return;
    impl_->ownPointSets->meshes = slot;
    impl_->ownPointSets->messages = messages;
}

std::vector<PointSetAsset> CpuParticleWorld::pointSetAssets() const
{
    using Kind = PointSetAsset::Kind;
    auto assets = std::vector<PointSetAsset>{};
    for (const auto& source : impl_->pointSets->sources)
    {
        if (source->engineMesh && !source->external)
            assets.push_back({source->skinned ? Kind::SkinnedMesh : Kind::Mesh, source->meshIdentity, source->name});
        if (source->engineTextures)
            for (auto& identity : point_rule::textureIdentities(*source->rule)) assets.push_back({Kind::Texture, std::move(identity), source->name});
    }
    return assets;
}

std::vector<PointSetCurveSlot> CpuParticleWorld::pointSetCurveSlots() const
{
    auto slots = std::vector<PointSetCurveSlot>{};
    for (const auto& source : impl_->pointSets->sources)
        if (source->external == 1 && std::none_of(slots.begin(), slots.end(), [&](const auto& slot) { return slot.name == source->slot; }))
            slots.push_back({source->slot, source->slotCount, source->key.name});
    return slots;
}

std::vector<shared_points::Read> CpuParticleWorld::sharedPointReads() const
{
    auto reads = std::vector<shared_points::Read>{};
    for (const auto& source : impl_->pointSets->sources)
        if (source->external == 3 &&
            std::none_of(reads.begin(), reads.end(), [&](const auto& read) { return read.key == source->key.name; }))
            reads.push_back({source->key.name, source->sharedNames, source->sharedAttributes});
    return reads;
}

std::vector<bone_points::Read> CpuParticleWorld::pointSetBoneReads() const
{
    auto reads = std::vector<bone_points::Read>{};
    for (const auto& source : impl_->pointSets->sources)
        if (source->external == 4 && std::none_of(reads.begin(), reads.end(), [&](const auto& read) { return bone_points::setKey(read) == source->key; }))
            reads.push_back(source->bones);
    return reads;
}

std::vector<std::string> CpuParticleWorld::pointSetPointSlots() const
{
    auto slots = std::vector<std::string>{};
    for (const auto& source : impl_->pointSets->sources)
        if (source->external == 2 && std::find(slots.begin(), slots.end(), source->slot) == slots.end()) slots.push_back(source->slot);
    return slots;
}

auto CpuParticleWorld::freezePointSet(std::size_t index, std::vector<float>& points, std::vector<std::uint32_t>& indices,
    std::uint8_t& primitive) const -> Result
{
    if (index >= impl_->pointSets->sources.size()) return Result::InvalidArgument;
    const auto& set = impl_->pointSets->sources[index]->set;
    if (!set) return Result::NotReady;
    return point_set::freeze(*set, points, indices, primitive);
}

auto CpuParticleWorld::pointSet(std::size_t index, point_set::PointSet& out) const noexcept -> Result
{
    if (index >= impl_->pointSets->sources.size()) return Result::InvalidArgument;
    const auto& set = impl_->pointSets->sources[index]->set;
    if (!set || set->count(point_set::Domain::Point) == 0) return Result::NotReady;
    out = *set;
    return Result::Ok;
}

CpuParticleWorld::~CpuParticleWorld() = default;
auto CpuParticleWorld::Impl::noPointSets() noexcept -> cpu_particle_detail::PointSetLibrary*
{
    static auto empty = cpu_particle_detail::PointSetLibrary{};
    return &empty;
}

CpuParticleProgram::CpuParticleProgram(std::unique_ptr<const Impl> impl) noexcept : impl_(std::move(impl)) {}
CpuParticleProgram::~CpuParticleProgram() = default;

auto CpuParticleProgram::load(const std::uint8_t* payload, std::size_t bytes, const CustomNodeDescriptor* registry, std::size_t registryCount,
    bool enableBatching, std::shared_ptr<const CpuParticleProgram>& out) noexcept -> Result
{
    if ((!payload && bytes != 0) || (!registry && registryCount != 0)) return Result::InvalidArgument;
    try
    {
        auto impl = std::make_unique<Impl>();
        if (bytes != 0)
        {
            auto systems = std::vector<std::unique_ptr<cpu_particle_detail::SystemProgram>>{};
            if (const auto result = parse(payload, bytes, systems, &impl->worldFields, &impl->pointSetTable); result != Result::Ok) return result;
            impl->systems.reserve(systems.size());
            for (auto& system : systems)
            {
                if (const auto result = system->load(registry, registryCount, enableBatching); result != Result::Ok) return result;
                impl->systems.push_back(std::move(system));
            }
        }
        out.reset(new CpuParticleProgram(std::move(impl)));
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

auto CpuParticleProgram::bytes() const noexcept -> std::uint64_t
{
    auto total = std::uint64_t{sizeof(*this) + sizeof(Impl)} + impl_->pointSetTable.capacity() + impl_->worldFields.capacity() * sizeof(world_field::Definition);
    for (const auto& system : impl_->systems) total += system->bytes();
    return total;
}

auto CpuParticleWorld::create(const std::uint8_t* payload, std::size_t bytes, const CustomNodeDescriptor* registry, std::size_t registryCount,
    std::unique_ptr<CpuParticleWorld>& out, bool enableBatching) noexcept -> Result
{
    auto program = std::shared_ptr<const CpuParticleProgram>{};
    const auto result = CpuParticleProgram::load(payload, bytes, registry, registryCount, enableBatching, program);
    return result == Result::Ok ? create(std::move(program), out) : result;
}

auto CpuParticleWorld::create(std::shared_ptr<const CpuParticleProgram> program, std::unique_ptr<CpuParticleWorld>& out) noexcept -> Result
{
    return make(std::move(program), nullptr, out);
}
auto CpuParticleWorld::create(const CpuParticleWorld& group, std::unique_ptr<CpuParticleWorld>& out) noexcept -> Result
{
    return make(group.impl_->program, &group, out);
}

auto CpuParticleWorld::make(std::shared_ptr<const CpuParticleProgram> program, const CpuParticleWorld* group,
    std::unique_ptr<CpuParticleWorld>& out) noexcept -> Result
{
    if (!program) return Result::InvalidArgument;
    try
    {
        auto impl = std::make_unique<Impl>();
        impl->program = std::move(program);
        const auto& authored = *impl->program->impl_;
        impl->worldFields = authored.worldFields;
        impl->systems.reserve(authored.systems.size());
        for (const auto& settings : authored.systems)
        {
            impl->systems.push_back(std::make_unique<System>());
            static_cast<cpu_particle_detail::SystemSettings&>(*impl->systems.back()) = *settings;
        }
        if (!authored.pointSetTable.empty())
        {
            impl->ownPointSets = std::make_unique<cpu_particle_detail::PointSetLibrary>();
            impl->pointSets = impl->ownPointSets.get();
            if (const auto result = impl->pointSets->load(authored.pointSetTable); result != Result::Ok) return result;
            impl->hasPointSets = !impl->pointSets->sources.empty();
            // #153: the counts the root reads (Instance::setPointSetCounts keeps a pointer), sized once to the sources.
            const auto values = std::min<std::size_t>(impl->pointSets->sources.size() * 2, Instance::kMaxPointSetCounts);
            impl->pointSets->counts.assign(values, 0);
            impl->pointSets->eventTotals.assign(values / 2, 0.0);
        }
        // Particle Points and particle Topology Points name a CPU system of this scope.
        for (const auto& source : impl->pointSets->sources)
            if ((source->particles || (source->topology && source->topologyKind == 0)) && std::none_of(impl->systems.begin(), impl->systems.end(),
                    [&](const auto& system) { return system->id == source->system; }))
                return Result::InvalidBinary;
        // #152 Event Points: the system records the kinds its sources read, at most kLbMaxEventPoints an advance.
        for (const auto& source : impl->pointSets->sources)
            if (source->particles && source->events != 0)
                for (auto& system : impl->systems)
                    if (system->id == source->system)
                    {
                        system->eventPointKinds |= source->events;
                        system->eventPoints.reserve(kLbMaxEventPoints);
                    }
        // Field Topology Points read a remembering Field of the table.
        for (const auto& source : impl->pointSets->sources)
            if (source->topology && source->topologyKind == 1 &&
                (source->topologyIndex >= impl->worldFields.size() || !impl->worldFields[source->topologyIndex].memory))
                return Result::InvalidBinary;
        for (auto& system : impl->systems)
        {
            if (impl->hasPointSets) system->pointSets = impl->pointSets;
            const auto index = static_cast<std::size_t>(&system - impl->systems.data());
            const auto& its = *authored.systems[index];
            if (!impl->hasPointSets && !its.constraints.empty()) return Result::InvalidBinary; // its links are sets of the package
            const auto grouped = group && index < group->impl_->systems.size();
            // The program goes with the last world of it.
            auto result = system->initialize({impl->program, &its}, grouped ? group->impl_->systems[index]->tables : nullptr);
            if (result != Result::Ok)
            {
                return result;
            }
            // The host binds its programs to the Signals of the group's world.
            if (grouped) continue;
            for (const auto& callback : its.callbacks)
                if (callback.operation == 0x36) impl->signalInputs.push_back({system.get(), &callback});
        }
        {
            impl->signals.reserve(impl->signalInputs.size());
            for (auto& input : impl->signalInputs)
            {
                auto descriptor = CustomNodeDescriptor{};
                std::copy(input.input->node.begin(), input.input->node.end(), descriptor.typeId);
                descriptor.abiVersion = 1;
                descriptor.execution = CustomExecution::Signal;
                descriptor.branchCount = 1;
                descriptor.function = System::receive;
                descriptor.context = &input;
                impl->signals.push_back(descriptor);
            }
        }
        for (auto& system : impl->systems)
        {
            system->worldFields = &impl->worldFields;
            impl->usesWorldFields |= system->usesWorldField || !system->program->tags.empty();
            impl->usesSceneDepth |= system->usesSceneDepth;
        }
        impl->usesWorldFields |= !impl->worldFields.empty() ||
            std::any_of(impl->pointSets->sources.begin(), impl->pointSets->sources.end(), [](const auto& source) { return !source->tags.empty(); });
        // #455: who reads each Field, so that a fluid is read back only for the CPU.
        auto cpuRows = std::vector<std::uint32_t>{};
        for (const auto& system : impl->systems)
            cpuRows.insert(cpuRows.end(), system->program->fieldRows.begin(), system->program->fieldRows.end());
        for (const auto& source : impl->pointSets->sources)
            if (source->constrained && source->constrained->field >= 0)
                cpuRows.push_back(static_cast<std::uint32_t>(source->constrained->field));
        world_field::markReaders(impl->worldFields, cpuRows);
        for (const auto& field : impl->worldFields)
        {
            impl->gpuFields |= field.gpu;
            impl->fieldNumbers |= !field.live.empty();
        }
        impl->rebuildGpuData();
        out.reset(new CpuParticleWorld(std::move(impl)));
        out->setInstanceSeed(0); // #213: instance seed 0 until the host sets this instance's
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}
auto CpuParticleWorld::signalDescriptors(std::size_t& count) const noexcept -> const CustomNodeDescriptor*
{
    count = impl_->signals.size();
    return impl_->signals.data();
}
auto CpuParticleWorld::systemCount() const noexcept -> std::size_t
{
    return impl_->systems.size();
}

auto CpuParticleWorld::systemIdAt(std::size_t index, std::uint8_t out[16]) const noexcept -> Result
{
    if (!out)
    {
        return Result::InvalidArgument;
    }
    if (index >= impl_->systems.size())
    {
        return Result::InvalidHandle;
    }
    std::copy_n(impl_->systems[index]->id.data(), 16, out);
    return Result::Ok;
}
auto CpuParticleWorld::failedNodes(Result error, std::uint8_t (*out)[16], std::size_t capacity) const noexcept -> std::size_t
{
    if (!out || capacity == 0 || error == Result::Ok) return 0;
    for (const auto& system : impl_->systems)
    {
        if (system->failure != error) continue;
        auto count = std::size_t{};
        if (system->failedStage == System::kLbFailedRate)
        {
            if (capacity > 1) std::copy_n(system->rateSource.data(), 16, out[count++]);
        }
        else if (system->failedNode != Instance::kLbNoFailedNode)
            count = system->program->stages[system->failedStage].program.nodesAround(system->failedNode, out, capacity - 1);
        std::copy_n(system->id.data(), 16, out[count++]);
        return count;
    }
    return 0;
}
auto CpuParticleWorld::hasPointSets() const noexcept -> bool { return impl_->hasPointSets; }

auto CpuParticleWorld::publishPointSets(Instance& root, double time) noexcept -> Result
{
    if (!impl_->hasPointSets)
    {
        root.setPointSetCounts(nullptr, 0);
        root.setPointSets(nullptr);
        return Result::Ok;
    }
    auto& library = *impl_->pointSets;
    try
    {
        // Engine meshes arrive between steps; refresh at the last time only swaps in new host meshes.
        // #534: a graph that reads the sets gets them at its own time; the particles' step then finds them made. Points of
        // particles and topologies are those of the last step, as a Spawn stage reads them.
        const auto reads = root.readsPointSets();
        if (library.lastTime >= 0)
            if (const auto result = library.refresh(reads ? std::max(time, library.lastTime) : library.lastTime); result != Result::Ok) return result;
        root.setPointSets(reads ? &library : nullptr);
        // #193: the points the host just gave are the Constraint's next input, not what this frame's readers see.
        for (auto& source : library.sources)
            if (source->constrained) source->constrained->hold(*source);
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    auto& counts = library.counts;
    auto& eventTotals = library.eventTotals;
    auto size = std::uint32_t{};
    for (const auto& source : library.sources)
    {
        if (size + 2 > counts.size()) break;
        eventTotals[size / 2] = source->eventTotal;
        counts[size++] = source->set ? source->set->pickCount(point_set::Domain::Point) : 0;
        counts[size++] = source->set ? source->set->pickCount(point_set::Domain::Primitive) : 0;
    }
    root.setPointSetCounts(counts.data(), size, eventTotals.data());
    return Result::Ok;
}

auto CpuParticleWorld::advance(Instance& root, double time, bool emitting, const HostQualitySnapshot& quality,
    double frameDelta) noexcept -> Result
{
    phase_timers::Scope advancePhase{phase_timers::Phase::WorldAdvance};
    const auto costScope = cost_timing::Scope{cost_timing::Section::Particles}; // #271
    if (!std::isfinite(frameDelta) || frameDelta < 0)
    {
        return Result::InvalidArgument;
    }
    // #231: the quality tier a Stop row is decided by (not provided: High, as the Scalability nodes read it).
    const auto tier = quality.availability == HostQualityAvailability::Known
        ? std::min<std::uint32_t>(static_cast<std::uint32_t>(quality.tier), 4u) : 2u;
    if (!impl_->pointSets->movingShapes.empty()) impl_->pointSets->moveShapes(root, time);
    const auto restedAlone = std::exchange(impl_->emitterRestedAlone, false); // #515
    for (auto& system : impl_->systems)
    {
        if (impl_->budgetStopped || ((system->stoppedTiers >> tier) & 1u))
        {
            if (const auto held = system->holdStopped(root, time); held != Result::Ok)
            {
                system->failure = held;
                return held;
            }
            continue;
        }
        system->qualityStopped = false;
        system->frameDelta = frameDelta;
        system->realTime = root.realEffectTime();
        system->ownerRealAge = root.realInstanceAge();
        system->realDelta = root.realFrameDelta();
        auto result = system->tick(root, time, emitting, restedAlone || (impl_->emitterJumped && *impl_->emitterJumped),
            restedAlone ? 0.0 : impl_->wayShare ? *impl_->wayShare : 1.0,
            impl_->hostStep ? *impl_->hostStep : 0, quality);
        if (result != Result::Ok)
        {
            system->failure = result;
            return result;
        }
    }
    // #271: the Point Set part counts as Field/Topology, not Particles.
    const auto pointSetCost = cost_timing::Scope{cost_timing::Section::FieldTopology};
    // Tagged Point Sets publish through the Owner Matrix as of this advance (identity when unreadable).
    if (impl_->pointSets->placed)
    {
        auto matrix = world_field::kLbIdentity;
        auto valid = true;
        for (auto row = 0u; row < 4 && valid; ++row)
        {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            valid = root.valueComponents(impl_->pointSets->placementRows[row].data(), values.data(), width) == Result::Ok && width == 4;
            for (auto col = 0u; valid && col < 4; ++col)
            {
                valid = std::isfinite(values[col]);
                matrix[row * 4 + col] = values[col];
            }
        }
        impl_->pointSets->placement = valid ? matrix : world_field::kLbIdentity;
    }
    // Particle Points: the systems' particles after this advance, read by the next one.
    if (impl_->pointSets->hasParticles)
    {
        try
        {
            if (const auto result = impl_->capturePointSetParticles(); result != Result::Ok) return result;
        }
        catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    }
    // GPU particles and Point Set topologies read the scope's Point Sets at this time too, even with no CPU system.
    if (impl_->hasPointSets)
    {
        try
        {
            if (const auto result = impl_->pointSets->refresh(time); result != Result::Ok) return result;
            // #193 Constrain Points, before the topologies: they join the constrained points (and give next advance's links).
            if (impl_->pointSets->hasConstrained)
                if (const auto result = impl_->pointSets->constrain(time); result != Result::Ok) return result;
            if (impl_->pointSets->hasTopologies)
                if (const auto result = impl_->buildPointSetTopologies(*this,
                        vfx_runtime_detail::InstanceAccess::time(root)); result != Result::Ok) return result;
            if (impl_->pointSets->gpu && impl_->pointSets->revision != impl_->packedPointSetRevision) impl_->rebuildGpuData();
            else if (impl_->pointSets->gpu && impl_->pointSets->poseRevision != impl_->packedPoseRevision) impl_->patchGpuPoses();
        }
        catch (const std::bad_alloc&) { return Result::InsufficientWork; }
        if (const auto result = publishPointSets(root, time); result != Result::Ok) return result;
    }
    return Result::Ok;
}
auto CpuParticleWorld::drops() const noexcept -> Drops
{
    auto total = Drops{};
    for (const auto& system : impl_->systems)
    {
        total.spawns += system->droppedSpawns;
        total.events += system->droppedEvents;
        total.signals += system->droppedSignals;
    }
    total.events += impl_->pointSets->droppedEvents;
    return total;
}
auto CpuParticleWorld::queueSignal(const std::uint8_t nodeId[16]) noexcept -> Result
{
    if (!nodeId)
    {
        return Result::InvalidArgument;
    }
    for (auto& system : impl_->systems)
    {
        for (const auto& callback : system->program->callbacks)
        {
            if (callback.operation != 0x36 ||
                std::memcmp(callback.node.data(), nodeId, 16) != 0)
            {
                continue;
            }
            system->receive(callback);
        }
    }
    return Result::Ok;
}
auto CpuParticleWorld::count(const std::uint8_t systemId[16], std::size_t& out) const noexcept -> Result
{
    if (!systemId)
    {
        return Result::InvalidArgument;
    }
    for (auto& system : impl_->systems)
    {
        if (std::memcmp(systemId, system->id.data(), 16) == 0)
        {
            out = system->live;
            return Result::Ok;
        }
    }
    return Result::InvalidHandle;
}
auto CpuParticleWorld::at(const std::uint8_t systemId[16], std::size_t index, CpuParticleSnapshot& out,
    double blend) const noexcept -> Result
{
    if (!systemId)
    {
        return Result::InvalidArgument;
    }
    for (auto& system : impl_->systems)
    {
        if (std::memcmp(systemId, system->id.data(), 16) != 0)
        {
            continue;
        }
        if (index >= system->live)
        {
            return Result::InvalidArgument;
        }
        const auto slot = system->activeIndices[index];
        out = system->particleData.snapshot(slot);
        out.random = cpu_particle_detail::renderRandom(*system, slot);
        if (const auto* previous = cpu_particle_detail::renderPreviousFor(*system, slot, blend))
            cpu_particle_detail::blendSnapshot(*previous, slot, blend, out);
        return Result::Ok;
    }
    return Result::InvalidHandle;
}
auto CpuParticleWorld::timing(const std::uint8_t systemId[16], std::size_t index, CpuParticleTiming& out,
    double blend) const noexcept -> Result
{
    if (!systemId) return Result::InvalidArgument;
    for (const auto& system : impl_->systems) {
        if (std::memcmp(systemId, system->id.data(), 16) != 0) continue;
        if (index >= system->live) return Result::InvalidArgument;
        const auto slot = system->activeIndices[index];
        out = {system->particleData.age[slot], system->particleData.life[slot]};
        if (const auto* previous = cpu_particle_detail::renderPreviousFor(*system, slot, blend))
            cpu_particle_detail::blendTiming(*previous, slot, blend, out);
        return Result::Ok;
    }
    return Result::InvalidHandle;
}

auto CpuParticleWorld::read(const std::uint8_t systemId[16], std::size_t first,
    CpuParticleSnapshot* snapshots, CpuParticleTiming* timings, std::size_t capacity, std::size_t& written,
    double blend) const noexcept -> Result
{
    written = 0;
    if (!systemId || !snapshots || capacity == 0) return Result::InvalidArgument;
    for (const auto& system : impl_->systems) {
        if (std::memcmp(systemId,system->id.data(),16)!=0) continue;
        if (first > system->live) return Result::InvalidArgument;
        const auto count = std::min(capacity,system->live-first);
        for (auto index=std::size_t{};index<count;++index) {
            const auto slot=system->activeIndices[first+index];
            snapshots[index]=system->particleData.snapshot(slot);
            snapshots[index].random=cpu_particle_detail::renderRandom(*system,slot);
            if (timings) timings[index]={system->particleData.age[slot],system->particleData.life[slot]};
            if (const auto* previous=cpu_particle_detail::renderPreviousFor(*system,slot,blend)) {
                cpu_particle_detail::blendSnapshot(*previous,slot,blend,snapshots[index]);
                if (timings) cpu_particle_detail::blendTiming(*previous,slot,blend,timings[index]);
            }
        }
        written=count;
        return Result::Ok;
    }
    return Result::InvalidHandle;
}

auto CpuParticleWorld::readRender(const std::uint8_t systemId[16], std::size_t first,
    RenderParticle* particles, std::size_t capacity, std::size_t& written,
    double* custom, std::size_t customStride, double blend) const noexcept -> Result
{
    written = 0;
    if (!systemId || !particles || capacity == 0 || (customStride && !custom)) return Result::InvalidArgument;
    for (const auto& system : impl_->systems) {
        if (std::memcmp(systemId, system->id.data(), 16) != 0) continue;
        if (first > system->live) return Result::InvalidArgument;
        const auto& data = system->particleData;
        const auto count = std::min(capacity, system->live - first);
        for (auto index = std::size_t{}; index < count; ++index) {
            const auto slot = system->activeIndices[first + index];
            auto& particle = particles[index];
            cpu_particle_detail::readRender(*system, slot, particle);
            for (auto lane = std::size_t{}; lane < customStride; ++lane)
                custom[index * customStride + lane] = lane < data.custom.size() ? data.custom[lane][slot] : 0.0;
            if (const auto* previous = cpu_particle_detail::renderPreviousFor(*system, slot, blend))
                cpu_particle_detail::blendRender(*system, *previous, slot, blend, particle);
        }
        written = count;
        return Result::Ok;
    }
    return Result::InvalidHandle;
}

auto CpuParticleWorld::readMaterial(const std::uint8_t systemId[16], std::size_t first,
    LiberaParticleMaterialValues* values, std::size_t capacity, std::size_t& written, const std::uint32_t* customSlots,
    double blend) const noexcept -> Result
{
    written = 0;
    if (!systemId || !values || capacity == 0)
    {
        return Result::InvalidArgument;
    }
    for (const auto& system : impl_->systems)
    {
        if (std::memcmp(systemId, system->id.data(), 16) != 0)
        {
            continue;
        }
        if (first > system->live)
        {
            return Result::InvalidArgument;
        }
        const auto count = std::min(capacity, system->live - first);
        for (auto i = std::size_t{}; i < count; ++i)
        {
            const auto slot = system->activeIndices[first + i];
            const auto& data = system->particleData;
            auto out = LiberaParticleMaterialValues{};
            out.standard[0] = data.life[slot] > 0 ? static_cast<float>(std::clamp(data.age[slot] / data.life[slot], 0.0, 1.0)) : 0;
            out.standard[1] = static_cast<float>(data.age[slot]);
            out.standard[2] = static_cast<float>(data.life[slot]);
            out.standard[3] = cpu_particle_detail::renderRandom(*system, slot);
            for (auto c = 0u; c < 4; ++c)
            {
                out.color[c] = static_cast<float>(data.color[c][slot]);
            }
            for (auto c = std::size_t{}; c < 16; ++c)
            {
                const auto source = customSlots ? customSlots[c] : c;
                if (source < data.custom.size()) out.custom[c] = static_cast<float>(data.custom[source][slot]);
            }
            if (const auto* previous = cpu_particle_detail::renderPreviousFor(*system, slot, blend))
                cpu_particle_detail::blendMaterial(*system, *previous, slot, blend, out);
            for (const auto& block : {std::pair{out.standard, 4u}, std::pair{out.color, 4u}, std::pair{out.custom, 16u}})
            {
                for (auto c = 0u; c < block.second; ++c)
                {
                    if (!std::isfinite(block.first[c]))
                    {
                        return Result::NonFinite;
                    }
                }
            }
            values[i] = out;
        }
        written = count;
        return Result::Ok;
    }
    return Result::InvalidHandle;
}

auto CpuParticleWorld::readMaterialCustom(const std::uint8_t systemId[16], std::size_t first,
    const std::uint32_t* slots, std::size_t slotCount, float* values,
    std::size_t capacity, std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!systemId || !slots || !values || slotCount == 0 || slotCount > 1000000 || capacity == 0 || capacity > SIZE_MAX / slotCount)
        return Result::InvalidArgument;
    for (const auto& system : impl_->systems)
    {
        if (std::memcmp(systemId, system->id.data(), 16) != 0) continue;
        if (first > system->live) return Result::InvalidArgument;
        const auto count = std::min(capacity, system->live - first);
        for (auto i = std::size_t{}; i < count; ++i)
            for (auto c = std::size_t{}; c < slotCount; ++c)
            {
                const auto source = slots[c];
                const auto& data = system->particleData;
                const auto value = source < data.custom.size() ? static_cast<float>(data.custom[source][system->activeIndices[first + i]]) : 0.0f;
                if (!std::isfinite(value)) return Result::NonFinite;
                values[i * slotCount + c] = value;
            }
        written = count;
        return Result::Ok;
    }
    return Result::InvalidHandle;
}

auto CpuParticleWorld::activeCount() const noexcept -> std::size_t
{
    auto count = std::size_t{};
    for (auto& system : impl_->systems)
    {
        count += system->live;
    }
    return count;
}
auto CpuParticleWorld::drainCount() const noexcept -> std::size_t
{
    auto count = std::size_t{};
    for (auto& system : impl_->systems)
    {
        if (!system->persistent) count += system->live;
    }
    return count;
}
auto CpuParticleWorld::longestRemainingLife() const noexcept -> double
{
    auto longest = 0.0;
    for (const auto& system : impl_->systems)
    {
        if (system->persistent || system->live == 0) continue;
        const auto& data = system->particleData;
        for (auto slot = std::size_t{}; slot < data.slots; ++slot)
        {
            if (data.active[slot]) longest = std::max(longest, static_cast<double>(data.life[slot]) - data.age[slot]);
        }
    }
    return longest;
}
auto CpuParticleWorld::holdsIdle(bool finishing) const noexcept -> bool
{
    for (auto& system : impl_->systems)
    {
        const auto waitsForTheEnd = finishing && system->program->staysAt >= 0; // #465: the end is what lets them go
        if (!system->persistent && system->live != 0 && !waitsForTheEnd) return true;
    }
    // #290 Event Points: readers see the events of this advance in the next one, where each can become particles.
    for (const auto& source : impl_->pointSets->sources)
    {
        if (source->events != 0 && !source->captured.empty()) return true;
    }
    return false;
}
auto CpuParticleWorld::usesProjectNode(std::uint8_t* typeId) const noexcept -> bool
{
    for (const auto& system : impl_->systems)
        if (system->projectNode)
        {
            if (typeId) std::copy_n(system->projectNodeType.data(), 16, typeId);
            return true;
        }
    return false;
}

auto CpuParticleWorld::lifetimeless() const noexcept -> bool
{
    for (auto& system : impl_->systems)
    {
        if (!system->persistent) return false;
    }
    return true;
}
auto CpuParticleWorld::canEmit() const noexcept -> bool
{
    for (auto& system : impl_->systems)
    {
        if ((system->burst != 0 && !system->burstDone) || system->rate > 0 ||
            (nonzero(system->emissionSource) && system->emissionCanContinue) || nonzero(system->rateSource))
        {
            return true;
        }
    }
    return false;
}
auto CpuParticleWorld::hasPendingRoutes() const noexcept -> bool
{
    for (auto& system : impl_->systems)
    {
        if (system->incomingCount != 0 || (system->queues && (system->queues->sent || system->queues->delivering)))
        {
            return true;
        }
    }
    return false;
}
void CpuParticleWorld::clear() noexcept
{
    for (auto& system : impl_->systems)
    {
        for (auto index = 0u; index < system->particleData.slots; ++index)
        {
            system->particleData.active[index] = false;
        }
        system->live = 0;
        system->incomingCount = 0;
        if (system->queues) system->queues->clear();
        system->eventPoints.clear();
    }
}
auto CpuParticleWorld::setQualityStops(const std::uint8_t systemId[16], std::uint8_t stoppedTiers) noexcept -> Result
{
    if (!systemId) return Result::InvalidArgument;
    for (auto& system : impl_->systems)
        if (std::memcmp(systemId, system->id.data(), 16) == 0)
        {
            system->stoppedTiers = static_cast<std::uint8_t>(stoppedTiers & 0x1fu);
            return Result::Ok;
        }
    return Result::InvalidArgument;
}

void CpuParticleWorld::setBudgetStopped(bool stopped) noexcept { impl_->budgetStopped = stopped; }

std::uint64_t CpuParticleWorld::liveParticles() const noexcept
{
    auto total = std::uint64_t{};
    for (const auto& system : impl_->systems) total += system->live;
    return total;
}

auto cpu_particle_detail::System::holdStopped(Instance& root, double time) noexcept -> Result
{
    if (!std::isfinite(time) || time < 0 || time < lastTime) return Result::InvalidArgument;
    if (!qualityStopped)
    {
        for (auto slot = 0u; slot < particleData.slots; ++slot)
        {
            if (!particleData.active[slot]) continue;
            particleData.active[slot] = false;
        }
        live = 0;
        remainder = 0;
        burstDone = true;
        incomingCount = 0;
        if (queues) queues->clear();
        eventPoints.clear();
        qualityStopped = true;
    }
    // The emitter's way ends here, too: the first step after the stop has no Emitter Delta. Else births that inherit the velocity
    // would fly away with all that the emitter went during the stop. No particle is left that the delta would have to move.
    if (emitterMotion) emitterMotion->started = false;
    if (birthSpread) birthSpread->track.started = false;
    // The clock and the emission total move on, so the first step after the stop is one frame long, not the stop.
    lastTime = time;
    if (nonzero(emissionSource))
    {
        auto values = std::array<double, 4>{};
        auto width = std::uint8_t{};
        if (root.valueComponents(emissionSource.data(), values.data(), width) == Result::Ok && emissionComponent < width &&
            std::isfinite(values[emissionComponent]) && values[emissionComponent] >= lastTotal)
            lastTotal = values[emissionComponent];
    }
    return Result::Ok;
}

bool CpuParticleWorld::supportsPoolReuse() const noexcept
{
    return true;
}
bool CpuParticleWorld::usesDescriptor(const CustomNodeDescriptor &descriptor) const noexcept
{
    for (const auto &system : impl_->systems)
    {
        for (const auto &stage : system->program->stages)
        {
            for (const auto &binding : stage.bindings)
            {
                if (binding.descriptor && sameCustomNodeDescriptor(*binding.descriptor, descriptor))
                {
                    return true;
                }
            }
        }
    }
    return false;
}
std::size_t CpuParticleWorld::reservedCapacity() const noexcept
{
    auto total = std::size_t{};
    for (const auto& system : impl_->systems) { total += system->capacity; }
    return total;
}
void CpuParticleWorld::setInstanceSeed(std::uint32_t seed, const std::vector<SystemSeed>& systems, const math::DrawnSeeds& drawn) noexcept
{
    for (auto& system : impl_->systems)
        system->seed = math::instanceSystemSeed(system->authoredSeed,
            math::receivedSeed(seedSourceOf(systems, system->id), seed, drawn));
}

auto cpu_particle_detail::System::restart() noexcept -> Result
{
    std::fill_n(particleData.active.values, particleData.slots, std::uint8_t{});
    for (auto& chunk : slotChunks)
        for (auto* stageVms : chunk.vms)
            for (auto index = 0u; stageVms && index < kLbSlotChunk; ++index)
                if (const auto status = stageVms[index].deinitialize(); status != Result::Ok) return status;
    static_cast<SystemRun&>(*this) = {};
    for (auto stage = 0u; stage < 2; ++stage) stages[stage].batched = plan(stage).enabled;
    setCurrent(UINT32_MAX);
    std::fill(boundInputs.begin(), boundInputs.end(), std::array<double, 4>{});
    eventPoints.clear();
    if (queues) queues->clear();
    if (emitterMotion) *emitterMotion = {};
    if (birthSpread) static_cast<BirthSpreadRun&>(*birthSpread) = {};
    if (drawRows) drawRows->matrix = world_field::kLbIdentity;
    if (fieldSpace) *fieldSpace = {};
    renderPrevious.reset(); // #250: ids restart, so a previous step could name a new particle
    // Spawn IDs restart at 1, so the Break lineage must restart too.
    if (pathIndex) pathIndex->resetLineage();
    // Constraint links name spawn ids: a new particle 2 has no link of the old one.
    if (constraints)
        for (auto& card : constraints->cards) card.core.restart();
    return Result::Ok;
}
// The world as `make` leaves it, but for its room, what the host set (setQualityStops, rehearse, useEmitterJump, usePointSetMeshes)
// and the messages that its author has had.
Result CpuParticleWorld::resetForPoolReuse() noexcept
{
    if (!supportsPoolReuse()) return Result::UnsupportedBinary;
    static_cast<CpuParticleWorldRun&>(*impl_) = {};
    for (auto& field : impl_->worldFields)
    {
        field.play = {};
        field.waiting = !field.live.empty();
    }
    // The Point Sets start over too: the events counted so far (#152: the emission totals restart), the points particles
    // and topologies filled, and what a Constraint held (#193).
    if (impl_->hasPointSets)
    {
        try
        {
            if (const auto status = impl_->pointSets->restart(); status != Result::Ok) return status;
            if (impl_->pointSets->gpu) impl_->rebuildGpuData();
        }
        catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    }
    for (auto& system : impl_->systems)
        if (const auto status = system->restart(); status != Result::Ok) return status;
    setInstanceSeed(0);
    return Result::Ok;
}

}
