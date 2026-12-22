#include "LbCpuParticlesInternal.h"
#include "../Host/LbCostTiming.h"
#include "../Host/LbPhaseTimers.h"
#include "../Math/LbRandomMath.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

namespace liberafx {
using namespace cpu_particle_detail;

CpuParticleWorld::CpuParticleWorld(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

bool CpuParticleWorld::usesWorldFields() const noexcept { return impl_->usesWorldFields; }
bool CpuParticleWorld::usesSceneDepth() const noexcept { return impl_->usesSceneDepth; }

bool CpuParticleWorld::publishesFields(double time) const noexcept
{
    return std::any_of(impl_->worldFields.begin(), impl_->worldFields.end(), [&](const auto& field) {
        // A Local Field (#120) is read only inside the effect, so it never keeps an idle effect alive.
        return field.kind == world_field::Kind::PublishAttractor && !field.local && world_field::timeScale(field, time) > 0;
    });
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
void CpuParticleWorld::captureWorldFields(world_field::Frame& frame, std::uintptr_t instance, double time,
    const std::vector<double>* scopeTimes, const double* fieldWorld)
{
    // #144 stage 5: effect space -> the frame's Field space (O - F), folded into every placement in double.
    auto world = world_field::kLbIdentity;
    if (fieldWorld) std::copy_n(fieldWorld, 16, world.data());
    const auto pointSetPlacement = world_field::multiply(world, impl_->pointSets.placement);
    // #153: the points go straight into the frame's recycled source buffers (Frame::beginSource), which grow to the
    // largest source once and are reused; no per-world staging copy sized to the system's capacity.
    for (const auto& system : impl_->systems)
    {
        if (system->tags.empty()) continue;
        auto& source = frame.beginSource(instance, reinterpret_cast<std::uintptr_t>(system.get()), system->tags);
        auto& points = source.points;
        auto& ids = source.ids;
        auto& colors = source.colors;
        reserveGrowing(points, system->live * 3);
        reserveGrowing(ids, system->live);
        reserveGrowing(colors, system->live);
        const auto slots = std::min<std::size_t>(system->capacity, system->particleData.active.size());
        const auto placement = world_field::multiply(world, system->drawMatrix);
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
    if (impl_->hasPointSets && std::any_of(impl_->pointSets.sources.begin(), impl_->pointSets.sources.end(),
            [](const auto& source) { return !source->tags.empty(); }))
    {
        if (impl_->pointSets.refresh(time) == Result::Ok)
            for (const auto& source : impl_->pointSets.sources)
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
                for (auto index = 0u; index < count; ++index)
                {
                    double position[4];
                    if (source->set->read({0, point_set::Domain::Point, index, 0, 0}, 0, position) != Result::Ok) continue;
                    double placedPosition[3];
                    world_field::transformPoint(pointSetPlacement, position, placedPosition);
                    points.insert(points.end(), placedPosition, placedPosition + 3);
                    // Topology Points skip one id between strips, so a ribbon read (a Derived Field) never joins two lines.
                    const auto strip = source->topology && index < source->topologyVertices.size()
                        ? static_cast<std::uint64_t>(source->topologyVertices[index].uv2[1]) : 0;
                    ids.push_back(std::uint64_t{index} + 1 + strip);
                    double color[4] = {1, 1, 1, 1};
                    source->set->read({0, point_set::Domain::Point, index, 0, 0}, 5, color);
                    colors.push_back(world_field::packColor(color));
                }
            }
    }
    // Going back in time (restart, seek) lets a Burst send its impulse again.
    if (time < impl_->lastCaptureTime || impl_->burstSent.size() != impl_->worldFields.size())
        impl_->burstSent.assign(impl_->worldFields.size(), 0);
    impl_->lastCaptureTime = time;
    for (std::size_t index = 0; index < impl_->worldFields.size(); ++index)
    {
        const auto& field = impl_->worldFields[index];
        if (field.kind != world_field::Kind::PublishAttractor) continue;
        // A Local Primitive Field (#120) lives on its owner scope's age; one this scope cannot read is not made.
        auto at = time;
        if (field.local && field.localDepth != 0)
        {
            if (field.localDepth == world_field::kLbLocalHidden || !scopeTimes || field.localDepth >= scopeTimes->size()) continue;
            at = (*scopeTimes)[field.localDepth];
        }
        const auto first = field.physics && field.timeShape == world_field::TimeShape::Burst && !impl_->burstSent[index] &&
            world_field::timeScale(field, at) > 0;
        if (first) impl_->burstSent[index] = 1;
        frame.addAttractor(instance, field, world, at, first);
    }
}

// Owner thread: resolve this world's Field definitions against the frame and
// let every system sample them during the next advance. A null frame unbinds.
// Bindings resolve once in effect world; each system samples them through its own Draw Matrix (#92).
// The GPU block keeps an identity header: engines set each GPU consumer's matrix (LbWorldFieldPack.h).
void CpuParticleWorld::bindWorldFields(world_field::Frame* frame, std::uintptr_t instance, double time,
    const double* fieldWorld)
{
    auto world = world_field::kLbIdentity;
    if (fieldWorld) std::copy_n(fieldWorld, 16, world.data());
    const world_field::View* view = nullptr;
    impl_->pointSets.fieldBindings = nullptr;
    if (frame && !impl_->worldFields.empty())
    {
        impl_->fieldMemory.resize(impl_->worldFields.size());
        view = frame->bind(this, instance, impl_->worldFields, world, time, &impl_->fieldMemory);
        // #128: count every bind that left sources out; truncation is never silent.
        if (view && view->bindings)
            for (const auto& binding : *view->bindings)
                if (binding.truncated)
                    ++(binding.kind == world_field::Kind::Gather ? impl_->particleFieldTruncations : impl_->fieldTruncations);
        if (impl_->gpuFields)
        {
            world_field::pack(*view, impl_->gpuFieldPack);
            impl_->rebuildGpuData();
        }
    }
    if (view)
    {
        // #193 Constrain Points' Field reads where the points are in the world.
        impl_->pointSets.fieldBindings = view->bindings;
        impl_->pointSets.fieldWorld = world;
    }
    for (auto& system : impl_->systems)
    {
        // #175: Collide Scene Depth reads the frame's scene depth through its own space (Draw Matrix included).
        system->sceneDepth = nullptr;
        if (frame && system->usesSceneDepth && frame->sceneDepth())
        {
            system->sceneWorld = world_field::multiply(world, system->drawMatrix);
            if (world_field::invert(system->sceneWorld, system->sceneInverse)) system->sceneDepth = frame->sceneDepth();
        }
        if (!view) { system->worldView = nullptr; continue; }
        system->ownView.bindings = view->bindings;
        system->ownView.world = world_field::multiply(world, system->drawMatrix);
        if (!world_field::invert(system->ownView.world, system->ownView.inverse))
        {
            // A degenerate Draw Matrix (zero scale) cannot map world back: sample in effect world.
            system->ownView.world = world;
            if (!world_field::invert(world, system->ownView.inverse)) system->ownView.world = system->ownView.inverse = world_field::kLbIdentity;
        }
        system->worldView = &system->ownView;
    }
}
Result CpuParticleWorld::readBrokenLinks(const std::uint8_t system[16], std::int64_t field, std::vector<std::uint64_t>& pairs) const noexcept
{
    pairs.clear();
    try
    {
        if (field >= 0)
        {
            const auto set = static_cast<std::size_t>(field) - kLbPointSetTopologySource;
            if (static_cast<std::size_t>(field) < kLbPointSetTopologySource || set >= impl_->pointSets.sources.size()) return Result::InvalidArgument;
            if (const auto& constrained = impl_->pointSets.sources[set]->constrained) constrained->readBrokenLinks(pairs);
            return Result::Ok;
        }
        if (!system) return Result::InvalidArgument;
        for (const auto& item : impl_->systems)
            if (std::equal(item->id.begin(), item->id.end(), system))
            {
                if (item->constraints.used) item->constraints.core.brokenLinks(pairs);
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
        if (index >= impl_->pointSets.sources.size()) return Result::InvalidArgument;
        const auto set = impl_->pointSets.sources[index]->set;
        if (!set) return Result::Ok;
        // #193 Shared Points that a Constraint owns: only the points that exist, chain after chain (the id's high word is
        // the chain). Without a Constraint the points of every source are one strip, in the order of their slots.
        const auto* chains = impl_->pointSets.sources[index]->constrained ? set->chains() : nullptr;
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
        for (auto axis = 0; axis < 3; ++axis) out.position[axis] = static_cast<float>(memory.capturedPoints[index * 3 + axis]);
        for (auto& channel : out.color) channel = 1;
        out.size[0] = out.size[1] = 1;
        if (timings) timings[written] = {memory.time - memory.capturedAt[index], 0};
    }
    return Result::Ok;
}

Result CpuParticleWorld::sampleWorldField(world_field::Frame& frame, std::uintptr_t instance, double time, std::size_t field,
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

void CpuParticleWorld::usePointSetMeshes(const std::shared_ptr<const PointSetMeshes>* slot) noexcept { impl_->pointSets.meshes = slot; }

std::vector<std::string> CpuParticleWorld::pointSetMeshIdentities() const
{
    auto identities = std::vector<std::string>{};
    for (const auto& source : impl_->pointSets.sources)
        if (source->engineMesh && !source->external) identities.push_back(source->meshIdentity);
    return identities;
}

std::vector<std::string> CpuParticleWorld::pointSetTextureIdentities() const
{
    auto identities = std::vector<std::string>{};
    for (const auto& source : impl_->pointSets.sources)
        if (source->rule)
            for (auto& identity : point_rule::textureIdentities(*source->rule))
                if (std::find(identities.begin(), identities.end(), identity) == identities.end()) identities.push_back(std::move(identity));
    return identities;
}

std::vector<PointSetCurveSlot> CpuParticleWorld::pointSetCurveSlots() const
{
    auto slots = std::vector<PointSetCurveSlot>{};
    for (const auto& source : impl_->pointSets.sources)
        if (source->external == 1 && std::none_of(slots.begin(), slots.end(), [&](const auto& slot) { return slot.name == source->slot; }))
            slots.push_back({source->slot, source->slotCount});
    return slots;
}

std::vector<shared_points::Read> CpuParticleWorld::sharedPointReads() const
{
    auto reads = std::vector<shared_points::Read>{};
    for (const auto& source : impl_->pointSets.sources)
        if (source->external == 3 &&
            std::none_of(reads.begin(), reads.end(), [&](const auto& read) { return read.key == source->meshIdentity; }))
            reads.push_back({source->meshIdentity, source->sharedNames, source->sharedAttributes});
    return reads;
}

std::vector<std::string> CpuParticleWorld::pointSetPointSlots() const
{
    auto slots = std::vector<std::string>{};
    for (const auto& source : impl_->pointSets.sources)
        if (source->external == 2 && std::find(slots.begin(), slots.end(), source->slot) == slots.end()) slots.push_back(source->slot);
    return slots;
}

auto CpuParticleWorld::freezePointSet(std::size_t index, std::vector<float>& points, std::vector<std::uint32_t>& indices,
    std::uint8_t& primitive) const -> Result
{
    if (index >= impl_->pointSets.sources.size()) return Result::InvalidArgument;
    const auto& set = impl_->pointSets.sources[index]->set;
    if (!set) return Result::NotReady;
    return point_set::freeze(*set, points, indices, primitive);
}

auto CpuParticleWorld::pointSet(std::size_t index, point_set::PointSet& out) const noexcept -> Result
{
    if (index >= impl_->pointSets.sources.size()) return Result::InvalidArgument;
    const auto& set = impl_->pointSets.sources[index]->set;
    if (!set || set->count(point_set::Domain::Point) == 0) return Result::NotReady;
    out = *set;
    return Result::Ok;
}

std::vector<std::string> CpuParticleWorld::pointSetSkinnedMeshIdentities() const
{
    auto identities = std::vector<std::string>{};
    for (const auto& source : impl_->pointSets.sources)
        if (source->skinned) identities.push_back(source->meshIdentity);
    return identities;
}

CpuParticleWorld::~CpuParticleWorld() = default;

auto CpuParticleWorld::create(const std::uint8_t* payload, std::size_t bytes,
    const CustomNodeDescriptor* registry, std::size_t registryCount,
    std::unique_ptr<CpuParticleWorld>& out, bool enableBatching) noexcept -> Result
{
    if ((!payload && bytes != 0) || (!registry && registryCount != 0))
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto impl = std::make_unique<Impl>();
        if (bytes != 0)
        {
            auto result = parse(payload, bytes, impl->systems, &impl->worldFields, &impl->pointSetTableBytes);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        if (const auto result = impl->pointSets.load(impl->pointSetTableBytes); result != Result::Ok) return result;
        impl->hasPointSets = !impl->pointSets.sources.empty();
        // #153: the counts the root reads (Instance::setPointSetCounts keeps a pointer), sized once to the sources.
        {
            const auto values = std::min<std::size_t>(impl->pointSets.sources.size() * 2, Instance::kMaxPointSetCounts);
            impl->pointSets.counts.assign(values, 0);
            impl->pointSets.eventTotals.assign(values / 2, 0.0);
        }
        // Particle Points and particle Topology Points name a CPU system of this scope.
        for (const auto& source : impl->pointSets.sources)
            if ((source->particles || (source->topology && source->topologyKind == 0)) && std::none_of(impl->systems.begin(), impl->systems.end(),
                    [&](const auto& system) { return system->id == source->system; }))
                return Result::InvalidBinary;
        // #152 Event Points: the system records the kinds its sources read, at most kLbMaxEventPoints an advance.
        for (const auto& source : impl->pointSets.sources)
            if (source->particles && source->events != 0)
                for (auto& system : impl->systems)
                    if (system->id == source->system)
                    {
                        system->eventPointKinds |= source->events;
                        system->eventPoints.reserve(kLbMaxEventPoints);
                    }
        // Field Topology Points read a remembering Field of the table.
        for (const auto& source : impl->pointSets.sources)
            if (source->topology && source->topologyKind == 1 &&
                (source->topologyIndex >= impl->worldFields.size() || !impl->worldFields[source->topologyIndex].memory))
                return Result::InvalidBinary;
        for (auto& system : impl->systems)
        {
            if (impl->hasPointSets) system->pointSets = &impl->pointSets;
            auto result = system->initialize(registry, registryCount, enableBatching);
            if (result != Result::Ok)
            {
                return result;
            }
            for (auto& callback : system->callbacks)
            {
                if (callback.operation != 0x36 && callback.operation != 0x37)
                {
                    continue;
                }
                auto descriptor = CustomNodeDescriptor{};
                std::copy(callback.node.begin(), callback.node.end(), descriptor.typeId);
                descriptor.abiVersion = 1;
                descriptor.execution = CustomExecution::Signal;
                if (callback.operation == 0x37)
                {
                    descriptor.inputCount = 1;
                    descriptor.inputTypes[0] = 1;
                }
                descriptor.branchCount = 1;
                descriptor.function = System::invoke;
                descriptor.context = &callback;
                impl->signals.push_back(descriptor);
            }
        }
        for (auto& system : impl->systems)
        {
            system->worldFields = &impl->worldFields;
            impl->usesWorldFields |= system->usesWorldField || !system->tags.empty();
            impl->usesSceneDepth |= system->usesSceneDepth;
        }
        impl->usesWorldFields |= !impl->worldFields.empty();
        for (const auto& field : impl->worldFields) impl->gpuFields |= field.gpu;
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
auto CpuParticleWorld::publishPointSetCounts(Instance& root) noexcept -> Result
{
    if (!impl_->hasPointSets)
    {
        root.setPointSetCounts(nullptr, 0);
        return Result::Ok;
    }
    auto& library = impl_->pointSets;
    try
    {
        // Engine meshes arrive between steps; refresh at the last time only swaps in new host meshes.
        if (library.lastTime >= 0)
            if (const auto result = library.refresh(library.lastTime); result != Result::Ok) return result;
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

auto CpuParticleWorld::prepare(Instance& root) noexcept -> Result
{
    if (const auto result = publishPointSetCounts(root); result != Result::Ok) return result;
    for (auto& system : impl_->systems)
    {
        system->pending.swap(system->delivery);
        system->deliveryCount = system->pendingCount;
        system->pendingCount = 0;
        for (auto index = std::size_t{}; index < system->deliveryCount; ++index)
        {
            const auto& message = system->delivery[index];
            if (message.event.kind != 1 || !nonzero(message.target))
            {
                continue;
            }
            // Explicit LastById only. A later/higher ID wins, never slot order.
            auto selected = &message;
            for (auto candidate = std::size_t{}; candidate < system->deliveryCount; ++candidate)
            {
                const auto& other = system->delivery[candidate];
                if (other.event.kind == 1 && other.target == message.target &&
                    other.event.particleId > selected->event.particleId)
                {
                    selected = &other;
                }
            }
            if (selected != &message)
            {
                continue;
            }
            for (auto lane = 0u; lane < message.event.width; ++lane)
            {
                auto result = root.setUnconnectedParameter(message.target.data(), 0, static_cast<std::uint8_t>(lane),
                    message.event.values[lane]);
                if (result != Result::Ok)
                {
                    return result;
                }
            }
        }
    }
    return Result::Ok;
}
auto CpuParticleWorld::deliverSignals(Instance& root, double time, std::size_t budget) noexcept -> Result
{
    for (auto& system : impl_->systems)
    {
        for (auto index = std::size_t{}; index < system->deliveryCount; ++index)
        {
            const auto& message = system->delivery[index];
            if (message.event.kind == 2 && nonzero(message.target))
            {
                auto result = root.dispatchSignal(message.target.data(), time, budget);
                if (result != Result::Ok)
                {
                    return result;
                }
            }
        }
        system->deliveryCount = 0;
    }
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
    if (impl_->lifecycleJournalsEnabled)
    {
        for (const auto& system : impl_->systems)
        {
            const auto& journal = system->lifecycleJournal;
            if (journal.enabled && journal.failure != Result::Ok)
            {
                return journal.failure;
            }
        }
    }
    impl_->lifecycleConfigurationOpen = false;
    const auto invalidateJournals = [&](Result reason) noexcept
    {
        if (impl_->lifecycleJournalsEnabled)
        {
            for (auto& system : impl_->systems)
            {
                system->lifecycleJournal.invalidate(reason);
            }
        }
    };
    // #231: the quality tier a Stop row is decided by (not provided: High, as the Scalability nodes read it).
    const auto tier = quality.availability == HostQualityAvailability::Known
        ? std::min<std::uint32_t>(static_cast<std::uint32_t>(quality.tier), 4u) : 2u;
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
        if (emitting && system->warmupRemaining > 0)
        {
            constexpr double kWarmupStep = 1.0 / 60.0;
            double simTime = 0;
            while (system->warmupRemaining > 0)
            {
                const double dt = std::min(kWarmupStep, system->warmupRemaining);
                simTime += dt;
                system->warmupRemaining -= dt;
                system->frameDelta = dt;
                system->realTime = simTime;
                system->realDelta = dt;
                auto warmupResult = system->tick(root, simTime, true, quality);
                if (warmupResult != Result::Ok)
                {
                    system->failure = warmupResult;
                    invalidateJournals(warmupResult);
                    return warmupResult;
                }
            }
            system->lastTime = 0;
        }
        system->frameDelta = frameDelta;
        system->realTime = root.realEffectTime();
        system->realDelta = root.realFrameDelta();
        auto result = system->tick(root, time, emitting, quality);
        if (result != Result::Ok)
        {
            system->failure = result;
            invalidateJournals(result);
            return result;
        }
    }
    // #271: the Point Set part counts as Field/Topology, not Particles.
    const auto pointSetCost = cost_timing::Scope{cost_timing::Section::FieldTopology};
    // Tagged Point Sets publish through the Owner Matrix as of this advance (identity when unreadable).
    if (impl_->pointSets.placed)
    {
        auto matrix = world_field::kLbIdentity;
        auto valid = true;
        for (auto row = 0u; row < 4 && valid; ++row)
        {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            valid = root.valueComponents(impl_->pointSets.placementRows[row].data(), values.data(), width) == Result::Ok && width == 4;
            for (auto col = 0u; valid && col < 4; ++col)
            {
                valid = std::isfinite(values[col]);
                matrix[row * 4 + col] = values[col];
            }
        }
        impl_->pointSets.placement = valid ? matrix : world_field::kLbIdentity;
    }
    // Particle Points: the systems' particles after this advance, read by the next one.
    if (impl_->pointSets.hasParticles)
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
            if (const auto result = impl_->pointSets.refresh(time); result != Result::Ok) return result;
            // #193 Constrain Points, before the topologies: they join the constrained points (and give next advance's links).
            if (impl_->pointSets.hasConstrained)
                if (const auto result = impl_->pointSets.constrain(time); result != Result::Ok) return result;
            if (impl_->pointSets.hasTopologies)
                if (const auto result = impl_->buildPointSetTopologies(*this, time); result != Result::Ok) return result;
            if (impl_->pointSets.gpu && impl_->pointSets.revision != impl_->packedPointSetRevision) impl_->rebuildGpuData();
            else if (impl_->pointSets.gpu && impl_->pointSets.poseRevision != impl_->packedPoseRevision) impl_->patchGpuPoses();
        }
        catch (const std::bad_alloc&) { return Result::InsufficientWork; }
        if (const auto result = publishPointSetCounts(root); result != Result::Ok) return result;
    }
    if (impl_->lifecycleJournalsEnabled)
    {
        for (const auto& system : impl_->systems)
        {
            const auto& journal = system->lifecycleJournal;
            if (journal.enabled && journal.failure != Result::Ok)
            {
                const auto result = journal.failure;
                invalidateJournals(result);
                return result;
            }
        }
        for (auto& system : impl_->systems)
        {
            auto& journal = system->lifecycleJournal;
            if (journal.enabled)
            {
                journal.committed = journal.used;
            }
        }
    }
    return Result::Ok;
}
auto CpuParticleWorld::enableLifecycleJournal(const std::uint8_t systemId[16],
    std::size_t capacity) noexcept -> Result
{
    if (!systemId)
    {
        return Result::InvalidArgument;
    }
    if (!impl_->lifecycleConfigurationOpen)
    {
        return Result::NotReady;
    }
    for (auto& system : impl_->systems)
    {
        if (std::memcmp(systemId, system->id.data(), 16) != 0)
        {
            continue;
        }
        auto& journal = system->lifecycleJournal;
        if (journal.enabled)
        {
            return Result::InvalidArgument;
        }
        try
        {
            if (capacity > journal.events.capacity())
            {
                auto storage = std::vector<CpuParticleLifecycleEvent>(capacity);
                journal.events.swap(storage);
            }
            else
            {
                journal.events.resize(capacity);
            }
            journal.committed = journal.used = 0;
            journal.failure = Result::Ok;
            journal.enabled = true;
            impl_->lifecycleJournalsEnabled = true;
            return Result::Ok;
        }
        catch (...)
        {
            return Result::InsufficientWork;
        }
    }
    return Result::InvalidHandle;
}
auto CpuParticleWorld::enableAllLifecycleJournals(std::size_t capacity) noexcept -> Result
{
    if (!impl_->lifecycleConfigurationOpen)
    {
        return Result::NotReady;
    }
    auto needsAllocation = false;
    for (const auto& system : impl_->systems)
    {
        const auto& journal = system->lifecycleJournal;
        if (journal.enabled)
        {
            return Result::InvalidArgument;
        }
        needsAllocation = needsAllocation || capacity > journal.events.capacity();
    }
    try
    {
        // Stage every required allocation before changing any journal. The
        // retained-capacity path does not even allocate this staging table.
        auto replacements = std::vector<std::vector<CpuParticleLifecycleEvent>>{};
        if (needsAllocation)
        {
            replacements.resize(impl_->systems.size());
            for (auto index = std::size_t{}; index < impl_->systems.size(); ++index)
            {
                if (capacity > impl_->systems[index]->lifecycleJournal.events.capacity())
                {
                    replacements[index].resize(capacity);
                }
            }
        }
        for (auto index = std::size_t{}; index < impl_->systems.size(); ++index)
        {
            auto& journal = impl_->systems[index]->lifecycleJournal;
            if (capacity > journal.events.capacity())
            {
                journal.events.swap(replacements[index]);
            }
            else
            {
                journal.events.resize(capacity);
            }
            journal.committed = journal.used = 0;
            journal.failure = Result::Ok;
            journal.enabled = true;
        }
        impl_->lifecycleJournalsEnabled = !impl_->systems.empty();
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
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
    total.events += impl_->pointSets.droppedEvents;
    return total;
}
auto CpuParticleWorld::lifecycleJournalsStatus() const noexcept -> Result
{
    // Report any latched failure before a missing subscription.
    for (const auto& system : impl_->systems)
    {
        const auto& journal = system->lifecycleJournal;
        if (journal.enabled && journal.failure != Result::Ok)
        {
            return journal.failure;
        }
    }
    for (const auto& system : impl_->systems)
    {
        if (!system->lifecycleJournal.enabled)
        {
            return Result::NotReady;
        }
    }
    return Result::Ok;
}
auto CpuParticleWorld::lifecycleJournalsPending(bool& pending) const noexcept -> Result
{
    pending = false;
    const auto status = lifecycleJournalsStatus();
    if (status != Result::Ok)
    {
        return status;
    }
    auto anyPending = false;
    for (const auto& system : impl_->systems)
    {
        const auto& journal = system->lifecycleJournal;
        if (journal.used != journal.committed)
        {
            return Result::NotReady;
        }
        anyPending = anyPending || journal.committed != 0;
    }
    pending = anyPending;
    return Result::Ok;
}
auto CpuParticleWorld::lifecycleJournalStatus(const std::uint8_t systemId[16],
    std::size_t& pending) const noexcept -> Result
{
    pending = 0;
    if (!systemId)
    {
        return Result::InvalidArgument;
    }
    for (const auto& system : impl_->systems)
    {
        if (std::memcmp(systemId, system->id.data(), 16) != 0)
        {
            continue;
        }
        const auto& journal = system->lifecycleJournal;
        if (!journal.enabled)
        {
            return Result::NotReady;
        }
        if (journal.failure != Result::Ok)
        {
            return journal.failure;
        }
        pending = journal.committed;
        return Result::Ok;
    }
    return Result::InvalidHandle;
}
auto CpuParticleWorld::drainLifecycleJournal(const std::uint8_t systemId[16],
    CpuParticleLifecycleEvent* events, std::size_t capacity, std::size_t& written) noexcept -> Result
{
    written = 0;
    if (!systemId || (capacity && !events))
    {
        return Result::InvalidArgument;
    }
    for (auto& system : impl_->systems)
    {
        if (std::memcmp(systemId, system->id.data(), 16) != 0)
        {
            continue;
        }
        auto& journal = system->lifecycleJournal;
        if (!journal.enabled)
        {
            return Result::NotReady;
        }
        if (journal.failure != Result::Ok)
        {
            return journal.failure;
        }
        if (capacity < journal.committed)
        {
            return Result::InsufficientWork;
        }
        if (journal.committed)
        {
            std::copy_n(journal.events.data(), journal.committed, events);
        }
        written = journal.committed;
        journal.committed = journal.used = 0;
        return Result::Ok;
    }
    return Result::InvalidHandle;
}
auto CpuParticleWorld::queueSignal(const std::uint8_t nodeId[16]) noexcept -> Result
{
    if (!nodeId)
    {
        return Result::InvalidArgument;
    }
    for (auto& system : impl_->systems)
    {
        for (const auto& callback : system->callbacks)
        {
            if (callback.operation != 0x36 ||
                std::memcmp(callback.node.data(), nodeId, 16) != 0)
            {
                continue;
            }
            if (system->incomingCount == system->incoming.size())
            {
                ++system->droppedSignals; // #109: a full signal queue drops and counts the signal.
                continue;
            }
            system->incoming[system->incomingCount++] =
                {callback.node, callback.stage};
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
            for (auto lane = 0u; lane < 3; ++lane) {
                particle.position[lane] = data.position[lane][slot];
                particle.velocity[lane] = data.velocity[lane][slot];
            }
            for (auto lane = 0u; lane < 4; ++lane) particle.color[lane] = data.color[lane][slot];
            for (auto lane = 0u; lane < 2; ++lane) particle.size[lane] = data.size[lane][slot];
            particle.age = data.age[slot];
            particle.life = data.life[slot];
            particle.id = data.id[slot];
            // #127: Rotation and Orientation live in custom channels only when a stage uses them.
            particle.rotation = system->rotationChannel != System::kNoRenderChannel ?
                data.custom[system->rotationChannel][slot] : 0.0;
            for (auto lane = 0u; lane < 4; ++lane)
                particle.orientation[lane] = system->orientationChannel != System::kNoRenderChannel ?
                    data.custom[system->orientationChannel + lane][slot] : lane == 3 ? 1.0 : 0.0;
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

auto CpuParticleWorld::topologySnapshot(const std::uint8_t systemId[16],
    const topology::NodeRef& identity, topology::Node* nodes, std::size_t capacity,
    std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!systemId || !identity.scope || !identity.generation || identity.particle != 0 ||
        std::memcmp(systemId, identity.system, 16) != 0 || (capacity && !nodes))
    {
        return Result::InvalidArgument;
    }
    for (const auto& system : impl_->systems)
    {
        if (std::memcmp(systemId, system->id.data(), 16) != 0)
        {
            continue;
        }
        if (capacity < system->live)
        {
            return Result::InsufficientWork;
        }
        auto sorted = true;
        for (auto index = std::size_t{}; index < system->live; ++index)
        {
            const auto slot = system->activeIndices[index];
            const auto particleId = system->particleData.id[slot];
            if (!particleId || particleId > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
            {
                return Result::InvalidHandle;
            }
            auto node = topology::Node{};
            node.ref = identity;
            node.ref.particle = particleId;
            node.order = static_cast<std::int64_t>(particleId);
            for (auto axis = 0u; axis < 3; ++axis)
            {
                const auto position = system->particleData.position[axis][slot];
                if (!std::isfinite(position))
                {
                    return Result::NonFinite;
                }
                node.position[axis] = position;
            }
            if (index && nodes[index - 1].ref.particle > particleId)
            {
                sorted = false;
            }
            nodes[index] = node;
        }
        if (!sorted)
        {
            std::sort(nodes, nodes + system->live, [](const auto& a, const auto& b) {
                return a.ref.particle < b.ref.particle;
            });
        }
        auto result = topology::validateNodes(nodes, system->live);
        if (result != Result::Ok)
        {
            return result;
        }
        written = system->live;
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
            out.standard[3] = gpu_point_set::particleRandom(particleSeed(system->seed, data.id[slot])); // #213: as on the GPU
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

auto CpuParticleWorld::popEvent(CpuParticleEvent& out) noexcept -> bool
{
    for (auto& system : impl_->systems)
    {
        if (system->eventCount != 0)
        {
            out = system->events[system->eventHead];
            system->eventHead = (system->eventHead + 1) % system->events.size();
            --system->eventCount;
            return true;
        }
    }
    return false;
}
auto CpuParticleWorld::pendingEventCount() const noexcept -> std::size_t
{
    auto count = std::size_t{};
    for (const auto& system : impl_->systems)
    {
        count += system->eventCount;
    }
    return count;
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
        for (auto slot = std::size_t{}; slot < data.active.size(); ++slot)
        {
            if (data.active[slot]) longest = std::max(longest, static_cast<double>(data.life[slot]) - data.age[slot]);
        }
    }
    return longest;
}
auto CpuParticleWorld::holdsIdle() const noexcept -> bool
{
    for (auto& system : impl_->systems)
    {
        if (!system->persistent && system->live != 0) return true;
    }
    // #290 Event Points: readers see the events of this advance in the next one, where each can become particles.
    for (const auto& source : impl_->pointSets.sources)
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
        if (system->burst != 0 || system->rate > 0 ||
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
        if (system->pendingCount != 0 || system->deliveryCount != 0 || system->incomingCount != 0)
        {
            return true;
        }
    }
    return false;
}
void CpuParticleWorld::clear() noexcept
{
    impl_->lifecycleConfigurationOpen = false;
    for (auto& system : impl_->systems)
    {
        system->lifecycleJournal.invalidate(Result::NotReady);
        for (auto index = 0u; index < system->particleData.slots; ++index)
        {
            system->particleData.active[index] = false;
        }
        system->live = 0;
        system->warmupRemaining = system->warmupTime;
        system->incomingCount = 0;
        system->pendingCount = 0;
        system->deliveryCount = 0;
        system->eventHead = 0;
        system->eventCount = 0;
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
            lifecycleJournal.record(CpuParticleLifecycleKind::Death, particleData, slot);
            particleData.active[slot] = false;
        }
        live = 0;
        remainder = 0;
        burst = triggeredBurst = 0;
        warmupRemaining = 0;
        incomingCount = pendingCount = deliveryCount = 0;
        eventHead = eventCount = 0;
        eventPoints.clear();
        qualityStopped = true;
    }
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
        for (const auto &stage : system->stages)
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
void CpuParticleWorld::setInstanceSeed(std::uint32_t seed) noexcept
{
    for (auto& system : impl_->systems) system->seed = math::instanceSystemSeed(system->authoredSeed, seed);
}

Result CpuParticleWorld::resetForPoolReuse() noexcept
{
    if (!supportsPoolReuse()) return Result::UnsupportedBinary;
    clear();
    impl_->budgetStopped = false; // #233
    // The Point Sets start over too: the events counted so far (#152: the emission totals restart), the points particles
    // and topologies filled, and what a Constraint held (#193).
    if (impl_->hasPointSets)
    {
        try
        {
            if (const auto status = impl_->pointSets.restart(); status != Result::Ok) return status;
            if (impl_->pointSets.gpu) impl_->rebuildGpuData();
        }
        catch (const std::bad_alloc&) { return Result::InsufficientWork; }
    }
    for (auto& pointer : impl_->systems) {
        auto& system=*pointer;
        for (auto& chunk : system.slotChunks) for (auto stage=0u;stage<2;++stage) {
            if (!chunk->vms[stage]) continue;
            for (auto i=0u;i<kLbSlotChunk;++i) {
                const auto status=chunk->vms[stage][i].deinitialize();
                if (status!=Result::Ok) return status;
            }
        }
        for (auto stage=0u;stage<2;++stage) {
            auto& shared=stage==0 ? system.sharedSpawn : system.sharedUpdate;
            if (!shared) continue;
            auto& work=stage==0 ? system.sharedSpawnWork : system.sharedUpdateWork;
            auto& defaults=stage==0 ? system.sharedSpawnDefaults : system.sharedUpdateDefaults;
            auto& handle=stage==0 ? system.sharedSpawnEntry : system.sharedUpdateEntry;
            const auto& program=system.stages[stage].program;
            // The prepared shared buffer uses the aligned stride; v11 workBytes
            // may end in packed state and need a rounded-up double count.
            auto status=shared->initialize(program,static_cast<double*>(work.data),
                system.stages[stage].workStride/sizeof(double),static_cast<double*>(defaults.data),
                system.stages[stage].defaultStride);
            if (status==Result::Ok) status=shared->bindSignal(system.stages[stage].entry.data(),handle);
            if (status==Result::Ok) status=shared->setSignalObserver(cpu_particle_detail::System::observe,&system);
            if (status!=Result::Ok) return status;
        }
        system.burst=system.initialBurst;
        system.triggeredBurst=0;
        system.hasPrevEmitterMatrix=false;
        system.prevEmitterMatrix={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        system.deltaEmitterMatrix={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        system.deltaEmitterPosition={};
        system.remainder=system.lastTotal=0; system.lastTime=-1; system.qualityStopped=false;
        system.stepDelta=system.frameDelta=system.realTime=system.realDelta=0;
        system.nextId=1; system.setCurrent(UINT32_MAX); system.failure=Result::Ok;
        system.renderPrevious.reset(); // #250: ids restart, so a previous step could name a new particle
        system.droppedSpawns=system.droppedEvents=system.droppedSignals=0;
        // Spawn IDs restart at 1, so the Break lineage must restart too.
        if (system.pathIndex) system.pathIndex->resetLineage();
        // Constraint links name spawn ids, which restart too: a new particle 2 has no link of the old one.
        system.constraints.requested=false;
        system.constraints.core.restart();
        system.spawnBatch.enabled=static_cast<bool>(system.sharedSpawn);
        system.updateBatch.enabled=static_cast<bool>(system.sharedUpdate);
    }
    for (auto& system : impl_->systems)
    {
        auto& journal = system->lifecycleJournal;
        journal.enabled = false;
        journal.failure = Result::Ok;
        journal.committed = journal.used = 0;
        journal.events.clear();
    }
    impl_->lifecycleConfigurationOpen = true;
    impl_->lifecycleJournalsEnabled = false;
    impl_->fieldTruncations = impl_->particleFieldTruncations = 0;
    return Result::Ok;
}

}
