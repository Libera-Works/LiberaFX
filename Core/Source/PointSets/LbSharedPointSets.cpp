#include "LbSharedPointSetsInternal.h"
#include "liberafx/LiberaFX.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <new>

// #201 Shared Point Sets (docs/design/shared-point-sets.md): publishers put points under a name; each read gathers
// its names into stable slots and becomes one Point Set per reading effect, relative to that effect's origin.
namespace liberafx::shared_points {

bool validName(const char* name) noexcept
{
    if (!name) return false;
    const auto length = std::strlen(name);
    if (length == 0 || length > kLbMaxSharedNameBytes || name[0] == '/' || name[length - 1] == '/') return false;
    for (auto at = std::size_t{}; at < length; ++at)
    {
        const auto c = static_cast<unsigned char>(name[at]);
        if (c < 0x20 || c == 0x7F) return false;
        if (c == '/' && name[at + 1] == '/') return false;
    }
    return true;
}

namespace shared_point_sets_detail {
bool finite(const double* values, std::size_t count)
{
    for (auto i = std::size_t{}; i < count; ++i)
        if (!std::isfinite(values[i])) return false;
    return true;
}
bool finite(const float* values, std::size_t count)
{
    for (auto i = std::size_t{}; i < count; ++i)
        if (!std::isfinite(values[i])) return false;
    return true;
}
// #367: four published numbers of an attribute with a fixed name, in the effect's axes and metres.
void convert(AttributeConversion conversion, const HostToEffect& map, const float* host, float* lanes)
{
    if (conversion == AttributeConversion::Radius)
    {
        for (auto lane = 0; lane < 4; ++lane) lanes[lane] = static_cast<float>(host[lane] * map.metresPerUnit);
        return;
    }
    double turned[3];
    map.turn(host, conversion == AttributeConversion::Velocity ? map.metresPerUnit : conversion == AttributeConversion::Rotation ? map.mirror : 1, turned);
    for (auto axis = 0; axis < 3; ++axis) lanes[axis] = static_cast<float>(turned[axis]);
    lanes[3] = host[3];
}
constexpr auto kLbAlive = NameId{kLbSharedAliveAttribute}; // registered with the list itself, so no other text has it

// One of a list twice, or "no name".
bool wrongNames(SharedNames names)
{
    for (auto i = std::size_t{}; i < names.count; ++i)
        if (!names.data[i] || std::find(names.data, names.data + i, names.data[i]) != names.data + i) return true;
    return false;
}
std::vector<NameId> registered(const std::vector<std::string>& names)
{
    auto ids = std::vector<NameId>{};
    for (const auto& name : names) ids.push_back(sharedName(name));
    return ids;
}
} // namespace shared_point_sets_detail
using namespace shared_point_sets_detail;

Registry::Name* Registry::findName(NameId name)
{
    const auto found = names_.find(name);
    return found == names_.end() ? nullptr : &found->second;
}

// Matches the publisher's attribute names to the name's schema (any order) and lays its values out in schema order.
Result Registry::accept(Name& name, Publisher& publisher) const
{
    publisher.rejected = false;
    publisher.values.clear();
    const auto count = publisher.ids.size();
    auto sorted = publisher.attributeNames;
    std::sort(sorted.begin(), sorted.end());
    auto schema = name.schema;
    std::sort(schema.begin(), schema.end());
    if (sorted != schema)
    {
        publisher.rejected = true;
        return Result::InvalidValueType;
    }
    const auto width = name.schema.size();
    publisher.values.resize(count * width * 4);
    for (auto a = std::size_t{}; a < width; ++a)
    {
        const auto source = static_cast<std::size_t>(
            std::find(publisher.attributeNames.begin(), publisher.attributeNames.end(), name.schema[a]) -
            publisher.attributeNames.begin());
        for (auto p = std::size_t{}; p < count; ++p)
            std::copy_n(publisher.publishedValues.data() + (p * width + source) * 4, 4,
                        publisher.values.data() + (p * width + a) * 4);
    }
    return Result::Ok;
}

Result Registry::setPoints(std::uint64_t publisher, const char* name, const double* positions, const std::uint64_t* ids,
                           std::size_t count, const std::vector<std::string>& attributeNames, const float* values,
                           const CoordinateBasis& basis)
{
    if (!validName(name)) return Result::InvalidArgument;
    const auto attributes = registered(attributeNames);
    return setPoints(publisher, sharedName(name), positions, ids, count, {attributes.data(), attributes.size()}, values, basis);
}

Result Registry::setPoints(std::uint64_t publisher, NameId nameId, const double* positions, const std::uint64_t* ids,
                           std::size_t count, SharedNames attributeNames, const float* values, const CoordinateBasis& basis)
{
    const auto width = attributeNames.count;
    const auto aliveColumn = static_cast<std::size_t>(
        std::find(attributeNames.data, attributeNames.data + width, kLbAlive) - attributeNames.data);
    const auto givesAlive = aliveColumn != width;
    if (count > kLbMaxSharedPublisherPoints || width > kLbMaxSharedAttributes + (givesAlive ? 1 : 0) ||
        (count && (!positions || !ids || (width && !values))) || wrongNames(attributeNames))
        return Result::InvalidArgument;
    if (!nameId) return Result::Ok; // a refused name: nobody reads it
    if (count && (!finite(positions, count * 3) || (width && !finite(values, count * width * 4))))
        return Result::NonFinite;
    // Ids that rise, as the engines' components give them, are unique already.
    if (std::adjacent_find(ids, ids + count, std::greater_equal<>{}) != ids + count)
    {
        auto sortedIds = std::vector<std::uint64_t>(ids, ids + count);
        std::sort(sortedIds.begin(), sortedIds.end());
        if (std::adjacent_find(sortedIds.begin(), sortedIds.end()) != sortedIds.end()) return Result::InvalidArgument;
    }
    auto* name = findName(nameId);
    if (count == 0)
    {
        if (!name) return Result::Ok;
        if (name->publishers.erase(publisher))
        {
            ++name->revision;
            if (!name->explicitSchema && name->publishers.empty()) name->schema.clear();
        }
        return Result::Ok;
    }
    if (!name)
    {
        if (!validName(sharedText(nameId))) return Result::InvalidArgument; // a lock, for a new name only
        if (names_.size() >= kLbMaxSharedNames) return Result::QueueRejected;
        name = &names_[nameId];
    }
    if (!name->publishers.count(publisher) && name->publishers.size() >= kLbMaxSharedPublishers) return Result::QueueRejected;
    auto entry = Publisher{};
    entry.ids.assign(ids, ids + count);
    entry.positions.assign(positions, positions + count * 3);
    entry.attributeNames.assign(attributeNames.data, attributeNames.data + width);
    entry.basis = basis;
    if (width) entry.publishedValues.assign(values, values + count * width * 4);
    if (givesAlive)
    {
        // Alive is no attribute of the schema: it says which points are there now.
        entry.attributeNames.erase(entry.attributeNames.begin() + static_cast<std::ptrdiff_t>(aliveColumn));
        entry.publishedValues.clear();
        entry.absent.resize(count);
        for (auto p = std::size_t{}; p < count; ++p)
        {
            const auto* lanes = values + p * width * 4;
            entry.absent[p] = !(lanes[aliveColumn * 4] > 0);
            entry.publishedValues.insert(entry.publishedValues.end(), lanes, lanes + aliveColumn * 4);
            entry.publishedValues.insert(entry.publishedValues.end(), lanes + (aliveColumn + 1) * 4, lanes + width * 4);
        }
    }
    // Without a schema from the registry, the first publisher of the name fixes it.
    const auto others = name->publishers.size() - name->publishers.count(publisher);
    if (!name->explicitSchema && others == 0) name->schema = entry.attributeNames;
    const auto accepted = accept(*name, entry);
    name->publishers[publisher] = std::move(entry);
    ++name->revision;
    return accepted;
}

Result Registry::removePublisher(std::uint64_t publisher)
{
    for (auto& [text, name] : names_)
        if (name.publishers.erase(publisher))
        {
            ++name.revision;
            if (!name.explicitSchema && name.publishers.empty()) name.schema.clear();
        }
    return Result::Ok;
}

Result Registry::setSchema(const char* nameText, const std::vector<std::string>& attributeNames, bool explicitSchema)
{
    if (!validName(nameText) || attributeNames.size() > kLbMaxSharedAttributes) return Result::InvalidArgument;
    const auto attributes = registered(attributeNames);
    if (wrongNames({attributes.data(), attributes.size()}) || std::find(attributes.begin(), attributes.end(), kLbAlive) != attributes.end())
        return Result::InvalidArgument;
    const auto nameId = sharedName(nameText);
    if (!nameId) return Result::Ok; // a refused name: nobody reads it
    auto* name = findName(nameId);
    if (!name)
    {
        if (!explicitSchema) return Result::Ok;
        if (names_.size() >= kLbMaxSharedNames) return Result::QueueRejected;
        name = &names_[nameId];
    }
    name->explicitSchema = explicitSchema;
    if (explicitSchema) name->schema = attributes;
    else name->schema = name->publishers.empty() ? std::vector<NameId>{} : name->publishers.begin()->second.attributeNames;
    for (auto& [id, publisher] : name->publishers) (void)accept(*name, publisher);
    ++name->revision;
    return Result::Ok;
}

void Registry::beginAdvance()
{
    ++tick_;
    for (auto& [text, name] : names_)
    {
        name.readers = 0;
        name.missingAttributes = 0;
    }
}

void Registry::endAdvance()
{
    for (auto item = cache_.begin(); item != cache_.end();)
        item = item->second.seen != tick_ ? cache_.erase(item) : std::next(item);
    // A view nobody read this advance is forgotten (its slots start afresh when someone reads it again).
    for (auto item = views_.begin(); item != views_.end();)
        item = item->second.updatedAt != tick_ ? views_.erase(item) : std::next(item);
    for (auto item = names_.begin(); item != names_.end();)
        item = item->second.publishers.empty() && !item->second.explicitSchema && item->second.readers == 0 ? names_.erase(item)
                                                                                                          : std::next(item);
}

// Gathers the view's names into its slots once an advance: a point keeps its slot while it exists; a point that is
// gone keeps it for kLbSharedPointSlotGrace advances with Alive = 0, then the slot is free again.
Result Registry::update(View& view)
{
    if (view.updatedAt == tick_) return Result::Ok;
    view.updatedAt = tick_;
    auto changed = view.nextExpiry <= tick_;
    for (auto n = std::size_t{}; n < view.names.size(); ++n)
    {
        const auto* name = findName(view.names[n]);
        const auto revision = name ? name->revision : 0;
        if (view.revisions[n] != revision)
        {
            view.revisions[n] = revision;
            changed = true;
        }
    }
    if (!changed) return Result::Ok;
    view.dropped = 0;
    for (const auto& text : view.names)
        if (auto* name = findName(text)) name->droppedPoints = 0;
    for (auto& slot : view.slots) slot.seen = false;
    for (auto n = std::uint32_t{}; n < view.names.size(); ++n)
    {
        auto* name = findName(view.names[n]);
        if (!name) continue;
        const auto width = name->schema.size();
        for (const auto& [publisherId, publisher] : name->publishers)
        {
            if (publisher.rejected) continue;
            for (auto p = std::size_t{}; p < publisher.ids.size(); ++p)
            {
                const auto key = std::make_tuple(n, publisherId, publisher.ids[p]);
                auto found = view.lookup.find(key);
                auto index = std::uint32_t{};
                if (found != view.lookup.end()) index = found->second;
                else
                {
                    if (!view.free.empty())
                    {
                        index = *view.free.begin();
                        view.free.erase(view.free.begin());
                    }
                    else if (view.slots.size() < kLbMaxSharedSlots)
                    {
                        index = static_cast<std::uint32_t>(view.slots.size());
                        view.slots.emplace_back();
                    }
                    else
                    {
                        ++view.dropped;
                        ++name->droppedPoints;
                        continue;
                    }
                    view.lookup.emplace(key, index);
                    view.slots[index].key = ++lastKey_;
                }
                auto& slot = view.slots[index];
                // A point that comes back within the grace is a new one at its place: a chain hangs afresh there.
                // A point its publisher calls absent (#374) keeps its slot and its last position with Alive 0.
                const auto present = publisher.present(p);
                const auto known = slot.used;
                if (present && known && !slot.alive) slot.key = ++lastKey_;
                if (!present && slot.alive) slot.freeAt = tick_ + kLbSharedPointSlotGrace; // if it is taken back altogether
                slot.used = slot.seen = true;
                slot.alive = present;
                slot.name = n;
                slot.publisher = publisherId;
                slot.id = publisher.ids[p];
                slot.order = static_cast<std::uint32_t>(p);
                if (present || !known) std::copy_n(publisher.positions.data() + p * 3, 3, slot.position);
                slot.basis = publisher.basis;
                slot.values.assign(publisher.values.begin() + static_cast<std::ptrdiff_t>(p * width * 4),
                                   publisher.values.begin() + static_cast<std::ptrdiff_t>((p + 1) * width * 4));
            }
        }
    }
    view.nextExpiry = ~std::uint64_t{};
    for (auto index = std::uint32_t{}; index < view.slots.size(); ++index)
    {
        auto& slot = view.slots[index];
        if (!slot.used || slot.seen) continue;
        if (slot.alive)
        {
            slot.alive = false;
            slot.freeAt = tick_ + kLbSharedPointSlotGrace;
        }
        if (slot.freeAt <= tick_)
        {
            view.lookup.erase(std::make_tuple(slot.name, slot.publisher, slot.id));
            slot = Slot{};
            view.free.insert(index);
        }
        else view.nextExpiry = std::min(view.nextExpiry, slot.freeAt);
    }
    // The count is the highest used slot + 1.
    while (!view.slots.empty() && !view.slots.back().used)
    {
        view.free.erase(static_cast<std::uint32_t>(view.slots.size() - 1));
        view.slots.pop_back();
    }
    ++view.revision;
    return Result::Ok;
}

// #193 (docs/design/constraint-domain.md §11.2): every publisher is one chain in the order it gave its points; ids with
// different high halves make several. Chains follow the names of the read, then the publishers. A point that is gone is
// in no chain.
point_set::Chains Registry::chains(const View& view, const double origin[3])
{
    auto out = point_set::Chains{};
    std::copy_n(origin, 3, out.origin);
    out.keys.resize(view.slots.size());
    for (auto index = std::uint32_t{}; index < view.slots.size(); ++index)
    {
        const auto& slot = view.slots[index];
        out.keys[index] = slot.key;
        if (slot.used && slot.alive) out.points.push_back(index);
    }
    const auto chain = [&](std::uint32_t index) {
        const auto& slot = view.slots[index];
        return std::make_tuple(slot.name, slot.publisher, slot.id >> 32);
    };
    std::sort(out.points.begin(), out.points.end(), [&](std::uint32_t a, std::uint32_t b) {
        const auto ca = chain(a), cb = chain(b);
        return ca != cb ? ca < cb : view.slots[a].order < view.slots[b].order;
    });
    out.strips.reserve(out.points.size());
    for (auto at = std::size_t{}; at < out.points.size(); ++at)
        out.strips.push_back(at == 0 ? 0u : out.strips.back() + (chain(out.points[at]) != chain(out.points[at - 1]) ? 1u : 0u));
    return out;
}

Result Registry::build(const void* host, const Read& read, const double origin[3],
                       const std::shared_ptr<const point_set::PointSet>& current,
                       std::shared_ptr<const point_set::PointSet>& out)
{
    out.reset();
    if (read.names.empty() || read.names.size() > kLbMaxSharedReadNames || read.attributes.size() > point_set::kLbMaxUserColumns)
        return Result::InvalidArgument;
    try
    {
        // #388: a reader that was here at the last advance finds its view and its cache without allocating.
        auto entry = cache_.find({host, read.key});
        const auto kept = entry != cache_.end() && entry->second.view->names == read.names;
        auto& view = kept ? *entry->second.view : views_[read.names];
        if (view.names.empty())
        {
            view.names = read.names;
            view.revisions.assign(read.names.size(), ~std::uint64_t{});
        }
        if (const auto status = update(view); status != Result::Ok) return status;
        // Where a name keeps an attribute: its place in the schema, -1 for Alive, -2 when the name lacks it.
        const auto sourceOf = [](const Name& name, NameId attribute) {
            if (attribute == kLbAlive) return -1;
            const auto at = std::find(name.schema.begin(), name.schema.end(), attribute);
            return at == name.schema.end() ? -2 : static_cast<int>(at - name.schema.begin());
        };
        // Per name: readers, and the attributes it lacks.
        for (auto n = std::size_t{}; n < view.names.size(); ++n)
        {
            if (!view.names[n]) continue; // a refused name has no points
            auto* name = findName(view.names[n]);
            if (!name)
            {
                if (names_.size() >= kLbMaxSharedNames) continue;
                name = &names_[view.names[n]];
                view.revisions[n] = name->revision;
            }
            ++name->readers;
            for (const auto& attribute : read.attributes)
                if (sourceOf(*name, attribute.name) == -2) ++name->missingAttributes;
        }
        if (entry == cache_.end()) entry = cache_.try_emplace({host, read.key}).first;
        auto& cached = entry->second;
        cached.view = &view;
        cached.seen = tick_;
        const auto here = std::array<double, 3>{origin[0], origin[1], origin[2]};
        const auto previous = cached.set.lock();
        if (previous && previous == current && cached.revision == view.revision && cached.origin == here)
        {
            out = previous;
            return Result::Ok;
        }
        // Each read's column picks its lane source per name.
        auto sources = std::vector<std::vector<int>>(view.names.size(), std::vector<int>(read.attributes.size(), -2));
        for (auto n = std::size_t{}; n < view.names.size(); ++n)
            if (const auto* name = findName(view.names[n]))
                for (auto a = std::size_t{}; a < read.attributes.size(); ++a) sources[n][a] = sourceOf(*name, read.attributes[a].name);
        const auto count = static_cast<std::uint32_t>(view.slots.size());
        auto vertices = std::vector<LiberaProceduralModelVertex>(count);
        static_assert(kLbMaxSharedAttributes + 1 == point_set::kLbMaxUserColumns);
        auto columns = std::vector<std::vector<float>>{};
        for (const auto& attribute : read.attributes)
        {
            if (attribute.conversion == AttributeConversion::Normal) continue;
            if (attribute.column >= point_set::kLbMaxUserColumns) return Result::InvalidArgument;
            columns.resize(std::max(columns.size(), attribute.column + std::size_t{1}));
            columns[attribute.column].assign(std::size_t{count} * 4, 0.0f);
        }
        // Points of one publisher follow each other, so the map of its basis is seldom built again.
        auto basis = CoordinateBasis{};
        auto map = HostToEffect{basis};
        for (auto index = std::uint32_t{}; index < count; ++index)
        {
            const auto& slot = view.slots[index];
            auto& vertex = vertices[index];
            vertex = LiberaProceduralModelVertex{};
            vertex.normal[1] = 1;
            vertex.tangent[0] = vertex.tangent[3] = 1;
            for (auto lane = 0; lane < 4; ++lane) vertex.color[lane] = 1;
            if (slot.used)
                for (auto axis = 0; axis < 3; ++axis) vertex.position[axis] = static_cast<float>(slot.position[axis] - origin[axis]);
            for (auto a = std::size_t{}; a < read.attributes.size(); ++a)
            {
                if (!slot.used) continue;
                const auto conversion = read.attributes[a].conversion;
                float normal[4];
                auto* lanes = conversion == AttributeConversion::Normal ? normal : columns[read.attributes[a].column].data() + std::size_t{index} * 4;
                const auto source = sources[slot.name][a];
                if (source == -1) lanes[0] = slot.alive ? 1.0f : 0.0f;
                else if (source >= 0)
                {
                    const auto* published = slot.values.data() + static_cast<std::size_t>(source) * 4;
                    if (conversion == AttributeConversion::None)
                    {
                        std::copy_n(published, 4, lanes);
                        continue;
                    }
                    if (!sameCoordinateBasis(basis, slot.basis)) map = HostToEffect{basis = slot.basis};
                    convert(conversion, map, published, lanes);
                    if (conversion != AttributeConversion::Normal) continue;
                    std::copy_n(normal, 3, vertex.normal);
                    // The tangent has no source; it only must not lie along the normal (the binormal would be 0).
                    if (std::abs(normal[0]) > std::abs(normal[1]) && std::abs(normal[0]) > std::abs(normal[2]))
                        vertex.tangent[0] = 0, vertex.tangent[2] = 1;
                }
            }
        }
        auto set = std::make_shared<point_set::PointSet>();
        auto modelView = LiberaProceduralModelView{};
        modelView.vertices = vertices.data();
        modelView.vertexCount = count;
        if (const auto status = set->configure(modelView); status != Result::Ok) return status;
        while (!columns.empty() && columns.back().empty()) columns.pop_back();
        if (!columns.empty())
            if (const auto status = set->setUserColumns(std::move(columns)); status != Result::Ok) return status;
        if (const auto status = set->setChains(chains(view, origin)); status != Result::Ok) return status;
        cached.set = set;
        cached.revision = view.revision;
        cached.origin = here;
        out = std::move(set);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

std::vector<std::string> Registry::danglingReads() const
{
    auto out = std::vector<std::string>{};
    for (const auto& [text, name] : names_)
    {
        if (name.readers == 0) continue;
        const auto filled = std::any_of(name.publishers.begin(), name.publishers.end(),
                                        [](const auto& item) { return !item.second.rejected && !item.second.ids.empty(); });
        if (const auto* known = filled ? nullptr : sharedText(text)) out.emplace_back(known);
    }
    std::sort(out.begin(), out.end());
    return out;
}

Result Registry::stats(NameId nameId, NameStats& out) const
{
    out = NameStats{};
    const auto found = names_.find(nameId);
    if (found == names_.end()) return Result::Ok;
    const auto& name = found->second;
    for (const auto& [id, publisher] : name.publishers)
    {
        if (publisher.rejected)
        {
            ++out.rejectedPublishers;
            continue;
        }
        ++out.publishers;
        for (auto p = std::size_t{}; p < publisher.ids.size(); ++p) out.points += publisher.present(p) ? 1 : 0;
    }
    out.droppedPoints = name.droppedPoints;
    out.missingAttributes = name.missingAttributes;
    out.readers = name.readers;
    out.explicitSchema = name.explicitSchema;
    return Result::Ok;
}

} // namespace liberafx::shared_points
