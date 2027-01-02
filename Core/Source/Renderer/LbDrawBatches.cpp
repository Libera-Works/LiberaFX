#include "liberafx/engine/Renderer/LbDrawBatches.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace liberafx::draw_batches {
namespace {

constexpr auto mix(std::uint64_t hash, std::uint64_t value) noexcept -> std::uint64_t
{
    hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2);
    hash = (hash ^ (hash >> 30)) * 0xBF58476D1CE4E5B9ull;
    return hash ^ (hash >> 27);
}

// The bits of a float, and one zero.
auto bits(float value) noexcept -> std::uint64_t
{
    if (value == 0) value = 0;
    auto out = std::uint32_t{};
    std::memcpy(&out, &value, sizeof out);
    return out;
}

// Everything but the material. Never 0.
auto restKey(const Member& member) noexcept -> std::uint64_t
{
    auto hash = mix(member.chain, member.view);
    hash = mix(hash, std::uint64_t{static_cast<std::uint32_t>(member.order)} << 32 | static_cast<std::uint32_t>(member.group));
    hash = mix(hash, std::uint64_t{static_cast<std::uint32_t>(member.priority)} << 32 | member.variant);
    for (const auto value : member.basis) hash = mix(hash, bits(value));
    for (const auto value : member.projection) hash = mix(hash, bits(value));
    return hash ? hash : 1;
}

auto distanceSquared(const double a[3], const double b[3]) noexcept -> double
{
    const auto x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

auto finite(const double value[3]) noexcept -> bool { return std::isfinite(value[0]) && std::isfinite(value[1]) && std::isfinite(value[2]); }

// The inverse of the basis; false when it has none.
auto invert(const float basis[9], double out[9]) noexcept -> bool
{
    double m[9];
    auto largest = 0.0;
    for (auto i = 0; i < 9; ++i) m[i] = basis[i], largest = std::max(largest, std::abs(m[i]));
    out[0] = m[4] * m[8] - m[5] * m[7], out[1] = m[2] * m[7] - m[1] * m[8], out[2] = m[1] * m[5] - m[2] * m[4];
    out[3] = m[5] * m[6] - m[3] * m[8], out[4] = m[0] * m[8] - m[2] * m[6], out[5] = m[2] * m[3] - m[0] * m[5];
    out[6] = m[3] * m[7] - m[4] * m[6], out[7] = m[1] * m[6] - m[0] * m[7], out[8] = m[0] * m[4] - m[1] * m[3];
    const auto determinant = m[0] * out[0] + m[1] * out[3] + m[2] * out[6];
    if (!(std::abs(determinant) > 1e-12 * largest * largest * largest)) return false;
    for (auto i = 0; i < 9; ++i) out[i] /= determinant;
    return true;
}

} // namespace

struct DrawBatches::Impl final {
    // One draw on its way into a group.
    struct Entry final {
        std::uint64_t key = 0, rest = 0, serial = 0;
        double distance = 0;
        std::uint32_t member = 0, part = 0;
    };
    // Of entries that are equal otherwise. (A stable sort would allocate memory in each run.)
    static auto earlier(const Entry& a, const Entry& b) noexcept -> bool { return a.serial != b.serial ? a.serial < b.serial : a.member < b.member; }
    static constexpr auto kLbNone = static_cast<std::size_t>(-1);
    struct Group final {
        std::uint64_t key = 0;
        std::uint32_t first = 0, count = 0;
        std::size_t kept = kLbNone;
        bool lone = false;
    };
    // A batch of an earlier run, with the engine's objects.
    struct Kept final {
        std::uint64_t id = 0, key = 0, shape = 0, owner = 0, signature = 0;
        std::uint32_t unused = 0;
        bool lone = false, taken = false;
    };

    std::uint64_t next = 0;
    std::vector<Kept> kept;
    // Out.
    std::vector<Batch> batches;
    std::vector<std::uint32_t> order;
    std::vector<double> offsets;
    std::vector<std::uint8_t> lone;
    std::vector<std::uint64_t> released, hidden;
    // Memory that stays.
    std::vector<Entry> entries;
    std::vector<Group> groups;
    std::vector<std::uint32_t> places;
    std::vector<std::uint64_t> rests;
    std::vector<std::pair<std::uint64_t, std::size_t>> byKey; // sorted
    std::vector<std::pair<std::uint64_t, std::size_t>> byShape; // sorted: the batches that no group has by its key
    std::vector<std::uint64_t> chains; // sorted, each once: of the draws in the last group() and of those that began since
    std::vector<std::uint64_t> owners; // sorted; made when a batch is left without a group

    auto draws(std::uint64_t owner, const Member* members) -> bool
    {
        if (owners.empty())
        {
            for (auto index = std::size_t{}; index < entries.size(); ++index) owners.push_back(members[index].owner); // entries has lost those that draw themselves
            std::sort(owners.begin(), owners.end());
        }
        return std::binary_search(owners.begin(), owners.end(), owner);
    }

    static auto shapeOf(const Member& member, std::uint64_t rest) noexcept { return member.shape ? member.shape : rest; }

    // Splits entries[begin, end), which have one key and are in the order of their serials, at 1 km. The number of parts.
    auto split(const Member* members, std::size_t begin, std::size_t end) -> std::uint32_t
    {
        places.clear();
        for (auto index = begin; index < end; ++index)
        {
            const auto& member = members[entries[index].member];
            const auto units = std::isfinite(member.unitsPerMetre) && member.unitsPerMetre > 0 ? member.unitsPerMetre : 1.0;
            const auto reach = kLbBatchReachMetres * units;
            auto part = std::size_t{};
            while (part < places.size() && !(distanceSquared(members[places[part]].origin, member.origin) <= reach * reach)) ++part;
            if (part == places.size()) places.push_back(entries[index].member);
            entries[index].part = static_cast<std::uint32_t>(part);
        }
        return static_cast<std::uint32_t>(places.size());
    }

    void findGroups(const Member* members, const Options& options)
    {
        groups.clear();
        for (auto begin = std::size_t{}; begin < entries.size();)
        {
            auto end = begin + 1;
            while (end < entries.size() && entries[end].key == entries[begin].key) ++end;
            const auto parts = split(members, begin, end);
            if (parts > 1)
                std::sort(entries.begin() + static_cast<std::ptrdiff_t>(begin), entries.begin() + static_cast<std::ptrdiff_t>(end),
                    [](const Entry& a, const Entry& b) { return a.part != b.part ? a.part < b.part : earlier(a, b); });
            for (auto from = begin; from < end;)
            {
                auto to = from + 1;
                while (to < end && entries[to].part == entries[from].part) ++to;
                auto group = Group{};
                group.key = entries[from].part ? mix(entries[from].key, entries[from].part) : entries[from].key;
                group.first = static_cast<std::uint32_t>(from);
                group.count = static_cast<std::uint32_t>(to - from);
                group.lone = group.count == 1;
                if (group.lone) lone[entries[from].member] = 1;
                if (options.loneDrawsItself)
                {
                    const auto start = entries.begin() + static_cast<std::ptrdiff_t>(from);
                    const auto stop = std::remove_if(start, start + group.count,
                        [members](const Entry& entry) { return members[entry.member].drew; });
                    group.count = static_cast<std::uint32_t>(stop - start);
                    group.lone = group.count == 1;
                }
                if (group.count) groups.push_back(group);
                from = to;
            }
            begin = end;
        }
    }

    auto fits(const Kept& batch, const Group& group, const Member* members) const noexcept -> bool
    {
        if (batch.lone != group.lone) return false;
        for (auto index = group.first; index < group.first + group.count; ++index)
            if (shapeOf(members[entries[index].member], entries[index].rest) == batch.shape) return true;
        return false;
    }

    // Gives every group a batch: the one of its key, else a free one of a shape in it, else a new one.
    void assign(const Member* members)
    {
        byKey.clear();
        byShape.clear();
        for (auto index = std::size_t{}; index < kept.size(); ++index)
        {
            kept[index].taken = false;
            byKey.emplace_back(kept[index].key, index);
        }
        std::sort(byKey.begin(), byKey.end());
        for (auto index = std::size_t{}; index < groups.size(); ++index)
        {
            const auto found = std::lower_bound(byKey.begin(), byKey.end(), std::pair{groups[index].key, std::size_t{}});
            if (found == byKey.end() || found->first != groups[index].key || kept[found->second].taken || !fits(kept[found->second], groups[index], members)) continue;
            groups[index].kept = found->second;
            kept[found->second].taken = true;
        }
        for (auto index = std::size_t{}; index < kept.size(); ++index)
            if (!kept[index].taken) byShape.emplace_back(kept[index].shape, index);
        std::sort(byShape.begin(), byShape.end());
        const auto before = kept.size();
        for (auto& group : groups)
        {
            for (auto entry = group.first; !byShape.empty() && group.kept == kLbNone && entry < group.first + group.count; ++entry)
            {
                const auto shape = shapeOf(members[entries[entry].member], entries[entry].rest);
                for (auto spare = std::lower_bound(byShape.begin(), byShape.end(), std::pair{shape, std::size_t{}});
                     spare != byShape.end() && spare->first == shape; ++spare)
                {
                    if (kept[spare->second].taken || kept[spare->second].lone != group.lone) continue;
                    group.kept = spare->second;
                    break;
                }
            }
            if (group.kept == kLbNone)
            {
                const auto& first = entries[group.first];
                auto batch = Kept{};
                batch.id = ++next;
                batch.shape = shapeOf(members[first.member], first.rest);
                batch.owner = members[first.member].owner;
                group.kept = kept.size();
                kept.push_back(batch);
            }
            auto& batch = kept[group.kept];
            if (!batch.taken) batch.signature = 0; // another batch now
            batch.taken = true;
            batch.key = group.key;
            batch.lone = group.lone;
            batch.unused = 0;
        }
        // The others wait while their owner draws.
        for (auto index = std::size_t{}; index < before; ++index)
        {
            auto& batch = kept[index];
            if (batch.taken) continue;
            batch.key = 0;
            if (entries.empty() || ++batch.unused > kLbSpareRuns || (batch.owner && !draws(batch.owner, members)))
            {
                released.push_back(batch.id);
                batch.id = 0;
            }
            else if (batch.unused == 1) hidden.push_back(batch.id);
        }
    }

    void write(const Member* members, Group& group)
    {
        auto out = Batch{};
        auto& batch = kept[group.kept];
        const auto begin = entries.begin() + static_cast<std::ptrdiff_t>(group.first), end = begin + group.count;
        const auto& camera = members[begin->member].camera; // the one with the lowest serial
        for (auto entry = begin; entry != end; ++entry)
        {
            entry->distance = distanceSquared(members[entry->member].anchor, camera);
            if (!std::isfinite(entry->distance)) entry->distance = -1;
        }
        std::sort(begin, end, [](const Entry& a, const Entry& b) { return a.distance != b.distance ? a.distance > b.distance : earlier(a, b); });
        out.id = batch.id;
        out.first = static_cast<std::uint32_t>(order.size());
        out.count = group.count;
        out.boxed = true;
        for (auto axis = 0; axis < 3; ++axis)
        {
            out.boxMin[axis] = std::numeric_limits<double>::max();
            out.boxMax[axis] = std::numeric_limits<double>::lowest();
        }
        const auto& head = members[begin->member];
        double inverse[9];
        const auto placed = invert(head.basis, inverse);
        auto signature = mix(0, group.count);
        auto anchors = 0;
        for (auto entry = begin; entry != end; ++entry)
        {
            const auto& member = members[entry->member];
            signature = mix(mix(signature, member.draw), member.serial);
            order.push_back(entry->member);
            const auto anchored = finite(member.anchor);
            anchors += anchored ? 1 : 0;
            for (auto row = 0; row < 3; ++row)
            {
                auto offset = 0.0;
                if (placed && entry != begin)
                    for (auto column = 0; column < 3; ++column) offset += inverse[row * 3 + column] * (member.origin[column] - head.origin[column]);
                offsets.push_back(offset);
                if (anchored) out.anchor[row] += member.anchor[row];
                out.boxMin[row] = std::min(out.boxMin[row], member.boxMin[row]);
                out.boxMax[row] = std::max(out.boxMax[row], member.boxMax[row]);
            }
            out.boxed &= member.boxed && finite(member.boxMin) && finite(member.boxMax);
        }
        for (auto axis = 0; axis < 3; ++axis)
        {
            out.anchor[axis] /= std::max(1, anchors);
            if (!out.boxed) out.boxMin[axis] = out.boxMax[axis] = 0;
        }
        signature = signature ? signature : 1;
        out.changed = batch.signature != signature;
        batch.signature = signature;
        batches.push_back(out);
    }
};

DrawBatches::DrawBatches() : impl_(std::make_unique<Impl>()) {}
DrawBatches::~DrawBatches() = default;

auto DrawBatches::needsMaterial(const Member* members, std::size_t count, std::uint8_t* needed) -> std::size_t
{
    auto& impl = *impl_;
    impl.rests.clear();
    impl.entries.resize(count);
    for (auto index = std::size_t{}; index < count; ++index)
        impl.rests.push_back(impl.entries[index].rest = restKey(members[index]));
    std::sort(impl.rests.begin(), impl.rests.end());
    auto result = std::size_t{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto same = std::equal_range(impl.rests.begin(), impl.rests.end(), impl.entries[index].rest);
        result += needed[index] = same.second - same.first > 1 ? 1 : 0;
    }
    return result;
}

auto DrawBatches::group(const Member* members, std::size_t count, const Options& options) -> bool
{
    if (count > kLbMaxMembers) return false;
    auto& impl = *impl_;
    impl.batches.clear();
    impl.order.clear();
    impl.offsets.clear();
    impl.released.clear();
    impl.hidden.clear();
    impl.owners.clear();
    impl.lone.assign(count, 0);
    impl.entries.assign(count, {});
    impl.chains.clear();
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto& entry = impl.entries[index];
        entry.member = static_cast<std::uint32_t>(index);
        entry.rest = restKey(members[index]);
        entry.key = mix(entry.rest, members[index].material);
        entry.key = entry.key ? entry.key : 1;
        entry.serial = members[index].serial;
        if (impl.chains.empty() || impl.chains.back() != members[index].chain) impl.chains.push_back(members[index].chain);
    }
    std::sort(impl.chains.begin(), impl.chains.end());
    impl.chains.erase(std::unique(impl.chains.begin(), impl.chains.end()), impl.chains.end());
    std::sort(impl.entries.begin(), impl.entries.end(), [](const Impl::Entry& a, const Impl::Entry& b) {
        return a.key != b.key ? a.key < b.key : Impl::earlier(a, b);
    });
    impl.findGroups(members, options);
    impl.assign(members);
    for (auto& group : impl.groups) impl.write(members, group);
    impl.kept.erase(std::remove_if(impl.kept.begin(), impl.kept.end(), [](const Impl::Kept& batch) { return batch.id == 0; }), impl.kept.end());
    return true;
}

auto DrawBatches::joinsAtOnce(std::uint64_t chain) -> bool
{
    auto& chains = impl_->chains;
    const auto place = std::lower_bound(chains.begin(), chains.end(), chain);
    if (place != chains.end() && *place == chain) return true;
    chains.insert(place, chain);
    return false;
}

auto DrawBatches::batches() const noexcept -> const std::vector<Batch>& { return impl_->batches; }
auto DrawBatches::order() const noexcept -> const std::vector<std::uint32_t>& { return impl_->order; }
auto DrawBatches::offsets() const noexcept -> const std::vector<double>& { return impl_->offsets; }
auto DrawBatches::lone() const noexcept -> const std::vector<std::uint8_t>& { return impl_->lone; }
auto DrawBatches::released() const noexcept -> const std::vector<std::uint64_t>& { return impl_->released; }
auto DrawBatches::hidden() const noexcept -> const std::vector<std::uint64_t>& { return impl_->hidden; }

void DrawBatches::failed(std::uint64_t batch) noexcept
{
    auto& kept = impl_->kept;
    kept.erase(std::remove_if(kept.begin(), kept.end(), [batch](const Impl::Kept& entry) { return entry.id == batch; }), kept.end());
}

void DrawBatches::clear() noexcept
{
    auto& impl = *impl_;
    impl.kept.clear();
    impl.batches.clear();
    impl.order.clear();
    impl.offsets.clear();
    impl.lone.clear();
    impl.released.clear();
    impl.hidden.clear();
    impl.chains.clear();
}

} // namespace liberafx::draw_batches
