#include "liberafx/engine/Math/LbSharedName.h"
#include "liberafx/engine/PointSets/LbBonePoints.h"
#include "../Host/LbSpawnableHostInternal.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include <algorithm>
#include <array>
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

auto setKey(const Read& read) -> PointSetKey
{
    const auto& columns = read.columns;
    const auto none = [](std::uint32_t column) { return column == kLbNoColumn; };
    if (none(columns.alive) && none(columns.group) && none(columns.rotation) && none(columns.velocity)) return pointSetPointsKey(read.name);
    auto values = std::uint64_t{};
    for (const auto column : {columns.alive, columns.group, columns.rotation, columns.velocity})
        values = values << 14 | (none(column) ? point_set::kLbMaxUserColumns : column);
    static_assert(point_set::kLbMaxUserColumns == (1u << 14) - 1);
    // Which rotation it is makes no difference where nobody reads it.
    return pointSetBonesKey(read.name, values << 1 | (columns.absolute && !none(columns.rotation) ? 1u : 0u));
}

void Pose::resize(std::size_t points)
{
    positions.assign(points * 3, 0.0f);
    for (auto* turned : {&rotations, &turns})
    {
        turned->assign(points * 4, 0.0f);
        for (auto point = std::size_t{}; point < points; ++point) (*turned)[point * 4 + 3] = 1;
    }
}

void Pose::copyPoint(const Pose& from, std::size_t point)
{
    std::copy_n(&from.positions[point * 3], 3, &positions[point * 3]);
    std::copy_n(&from.rotations[point * 4], 4, &rotations[point * 4]);
    std::copy_n(&from.turns[point * 4], 4, &turns[point * 4]);
}

void Motion::resize(std::size_t points)
{
    velocities.assign(points * 4, 0.0f);
    places.assign(points * 3, 0.0);
    known.assign(points, 0);
}

void Motion::copyPoint(const Motion& from, std::size_t point)
{
    std::copy_n(&from.velocities[point * 4], 4, &velocities[point * 4]);
    std::copy_n(&from.places[point * 3], 3, &places[point * 3]);
    known[point] = from.known[point];
}

auto Slot::readsAbsolute() const noexcept -> bool
{
    return std::any_of(sets.begin(), sets.end(), [](const auto& set) { return set.columns.rotation != kLbNoColumn && set.columns.absolute; });
}

auto Slot::readsTurns() const noexcept -> bool
{
    return std::any_of(sets.begin(), sets.end(), [](const auto& set) { return set.columns.rotation != kLbNoColumn && !set.columns.absolute; });
}

auto Slot::readsVelocity() const noexcept -> bool
{
    return std::any_of(sets.begin(), sets.end(), [](const auto& set) { return set.columns.velocity != kLbNoColumn; });
}

namespace bone_points_detail {
// The points in effect space. Those of missing bones stay in the set and out of its chain; each group is a chain.
auto build(const Slot& slot, SlotSet& out) -> Result
{
    const auto& choice = slot.choice;
    const auto& columnsOf = out.columns;
    const auto count = choice.bones.size();
    auto vertices = std::vector<LiberaProceduralModelVertex>(count);
    auto chains = point_set::Chains{};
    chains.leaveOutGone = true;
    chains.keys.resize(count);
    for (auto point = std::size_t{}; point < count; ++point)
    {
        auto& vertex = vertices[point];
        std::copy_n(&slot.pose.positions[point * 3], 3, vertex.position);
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
    if (count && out.key != pointSetPointsKey(slot.id))
    {
        auto last = std::uint32_t{};
        for (const auto column : {columnsOf.alive, columnsOf.group, columnsOf.rotation, columnsOf.velocity})
            last = column == kLbNoColumn ? last : std::max(last, column);
        auto columns = std::vector<std::vector<float>>(last + std::size_t{1});
        const auto fill = [&](std::uint32_t column, auto value) {
            if (column == kLbNoColumn) return;
            columns[column].assign(count * 4, 0.0f);
            for (auto point = std::size_t{}; point < count; ++point) columns[column][point * 4] = value(point);
        };
        fill(columnsOf.alive, [&](std::size_t point) { return choice.bones[point] == kLbMissingBone ? 0.0f : 1.0f; });
        fill(columnsOf.group, [&](std::size_t point) { return static_cast<float>(choice.groups[point]); });
        if (columnsOf.rotation != kLbNoColumn) columns[columnsOf.rotation] = columnsOf.absolute ? slot.pose.rotations : slot.pose.turns;
        if (columnsOf.velocity != kLbNoColumn) columns[columnsOf.velocity] = slot.motion.velocities;
        if (const auto result = set->setUserColumns(std::move(columns)); result != Result::Ok) return result;
    }
    out.live = std::move(set);
    out.before.reset();
    return Result::Ok;
}

// The rotation in a 3x3 matrix (row-major, column vectors, host axes) that may have a scale, as a quaternion in the
// effect's axes. False when a scale of 0 left no rotation. The axes stay as near to the matrix's as they can.
auto rotationOf(const double matrix[9], const HostToEffect& map, float out[4]) noexcept -> bool
{
    double axis[3][3]; // the columns
    for (auto column = 0; column < 3; ++column)
        for (auto row = 0; row < 3; ++row) axis[column][row] = matrix[row * 3 + column];
    const auto dot = [](const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto unit = [&](double* value) {
        const auto length = std::sqrt(dot(value, value));
        if (!(length > 1e-12) || !std::isfinite(length)) return false;
        for (auto lane = 0; lane < 3; ++lane) value[lane] /= length;
        return true;
    };
    for (auto& value : axis)
        if (!unit(value)) return false;
    for (auto column = 1; column < 3; ++column)
    {
        for (auto before = 0; before < column; ++before)
        {
            const auto along = dot(axis[column], axis[before]);
            for (auto lane = 0; lane < 3; ++lane) axis[column][lane] -= along * axis[before][lane];
        }
        if (!unit(axis[column])) return false;
    }
    const double cross[3] = {axis[0][1] * axis[1][2] - axis[0][2] * axis[1][1], axis[0][2] * axis[1][0] - axis[0][0] * axis[1][2],
        axis[0][0] * axis[1][1] - axis[0][1] * axis[1][0]};
    // A mirrored bone (a scale below 0) has no rotation of its own: all three axes are turned round.
    const auto side = dot(cross, axis[2]) < 0 ? -1.0 : 1.0;
    const auto at = [&](int row, int column) { return side * axis[column][row]; };
    double turn[4];
    const auto trace = at(0, 0) + at(1, 1) + at(2, 2);
    if (trace > 0)
    {
        const auto s = 2 * std::sqrt(trace + 1);
        turn[0] = (at(2, 1) - at(1, 2)) / s;
        turn[1] = (at(0, 2) - at(2, 0)) / s;
        turn[2] = (at(1, 0) - at(0, 1)) / s;
        turn[3] = s / 4;
    }
    else
    {
        const auto i = at(0, 0) >= at(1, 1) && at(0, 0) >= at(2, 2) ? 0 : at(1, 1) >= at(2, 2) ? 1 : 2;
        const auto j = (i + 1) % 3, k = (i + 2) % 3;
        const auto s = 2 * std::sqrt(std::max(0.0, 1 + at(i, i) - at(j, j) - at(k, k)));
        turn[i] = s / 4;
        turn[j] = (at(j, i) + at(i, j)) / s;
        turn[k] = (at(k, i) + at(i, k)) / s;
        turn[3] = (at(k, j) - at(j, k)) / s;
    }
    double effect[3];
    map.turn(turn, map.mirror, effect);
    // One of the two quaternions of a rotation, so that every engine gives the same numbers: w is not below 0. At half a
    // turn, where w is 0, the first axis that counts is above 0.
    auto first = turn[3];
    for (auto lane = 0; lane < 3 && std::abs(first) < 1e-6; ++lane) first = effect[lane];
    const auto sign = first < 0 ? -1.0 : 1.0;
    for (auto lane = 0; lane < 3; ++lane) out[lane] = static_cast<float>(effect[lane] * sign + 0.0);
    out[3] = static_cast<float>(turn[3] * sign);
    return true;
}

// now * inverse(rest) of the 3x3 parts of two 3x4 matrices. False when rest has no inverse.
auto turnSince(const float* rest, const float* now, double out[9]) noexcept -> bool
{
    double r[9], n[9];
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column)
        {
            r[row * 3 + column] = rest[row * 4 + column];
            n[row * 3 + column] = now[row * 4 + column];
        }
    const double inverse[9] = {r[4] * r[8] - r[5] * r[7], r[2] * r[7] - r[1] * r[8], r[1] * r[5] - r[2] * r[4],
        r[5] * r[6] - r[3] * r[8], r[0] * r[8] - r[2] * r[6], r[2] * r[3] - r[0] * r[5],
        r[3] * r[7] - r[4] * r[6], r[1] * r[6] - r[0] * r[7], r[0] * r[4] - r[1] * r[3]};
    const auto determinant = r[0] * inverse[0] + r[1] * inverse[3] + r[2] * inverse[6];
    if (determinant == 0 || !std::isfinite(determinant)) return false;
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column)
        {
            auto sum = 0.0;
            for (auto lane = 0; lane < 3; ++lane) sum += n[row * 3 + lane] * inverse[lane * 3 + column];
            out[row * 3 + column] = sum / determinant;
        }
    return true;
}

// The velocities of a slot after `seconds` of effect time, with its owner at `owner` (effect space to the world, metres).
// True when one of them is another than before. A pause keeps them, and the way that was made in it is no speed.
auto moveSlot(Slot& slot, const std::array<double, 16>& owner, double seconds, bool jumped) noexcept -> bool
{
    auto& motion = slot.motion;
    // The world's velocity in the owner's space: the Owner Matrix gives the world's again, also with a scale.
    const double linear[9] = {owner[0], owner[1], owner[2], owner[4], owner[5], owner[6], owner[8], owner[9], owner[10]};
    const double inverse[9] = {linear[4] * linear[8] - linear[5] * linear[7], linear[2] * linear[7] - linear[1] * linear[8],
        linear[1] * linear[5] - linear[2] * linear[4], linear[5] * linear[6] - linear[3] * linear[8],
        linear[0] * linear[8] - linear[2] * linear[6], linear[2] * linear[3] - linear[0] * linear[5],
        linear[3] * linear[7] - linear[4] * linear[6], linear[1] * linear[6] - linear[0] * linear[7],
        linear[0] * linear[4] - linear[1] * linear[3]};
    const auto determinant = linear[0] * inverse[0] + linear[1] * inverse[3] + linear[2] * inverse[6];
    auto changed = false;
    for (auto point = std::size_t{}; point < slot.choice.bones.size(); ++point)
    {
        const auto* position = &slot.pose.positions[point * 3];
        auto* before = &motion.places[point * 3];
        auto* velocity = &motion.velocities[point * 4];
        const auto there = slot.posed && slot.choice.bones[point] != kLbMissingBone;
        const auto begins = !there || !motion.known[point] || jumped || determinant == 0;
        double way[3];
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto* row = &owner[static_cast<std::size_t>(axis) * 4];
            const auto place = row[0] * position[0] + row[1] * position[1] + row[2] * position[2] + row[3];
            way[axis] = place - before[axis];
            before[axis] = place;
        }
        motion.known[point] = there;
        if (!begins && seconds <= 0) continue;
        for (auto axis = 0; axis < 3; ++axis)
        {
            const auto value = begins ? 0.0
                : (inverse[axis * 3] * way[0] + inverse[axis * 3 + 1] * way[1] + inverse[axis * 3 + 2] * way[2]) / determinant / seconds;
            const auto stored = std::isfinite(static_cast<float>(value)) ? static_cast<float>(value + 0.0) : 0.0f;
            changed |= stored != velocity[axis];
            velocity[axis] = stored;
        }
    }
    return changed;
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
    bones.clear();
    message.clear();
    const auto id = sharedName(slot);
    if (!id) return Result::Ok; // a refused name: no slot
    try
    {
        auto split = std::vector<std::string>{};
        for (auto at = std::uint32_t{}; at < namesBytes; at += static_cast<std::uint32_t>(split.back().size()) + 1) split.emplace_back(names + at);
        auto& slots = impl_->boneSlots;
        auto found = std::find_if(slots.begin(), slots.end(), [&](const auto& item) { return item.id == id; });
        auto next = found == slots.end() ? bone_points::Slot{} : *found;
        next.name = slot;
        next.id = id;
        const auto before = std::move(next.choice);
        const auto pose = std::move(next.pose);
        const auto motion = std::move(next.motion);
        next.choice = choose(list, split);
        const auto count = next.choice.bones.size();
        next.pose.resize(count);
        next.motion.resize(count);
        // A point that keeps its name keeps its place until the next pose.
        for (auto point = std::size_t{}; point < count && point < before.names.size(); ++point)
            if (next.choice.names[point] == before.names[point])
            {
                next.pose.copyPoint(pose, point);
                next.motion.copyPoint(motion, point);
            }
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
            if (std::find(known.begin(), known.end(), next.name) != known.end()) next.sets.push_back({pointSetPointsKey(id)});
            for (const auto& read : pointSetBoneReads())
            {
                if (std::find(known.begin(), known.end(), read.slot) == known.end()) known.push_back(read.slot);
                if (read.slot == next.name) next.sets.push_back({setKey(read), read.columns});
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
                if (const auto result = bone_points_detail::build(next, set); result != Result::Ok) return result;
            for (const auto& set : next.sets) publishSharedPointSet(set.key, set.live);
        }
        if (found == slots.end()) slots.push_back(std::move(next));
        else *found = std::move(next);
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::pointSetBoneTurns(const char* slot) const noexcept -> bool { return slot && pointSetBoneTurns(sharedName(slot)); }

auto SpawnableHost::pointSetBoneTurns(NameId slot) const noexcept -> bool
{
    const auto& slots = impl_->boneSlots;
    const auto found = std::find_if(slots.begin(), slots.end(), [&](const auto& item) { return item.id == slot; });
    return found != slots.end() && found->readsTurns();
}

auto SpawnableHost::setPointSetBonePose(const char* slot, const float* matrices, std::uint32_t count, const float* bones,
    const float* rest) noexcept -> Result
{
    return slot ? setPointSetBonePose(sharedName(slot), matrices, count, bones, rest) : Result::InvalidArgument;
}

auto SpawnableHost::setPointSetBonePose(NameId slot, const float* matrices, std::uint32_t count, const float* bones,
    const float* rest) noexcept -> Result
{
    using namespace bone_points;
    if (!matrices && count) return Result::InvalidArgument;
    if (!slot && !count) return Result::Ok; // the slot that setPointSetBones refused
    if (impl_->operationActive) return Result::Busy;
    auto& slots = impl_->boneSlots;
    const auto found = std::find_if(slots.begin(), slots.end(), [&](const auto& item) { return item.id == slot; });
    if (found == slots.end() || found->choice.bones.size() != count) return Result::InvalidArgument;
    const auto absolute = found->readsAbsolute(), turns = found->readsTurns();
    if (turns && count && (!bones || !rest)) return Result::InvalidArgument;
    try
    {
        auto& next = found->next;
        next = found->pose;
        const auto map = HostToEffect(impl_->coordinateBasis);
        const auto finite = [](const float* matrix) { return std::all_of(matrix, matrix + 12, [](float value) { return std::isfinite(value); }); };
        for (auto point = std::size_t{}; point < count; ++point)
        {
            if (found->choice.bones[point] == kLbMissingBone) continue;
            const auto* matrix = matrices + point * 12;
            if (!finite(matrix)) return Result::InvalidArgument;
            // The place in a transform converts as a place does.
            double place[3] = {matrix[3], matrix[7], matrix[11]};
            if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Position, false, place, 3, place) != Result::Ok)
                return Result::InvalidArgument;
            for (auto axis = 0; axis < 3; ++axis) next.positions[point * 3 + axis] = static_cast<float>(place[axis] + 0.0); // never -0
            // A bone that is scaled to nothing keeps the rotation it had.
            if (absolute)
            {
                const double own[9] = {matrix[0], matrix[1], matrix[2], matrix[4], matrix[5], matrix[6], matrix[8], matrix[9], matrix[10]};
                (void)bone_points_detail::rotationOf(own, map, &next.rotations[point * 4]);
            }
            if (turns)
            {
                const auto *now = bones + point * 12, *before = rest + point * 12;
                if (!finite(now) || !finite(before)) return Result::InvalidArgument;
                double since[9];
                if (bone_points_detail::turnSince(before, now, since)) (void)bone_points_detail::rotationOf(since, map, &next.turns[point * 4]);
            }
        }
        // A character that stands still costs no new set (and no new GPU block).
        if (found->posed && next == found->pose) return Result::Ok;
        std::swap(found->pose, next);
        found->posed = true;
        // How fast the points move is known when the time of the step is.
        found->fresh = true;
        return found->readsVelocity() ? Result::Ok : publishBonePose(*found);
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

// The list is the same, so only the values change. The set before the live one is free when every world has taken the live
// one; a set that a reader still holds is never written.
auto SpawnableHost::publishBonePose(bone_points::Slot& slot) -> Result
{
    using bone_points::kLbNoColumn;
    const auto count = static_cast<std::uint32_t>(slot.choice.bones.size());
    for (auto& item : slot.sets)
    {
        auto set = std::move(item.before);
        if (set && set.use_count() == 1) std::atomic_thread_fence(std::memory_order_acquire);
        else set = std::make_shared<point_set::PointSet>(*item.live);
        if (const auto result = set->reposition(slot.pose.positions.data(), count); result != Result::Ok) return result;
        const auto& columns = item.columns;
        if (count && columns.rotation != kLbNoColumn)
            if (const auto result = set->writeUserColumn(columns.rotation, (columns.absolute ? slot.pose.rotations : slot.pose.turns).data()); result != Result::Ok)
                return result;
        if (count && columns.velocity != kLbNoColumn)
            if (const auto result = set->writeUserColumn(columns.velocity, slot.motion.velocities.data()); result != Result::Ok) return result;
        publishSharedPointSet(item.key, set);
        item.before = std::exchange(item.live, std::move(set));
    }
    slot.fresh = false;
    return Result::Ok;
}

auto SpawnableHost::setBoneOwner(const double* matrix, bool jumped) noexcept -> Result
{
    if (!matrix) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    impl_->boneOwnerJumped = jumped;
    impl_->ownerJumped = impl_->ownerJumped || jumped;
    return convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Transform, false, matrix, 16, impl_->boneOwner.data());
}

auto SpawnableHost::moveBonePoints(double seconds) noexcept -> Result
{
    const auto jumped = std::exchange(impl_->boneOwnerJumped, false);
    try
    {
        for (auto& slot : impl_->boneSlots)
        {
            if (!slot.readsVelocity()) continue;
            const auto moved = bone_points::bone_points_detail::moveSlot(slot, impl_->boneOwner, seconds, jumped);
            if (!moved && !slot.fresh) continue;
            if (const auto result = publishBonePose(slot); result != Result::Ok) return result;
        }
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}
}
