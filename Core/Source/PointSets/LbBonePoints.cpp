#include "liberafx/engine/PointSets/LbBonePoints.h"
#include "../Host/LbSpawnableHostInternal.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <numeric>
#include <utility>

// #165 (docs/design/bones.md): the rules of a bone list, and the bone slots of a host.
namespace liberafx::bone_points {
namespace bone_points_detail {
auto fold(std::string text) -> std::string
{
    for (auto& letter : text)
        if (letter >= 'A' && letter <= 'Z') letter = static_cast<char>(letter - 'A' + 'a');
    return text;
}

auto digit(char letter) noexcept -> bool { return letter >= '0' && letter <= '9'; }

// finger_2 before finger_10; 0 when only leading zeros differ (the caller then compares the text).
auto compareNatural(const std::string& a, const std::string& b) noexcept -> int
{
    auto i = std::size_t{}, j = std::size_t{};
    while (i < a.size() && j < b.size())
    {
        if (digit(a[i]) && digit(b[j]))
        {
            while (i < a.size() && a[i] == '0') ++i;
            while (j < b.size() && b[j] == '0') ++j;
            auto endA = i, endB = j;
            while (endA < a.size() && digit(a[endA])) ++endA;
            while (endB < b.size() && digit(b[endB])) ++endB;
            if (endA - i != endB - j) return endA - i < endB - j ? -1 : 1;
            for (; i < endA; ++i, ++j)
                if (a[i] != b[j]) return a[i] < b[j] ? -1 : 1;
            continue;
        }
        if (a[i] != b[j]) return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]) ? -1 : 1;
        ++i;
        ++j;
    }
    if (i == a.size() && j == b.size()) return 0;
    return i == a.size() ? -1 : 1;
}

auto distance(const std::string& a, const std::string& b) -> std::size_t
{
    auto row = std::vector<std::size_t>(b.size() + 1);
    std::iota(row.begin(), row.end(), std::size_t{});
    for (auto i = std::size_t{1}; i <= a.size(); ++i)
    {
        auto corner = row[0];
        row[0] = i;
        for (auto j = std::size_t{1}; j <= b.size(); ++j)
        {
            const auto above = row[j];
            row[j] = std::min({above + 1, row[j - 1] + 1, corner + (a[i - 1] == b[j - 1] ? 0 : 1)});
            corner = above;
        }
    }
    return row[b.size()];
}

// Up to three names that look like `wanted`, the nearest first.
auto similar(const std::string& wanted, const std::vector<std::string>& names) -> std::string
{
    const auto folded = fold(wanted);
    auto alike = std::vector<std::pair<std::size_t, std::string>>{};
    for (const auto& name : names)
    {
        const auto away = distance(folded, fold(name));
        if (away <= std::max<std::size_t>(2, folded.size() / 3)) alike.emplace_back(away, name);
    }
    std::sort(alike.begin(), alike.end());
    alike.erase(std::unique(alike.begin(), alike.end()), alike.end());
    auto text = std::string{};
    for (auto index = std::size_t{}; index < alike.size() && index < 3; ++index) text += (index ? ", " : "") + alike[index].second;
    return text;
}

// The names of a list, and the group of each.
auto split(const std::string& list, std::vector<std::uint32_t>& groups) -> std::vector<std::string>
{
    auto out = std::vector<std::string>{};
    auto group = std::uint32_t{};
    for (auto at = std::size_t{}; at <= list.size();)
    {
        const auto end = std::min(list.find_first_of(",;", at), list.size());
        auto first = at, last = end;
        const auto space = [](char letter) { return letter == ' ' || letter == '\t' || letter == '\r' || letter == '\n'; };
        while (first < last && space(list[first])) ++first;
        while (last > first && space(list[last - 1])) --last;
        if (first < last)
        {
            out.push_back(list.substr(first, last - first));
            groups.push_back(group);
        }
        if (end < list.size() && list[end] == ';') ++group;
        at = end + 1;
    }
    return out;
}
} // namespace bone_points_detail

auto choose(const std::string& list, const std::vector<std::string>& names) -> Choice
{
    using namespace bone_points_detail;
    auto out = Choice{};
    auto groups = std::vector<std::uint32_t>{};
    const auto entries = split(list, groups);
    const auto pattern = [](const std::string& entry) { return entry.find('*') != std::string::npos; };
    auto taken = std::vector<bool>(names.size());
    const auto warnTwice = [&](std::uint32_t bone) {
        if (std::count(names.begin(), names.end(), names[bone]) > 1)
            out.messages.push_back({"twice " + names[bone], "the skeleton has more than one '" + names[bone] + "'. The first one is used."});
    };
    // The plain names first: a pattern leaves out what they have, also when they come after it.
    auto plain = std::vector<std::uint32_t>(entries.size(), kLbMissingBone);
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        if (pattern(entries[index])) continue;
        auto found = std::find(names.begin(), names.end(), entries[index]);
        if (found == names.end())
            found = std::find_if(names.begin(), names.end(), [&, wanted = fold(entries[index])](const auto& name) { return fold(name) == wanted; });
        if (found == names.end()) continue;
        plain[index] = static_cast<std::uint32_t>(found - names.begin());
        // Every bone of this name is taken: a pattern does not bring the second one in.
        for (auto bone = std::size_t{}; bone < names.size(); ++bone)
            if (names[bone] == *found) taken[bone] = true;
    }
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        if (!pattern(entry))
        {
            const auto bone = plain[index];
            out.bones.push_back(bone);
            out.names.push_back(bone == kLbMissingBone ? entry : names[bone]);
            out.groups.push_back(groups[index]);
            if (bone != kLbMissingBone)
            {
                warnTwice(bone);
                continue;
            }
            const auto alike = similar(entry, names);
            out.messages.push_back({entry, "'" + entry + "' was not found. Its point keeps its number, and lines leave it out." +
                (alike.empty() ? std::string{} : " Similar names: " + alike + ".")});
            continue;
        }
        auto fits = std::vector<std::uint32_t>{};
        auto matched = false;
        for (const auto ignoreCase : {false, true})
        {
            if (matched) break;
            for (auto bone = std::uint32_t{}; bone < names.size(); ++bone)
            {
                if (!point_set::matchesPattern(entry, names[bone], ignoreCase)) continue;
                matched = true;
                if (taken[bone]) continue;
                fits.push_back(bone);
                for (auto same = std::size_t{bone}; same < names.size(); ++same)
                    if (names[same] == names[bone]) taken[same] = true;
            }
        }
        if (!matched) out.messages.push_back({entry, "no name fits '" + entry + "'."});
        std::sort(fits.begin(), fits.end(), [&](std::uint32_t a, std::uint32_t b) {
            const auto order = compareNatural(names[a], names[b]);
            return order != 0 ? order < 0 : names[a] < names[b];
        });
        for (const auto bone : fits)
        {
            out.bones.push_back(bone);
            out.names.push_back(names[bone]);
            out.groups.push_back(groups[index]);
            warnTwice(bone);
        }
    }
    if (out.bones.size() > kLbMaxBonePoints)
    {
        out.messages.push_back({"most", "the list makes " + std::to_string(out.bones.size()) + " points. Only the first " +
            std::to_string(kLbMaxBonePoints) + " are used."});
        out.bones.resize(kLbMaxBonePoints);
        out.names.resize(kLbMaxBonePoints);
        out.groups.resize(kLbMaxBonePoints);
    }
    return out;
}

auto setKey(const Read& read) -> std::string
{
    if (read.alive == kLbNoColumn && read.group == kLbNoColumn) return pointSetPointsKey(read.slot);
    return std::string("\x1f" "bones\x1f") + std::to_string(read.alive) + '\x1f' + std::to_string(read.group) + '\x1f' + read.slot;
}

namespace bone_points_detail {
// The points in effect space. Those of missing bones stay in the set and out of its chain; each group is a chain.
auto build(const Choice& choice, const std::vector<float>& positions, SlotSet& out) -> Result
{
    const auto count = choice.bones.size();
    auto vertices = std::vector<LiberaProceduralModelVertex>(count);
    auto chains = point_set::Chains{};
    chains.leaveOutGone = true;
    chains.keys.resize(count);
    for (auto point = std::size_t{}; point < count; ++point)
    {
        auto& vertex = vertices[point];
        std::copy_n(&positions[point * 3], 3, vertex.position);
        vertex.normal[1] = 1;
        vertex.tangent[0] = vertex.tangent[3] = 1;
        for (auto& channel : vertex.color) channel = 1;
        chains.keys[point] = point + 1;
        if (choice.bones[point] == kLbMissingBone) continue;
        chains.points.push_back(static_cast<std::uint32_t>(point));
        chains.strips.push_back(choice.groups[point]);
    }
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.vertexCount = static_cast<std::uint32_t>(count);
    auto set = std::make_shared<point_set::PointSet>();
    if (const auto result = set->configure(view); result != Result::Ok) return result;
    if (count)
        if (const auto result = set->setChains(std::move(chains)); result != Result::Ok) return result;
    if (count && (out.alive != kLbNoColumn || out.group != kLbNoColumn))
    {
        auto columns = std::vector<std::vector<float>>(point_set::kLbMaxUserColumns);
        const auto fill = [&](std::uint8_t column, auto value) {
            if (column == kLbNoColumn) return;
            columns[column].assign(count * 4, 0.0f);
            for (auto point = std::size_t{}; point < count; ++point) columns[column][point * 4] = value(point);
        };
        fill(out.alive, [&](std::size_t point) { return choice.bones[point] == kLbMissingBone ? 0.0f : 1.0f; });
        fill(out.group, [&](std::size_t point) { return static_cast<float>(choice.groups[point]); });
        if (const auto result = set->setUserColumns(std::move(columns)); result != Result::Ok) return result;
    }
    out.live = std::move(set);
    out.before.reset();
    return Result::Ok;
}

auto unknownSlot(const std::string& slot, const std::vector<std::string>& slots) -> std::string
{
    auto text = "the effect has no External Points slot '" + slot + "'.";
    if (slots.empty()) return text + " It has none.";
    text += " It has: ";
    for (auto index = std::size_t{}; index < slots.size(); ++index) text += (index ? ", " : "") + slots[index];
    return text + '.';
}
} // namespace bone_points_detail
} // namespace liberafx::bone_points

namespace liberafx {
auto SpawnableHost::setPointSetBones(const char* slot, const char* list, const char* names, std::uint32_t namesBytes,
    std::vector<std::uint32_t>& bones, std::string& message) noexcept -> Result
{
    using namespace bone_points;
    if (!slot || !*slot || std::strlen(slot) > 1024 || !list || (!names && namesBytes) || (namesBytes && names[namesBytes - 1] != 0))
        return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    try
    {
        bones.clear();
        message.clear();
        auto split = std::vector<std::string>{};
        for (auto at = std::uint32_t{}; at < namesBytes; at += static_cast<std::uint32_t>(split.back().size()) + 1) split.emplace_back(names + at);
        auto& slots = impl_->boneSlots;
        auto found = std::find_if(slots.begin(), slots.end(), [&](const auto& item) { return item.name == slot; });
        auto next = found == slots.end() ? Slot{} : *found;
        next.name = slot;
        const auto before = std::move(next.choice);
        const auto positions = std::move(next.positions);
        next.choice = choose(list, split);
        const auto count = next.choice.bones.size();
        next.positions.assign(count * 3, 0.0f);
        // A point that keeps its name keeps its place until the next pose.
        for (auto point = std::size_t{}; point < count && point < before.names.size(); ++point)
            if (next.choice.names[point] == before.names[point]) std::copy_n(&positions[point * 3], 3, &next.positions[point * 3]);
        for (const auto& item : next.choice.messages)
        {
            if (std::find(next.said.begin(), next.said.end(), item.about) != next.said.end()) continue;
            next.said.push_back(item.about);
            message += (message.empty() ? "" : "\n") + item.text;
        }
        if (found == slots.end())
        {
            // The package decides who reads the slot, so this is asked once.
            auto known = pointSetPointSlots();
            if (std::find(known.begin(), known.end(), next.name) != known.end()) next.sets.push_back({setKey({next.name, {}})});
            for (const auto& read : pointSetBoneReads())
            {
                if (std::find(known.begin(), known.end(), read.slot) == known.end()) known.push_back(read.slot);
                if (read.slot == next.name) next.sets.push_back({setKey(read), read.alive, read.group});
            }
            if (next.sets.empty()) message += (message.empty() ? "" : "\n") + bone_points_detail::unknownSlot(next.name, known);
        }
        const auto missing = [](std::uint32_t a, std::uint32_t b) { return (a == kLbMissingBone) == (b == kLbMissingBone); };
        const auto same = next.chosen && before.names == next.choice.names && before.groups == next.choice.groups &&
            std::equal(before.bones.begin(), before.bones.end(), next.choice.bones.begin(), next.choice.bones.end(), missing);
        next.chosen = true;
        bones = next.choice.bones;
        if (!same)
        {
            next.posed = false;
            for (auto& set : next.sets)
                if (const auto result = bone_points_detail::build(next.choice, next.positions, set); result != Result::Ok) return result;
            for (const auto& set : next.sets) publishSharedPointSet(set.key, set.live);
        }
        if (found == slots.end()) slots.push_back(std::move(next));
        else *found = std::move(next);
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetBonePose(const char* slot, const float* matrices, std::uint32_t count) noexcept -> Result
{
    using namespace bone_points;
    if (!slot || (!matrices && count)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    auto& slots = impl_->boneSlots;
    const auto found = std::find_if(slots.begin(), slots.end(), [&](const auto& item) { return item.name == slot; });
    if (found == slots.end() || found->choice.bones.size() != count) return Result::InvalidArgument;
    try
    {
        auto& positions = found->next;
        positions = found->positions;
        for (auto point = std::size_t{}; point < count; ++point)
        {
            if (found->choice.bones[point] == kLbMissingBone) continue;
            const auto* matrix = matrices + point * 12;
            if (!std::all_of(matrix, matrix + 12, [](float value) { return std::isfinite(value); })) return Result::InvalidArgument;
            // The place in a transform converts as a place does.
            double place[3] = {matrix[3], matrix[7], matrix[11]};
            if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Position, false, place, 3, place) != Result::Ok)
                return Result::InvalidArgument;
            for (auto axis = 0; axis < 3; ++axis) positions[point * 3 + axis] = static_cast<float>(place[axis] + 0.0); // never -0
        }
        // A character that stands still costs no new set (and no new GPU block).
        if (found->posed && positions == found->positions) return Result::Ok;
        // The list is the same, so only the places change. The set before the live one is free when every world has taken
        // the live one; a set that a reader still holds is never written.
        for (auto& item : found->sets)
        {
            auto set = std::move(item.before);
            if (set && set.use_count() == 1) std::atomic_thread_fence(std::memory_order_acquire);
            else set = std::make_shared<point_set::PointSet>(*item.live);
            if (const auto result = set->reposition(positions.data(), static_cast<std::uint32_t>(count)); result != Result::Ok) return result;
            publishSharedPointSet(item.key, set);
            item.before = std::exchange(item.live, std::move(set));
        }
        found->positions.swap(positions);
        found->posed = true;
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}
}
