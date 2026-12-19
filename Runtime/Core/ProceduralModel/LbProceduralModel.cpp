#include "ProceduralModelInternal.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>

namespace liberafx::procedural_model {

static auto cacheMutex = std::mutex{};
static auto definitions = std::unordered_map<std::string, std::weak_ptr<const Definition>>{};
static auto plans = std::unordered_map<std::string, std::weak_ptr<const Plan>>{};
static auto nextId = std::atomic<std::uint64_t>{1};
constexpr auto maximumCachedDefinitions = std::size_t{256};

auto nextDefinitionId() -> std::uint64_t
{
    return nextId.fetch_add(1, std::memory_order_relaxed);
}

template<typename T>
static void keyAppend(std::string& key, const T& value)
{
    key.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

template<typename T>
static void prune(std::unordered_map<std::string, std::weak_ptr<const T>>& cache)
{
    if (cache.size() < maximumCachedDefinitions)
    {
        return;
    }
    for (auto item = cache.begin(); item != cache.end();)
    {
        if (item->second.expired())
        {
            item = cache.erase(item);
        }
        else
        {
            ++item;
        }
    }
}

static auto topologyKey(const LiberaProceduralModelDescriptor& d,
    const LiberaProceduralModelModifier* modifiers, std::uint32_t count) -> std::string
{
    auto key = std::string{};
    keyAppend(key, d.shape);
    keyAppend(key, d.segmentsU);
    keyAppend(key, d.segmentsV);
    keyAppend(key, d.flags & LIBERA_PROCEDURAL_CAPPED);
    for (auto i = 0u; i < count; ++i)
    {
        const auto& m = modifiers[i];
        keyAppend(key, m.kind);
        keyAppend(key, m.flags & (LIBERA_MOD_ENABLED | LIBERA_MOD_MIRROR_KEEP_ORIGINAL));
        keyAppend(key, m.count);
    }
    return key;
}

static auto usesTime(const LiberaProceduralModelModifier* modifiers, std::size_t count) -> bool
{
    for (auto i = std::size_t{}; i < count; ++i)
    {
        const auto& m = modifiers[i];
        if ((m.flags & LIBERA_MOD_ENABLED) != 0 &&
            (m.kind == LIBERA_MOD_WAVE || m.kind == LIBERA_MOD_NOISE) && m.values[0] != 0 && m.values[3] != 0)
        {
            return true;
        }
    }
    return false;
}

static auto geometryBytes(const Geometry& geometry) -> std::uint64_t
{
    return geometry.vertices.capacity() * sizeof(LiberaProceduralModelVertex) +
        geometry.indices.capacity() * sizeof(std::uint32_t);
}

static auto definitionBytes(const Definition& definition) -> std::uint64_t
{
    auto bytes = definition.plan->retainedBytes + definition.modifiers.capacity() * sizeof(LiberaProceduralModelModifier);
    if (definition.baseGeometry)
    {
        bytes += geometryBytes(*definition.baseGeometry);
    }
    if (definition.prefix && definition.prefix != definition.baseGeometry && definition.prefix != definition.initial)
    {
        bytes += geometryBytes(*definition.prefix);
    }
    if (definition.initial != definition.baseGeometry)
    {
        bytes += geometryBytes(*definition.initial);
    }
    return bytes;
}

static auto obtainDefinition(const LiberaProceduralModelDescriptor& descriptor,
    const LiberaProceduralModelModifier* modifiers, std::uint32_t count,
    std::shared_ptr<const Definition>& result, bool& topologyBuilt, bool& geometryBuilt) -> LiberaResult
{
    auto key = std::string{};
    keyAppend(key, descriptor);
    for (auto i = 0u; i < count; ++i)
    {
        keyAppend(key, modifiers[i]);
    }
    {
        const auto lock = std::lock_guard<std::mutex>{cacheMutex};
        const auto found = definitions.find(key);
        if (found != definitions.end())
        {
            result = found->second.lock();
            if (result)
            {
                return LIBERA_OK;
            }
        }
    }
    auto plan = std::shared_ptr<const Plan>{};
    const auto planKey = topologyKey(descriptor, modifiers, count);
    {
        const auto lock = std::lock_guard<std::mutex>{cacheMutex};
        const auto found = plans.find(planKey);
        if (found != plans.end())
        {
            plan = found->second.lock();
        }
    }
    if (!plan)
    {
        auto created = std::make_shared<Plan>();
        auto status = buildBase(descriptor, *created);
        if (status != LIBERA_OK)
        {
            return status;
        }
        status = compileStages(modifiers, count, *created);
        if (status != LIBERA_OK)
        {
            return status;
        }
        const auto lock = std::lock_guard<std::mutex>{cacheMutex};
        prune(plans);
        const auto found = plans.find(planKey);
        plan = found == plans.end() ? nullptr : found->second.lock();
        if (!plan)
        {
            plan = created;
            topologyBuilt = true;
            if (plans.size() < maximumCachedDefinitions)
            {
                plans[planKey] = plan;
            }
        }
    }
    auto definition = std::make_shared<Definition>();
    definition->descriptor = descriptor;
    if (count != 0)
    {
        definition->modifiers.assign(modifiers, modifiers + count);
    }
    definition->plan = plan;
    definition->usesTime = usesTime(modifiers, count);
    auto work = EvaluationWork{};
    auto initial = std::make_shared<Geometry>();
    allocateWork(*plan, work, *initial);
    auto base = std::make_shared<Geometry>();
    geometryBuilt = true;
    auto status = generateBase(descriptor, *plan, work, *base);
    if (status != LIBERA_OK)
    {
        return status;
    }
    definition->baseGeometry = base;
    if ((descriptor.flags & LIBERA_PROCEDURAL_ANIMATED_BASE) == 0)
    {
        while (definition->staticPrefix < plan->stages.size())
        {
            const auto& m = modifiers[plan->stages[definition->staticPrefix].modifierIndex];
            if ((m.flags & LIBERA_MOD_ANIMATED) != 0 ||
                ((m.kind == LIBERA_MOD_WAVE || m.kind == LIBERA_MOD_NOISE) && m.values[3] != 0))
            {
                break;
            }
            ++definition->staticPrefix;
        }
        if (definition->staticPrefix == 0)
        {
            definition->prefix = base;
        }
        else if (definition->staticPrefix < plan->stages.size())
        {
            auto prefix = std::make_shared<Geometry>();
            const auto& topology = plan->stages[definition->staticPrefix - 1].output;
            prefix->vertices.reserve(topology->vertexCount);
            prefix->indices.reserve(topology->indices.size());
            status = evaluate(*definition, descriptor, modifiers, 0, work, *prefix, definition->staticPrefix);
            if (status != LIBERA_OK)
            {
                return status;
            }
            definition->prefix = prefix;
        }
    }
    if (plan->stages.empty())
    {
        initial = base;
    }
    else
    {
        status = evaluate(*definition, descriptor, modifiers, 0, work, *initial);
        if (status != LIBERA_OK)
        {
            return status;
        }
    }
    definition->initial = initial;
    if ((descriptor.flags & LIBERA_PROCEDURAL_ANIMATED_BASE) == 0 && definition->staticPrefix == plan->stages.size())
    {
        definition->prefix = initial;
    }
    definition->id = nextDefinitionId();
    if (definitionBytes(*definition) > LIBERA_PROCEDURAL_MAX_WORK_BYTES)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    {
        const auto lock = std::lock_guard<std::mutex>{cacheMutex};
        prune(definitions);
        const auto found = definitions.find(key);
        result = found == definitions.end() ? nullptr : found->second.lock();
        if (!result)
        {
            result = definition;
            if (definitions.size() < maximumCachedDefinitions)
            {
                definitions[key] = result;
            }
        }
    }
    return LIBERA_OK;
}

static void initializeInstance(LiberaProceduralModelInstance& instance, std::shared_ptr<const Definition> definition)
{
    instance.definition = std::move(definition);
    instance.sharedGeometry = instance.definition->initial;
    instance.resolvedPivot = instance.sharedGeometry->pivot;
    instance.previousDescriptor = instance.definition->descriptor;
    instance.previousModifiers = instance.definition->modifiers;
    instance.stats.sharedDefinitionBytes = definitionBytes(*instance.definition);
    if ((instance.previousDescriptor.flags & LIBERA_PROCEDURAL_ANIMATED) != 0)
    {
        allocateWork(*instance.definition->plan, instance.work, instance.published);
        allocateWork(*instance.definition->plan, instance.work, instance.staging);
    }
    instance.stats.retainedBytes = sizeof(instance) + instance.previousModifiers.capacity() * sizeof(LiberaProceduralModelModifier) +
        geometryBytes(instance.published) + geometryBytes(instance.staging);
    for (const auto& vertices : instance.work.vertices)
    {
        instance.stats.retainedBytes += vertices.capacity() * sizeof(LiberaProceduralModelVertex);
    }
    instance.stats.retainedBytes += (instance.work.normalSums.capacity() + instance.work.tangentSums.capacity() +
        instance.work.bitangentSums.capacity()) * sizeof(Vec3);
}

static auto geometry(const LiberaProceduralModelInstance& instance) -> const Geometry&
{
    return instance.ownsGeometry ? instance.published : *instance.sharedGeometry;
}

static auto hasRootPivotDeformation(const std::vector<LiberaProceduralModelModifier>& modifiers) -> bool
{
    for (const auto& m : modifiers)
    {
        if ((m.flags & LIBERA_MOD_ENABLED) != 0 && (m.flags & LIBERA_MOD_CUSTOM_PIVOT) == 0 &&
            m.kind != LIBERA_MOD_WAVE && m.kind != LIBERA_MOD_INFLATE && m.kind != LIBERA_MOD_SUBDIVIDE &&
            m.kind != LIBERA_MOD_SOLIDIFY)
        {
            return true;
        }
    }
    return false;
}

static auto samePivotValues(const LiberaProceduralModelDescriptor& a, const LiberaProceduralModelDescriptor& b) -> bool
{
    return a.pivotMode == b.pivotMode && a.pivotVertex == b.pivotVertex && std::memcmp(a.pivot, b.pivot, sizeof(a.pivot)) == 0;
}

static auto compatibleValues(const Definition& definition, const LiberaProceduralModelDescriptor& descriptor,
    const LiberaProceduralModelModifier* modifiers) -> bool
{
    if ((descriptor.flags & LIBERA_PROCEDURAL_ANIMATED_BASE) == 0 &&
        (!sameBaseValues(definition.descriptor, descriptor) ||
            (!samePivotValues(definition.descriptor, descriptor) && hasRootPivotDeformation(definition.modifiers))))
    {
        return false;
    }
    for (auto i = std::size_t{}; i < definition.modifiers.size(); ++i)
    {
        const auto& m = definition.modifiers[i];
        if ((m.flags & LIBERA_MOD_ANIMATED) == 0 &&
            (m.seed != modifiers[i].seed || std::memcmp(m.values, modifiers[i].values, sizeof(m.values)) != 0))
        {
            return false;
        }
    }
    return true;
}

}

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_predict(const LiberaProceduralModelDescriptor* descriptor,
    const LiberaProceduralModelModifier* modifiers, uint32_t count, LiberaProceduralModelCounts* counts)
{
    if (!descriptor || !counts)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    auto result = LiberaProceduralModelCounts{};
    const auto status = liberafx::procedural_model::predict(*descriptor, modifiers, count, result);
    if (status == LIBERA_OK)
    {
        *counts = result;
    }
    return status;
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_create(const LiberaProceduralModelDescriptor* descriptor,
    const LiberaProceduralModelModifier* modifiers, uint32_t count, LiberaProceduralModelInstance** instance)
{
    if (!descriptor || !instance)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    auto counts = LiberaProceduralModelCounts{};
    const auto status = liberafx::procedural_model::predict(*descriptor, modifiers, count, counts);
    if (status != LIBERA_OK)
    {
        return status;
    }
    try
    {
        auto definition = std::shared_ptr<const liberafx::procedural_model::Definition>{};
        auto built = false;
        auto geometryBuilt = false;
        const auto created = liberafx::procedural_model::obtainDefinition(*descriptor, modifiers, count, definition, built, geometryBuilt);
        if (created != LIBERA_OK)
        {
            return created;
        }
        auto result = std::make_unique<LiberaProceduralModelInstance>();
        liberafx::procedural_model::initializeInstance(*result, std::move(definition));
        result->stats.topologyBuilds = built ? 1 : 0;
        result->stats.vertexEvaluations = geometryBuilt ? 1 : 0;
        *instance = result.release();
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    catch (...)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_clone(const LiberaProceduralModelInstance* source,
    LiberaProceduralModelInstance** instance)
{
    if (!source || !instance)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    try
    {
        auto result = std::make_unique<LiberaProceduralModelInstance>();
        liberafx::procedural_model::initializeInstance(*result, source->definition);
        *instance = result.release();
        return LIBERA_OK;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    catch (...)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_evaluate(LiberaProceduralModelInstance* instance,
    const LiberaProceduralModelDescriptor* descriptor, const LiberaProceduralModelModifier* modifiers,
    uint32_t count, double time, uint32_t* changed)
{
    using namespace liberafx::procedural_model;
    if (!instance || !descriptor || !changed || !std::isfinite(time) || std::abs(time) > 1.e9)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    const auto status = validate(*descriptor, modifiers, count);
    if (status != LIBERA_OK || !sameTopology(instance->definition->descriptor, *descriptor,
        instance->definition->modifiers, modifiers, count) || !compatibleValues(*instance->definition, *descriptor, modifiers))
    {
        return status == LIBERA_OK ? LIBERA_INVALID_ARGUMENT : status;
    }
    auto modifierChanged = false;
    for (auto i = 0u; i < count; ++i)
    {
        modifierChanged |= std::memcmp(&instance->previousModifiers[i], &modifiers[i], sizeof(modifiers[i])) != 0;
    }
    const auto baseChanged = !sameBaseValues(instance->previousDescriptor, *descriptor);
    const auto pivotChanged = !samePivotValues(instance->previousDescriptor, *descriptor);
    const auto timeChanged = time != instance->previousTime && usesTime(modifiers, count);
    const auto geometryChanged = baseChanged || modifierChanged || timeChanged ||
        (pivotChanged && hasRootPivotDeformation(instance->definition->modifiers));
    if (!geometryChanged)
    {
        if (pivotChanged)
        {
            const auto& base = *instance->definition->baseGeometry;
            auto pivot = Vec3{};
            const auto resolved = resolvePivot(*descriptor, base.vertices, base.bounds, pivot);
            if (resolved != LIBERA_OK)
            {
                return resolved;
            }
            instance->resolvedPivot = pivot;
        }
        instance->previousDescriptor = *descriptor;
        instance->previousTime = time;
        ++instance->stats.skippedEvaluations;
        *changed = pivotChanged ? LIBERA_PROCEDURAL_CHANGED_PIVOT : 0;
        return LIBERA_OK;
    }
    if ((descriptor->flags & LIBERA_PROCEDURAL_ANIMATED) == 0)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    const auto started = std::chrono::steady_clock::now();
    const auto evaluated = evaluate(*instance->definition, *descriptor, modifiers, time, instance->work, instance->staging);
    if (evaluated != LIBERA_OK)
    {
        return evaluated;
    }
    const auto& previous = geometry(*instance);
    const auto indexChanged = previous.indexSignature != instance->staging.indexSignature;
    const auto actualPivotChanged = instance->resolvedPivot.x != instance->staging.pivot.x ||
        instance->resolvedPivot.y != instance->staging.pivot.y || instance->resolvedPivot.z != instance->staging.pivot.z;
    instance->resolvedPivot = instance->staging.pivot;
    instance->published.vertices.swap(instance->staging.vertices);
    instance->published.indices.swap(instance->staging.indices);
    std::swap(instance->published.bounds, instance->staging.bounds);
    std::swap(instance->published.pivot, instance->staging.pivot);
    std::swap(instance->published.indexTopology, instance->staging.indexTopology);
    std::swap(instance->published.indexSignature, instance->staging.indexSignature);
    instance->ownsGeometry = true;
    instance->previousDescriptor = *descriptor;
    if (count != 0)
    {
        std::copy_n(modifiers, count, instance->previousModifiers.begin());
    }
    instance->previousTime = time;
    ++instance->vertexRevision;
    instance->indexRevision += indexChanged ? 1 : 0;
    ++instance->stats.vertexEvaluations;
    instance->stats.lastEvaluationMicroseconds = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count();
    instance->stats.maximumEvaluationMicroseconds = std::max(instance->stats.maximumEvaluationMicroseconds, instance->stats.lastEvaluationMicroseconds);
    *changed = LIBERA_PROCEDURAL_CHANGED_VERTICES | LIBERA_PROCEDURAL_CHANGED_BOUNDS |
        (indexChanged ? LIBERA_PROCEDURAL_CHANGED_INDICES : 0) |
        (actualPivotChanged ? LIBERA_PROCEDURAL_CHANGED_PIVOT : 0);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_view(const LiberaProceduralModelInstance* instance,
    LiberaProceduralModelView* view)
{
    if (!instance || !view)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    const auto& data = liberafx::procedural_model::geometry(*instance);
    auto result = LiberaProceduralModelView{};
    result.vertices = data.vertices.data();
    result.indices = data.indices.data();
    result.vertexCount = static_cast<std::uint32_t>(data.vertices.size());
    result.indexCount = static_cast<std::uint32_t>(data.indices.size());
    result.definitionId = instance->definition->id;
    result.vertexRevision = instance->vertexRevision;
    result.indexRevision = instance->indexRevision;
    for (auto axis = 0u; axis < 3; ++axis)
    {
        result.boundsMin[axis] = data.bounds.minimum[axis];
        result.boundsMax[axis] = data.bounds.maximum[axis];
        result.pivot[axis] = instance->resolvedPivot[axis];
    }
    *view = result;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_stats(const LiberaProceduralModelInstance* instance,
    LiberaProceduralModelStats* stats)
{
    if (!instance || !stats)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *stats = instance->stats;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_copy_vertices(const LiberaProceduralModelInstance* instance,
    LiberaProceduralModelVertex* vertices, uint32_t capacity)
{
    if (!instance || !vertices)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    const auto& data = liberafx::procedural_model::geometry(*instance);
    if (capacity < data.vertices.size())
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    std::copy(data.vertices.begin(), data.vertices.end(), vertices);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_procedural_model_copy_indices(const LiberaProceduralModelInstance* instance,
    uint32_t* indices, uint32_t capacity)
{
    if (!instance || !indices)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    const auto& data = liberafx::procedural_model::geometry(*instance);
    if (capacity < data.indices.size())
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
    std::copy(data.indices.begin(), data.indices.end(), indices);
    return LIBERA_OK;
}

void LIBERA_INTEROP_CALL libera_procedural_model_release(LiberaProceduralModelInstance* instance)
{
    delete instance;
}

}
