#pragma once
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/PointSets/LbPointSetKey.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// #165 bones and sockets as the points of one effect (docs/design/bones.md). An engine hands over the names its skeleton
// has; these rules say which points a list makes and which name each of them follows. The same in every engine.
namespace liberafx::point_set {
class PointSet;
}
namespace liberafx::bone_points {
inline constexpr std::uint32_t kLbMaxBonePoints = 256, kLbMissingBone = 0xffffffffu, kLbMaxListBytes = 4096;

// What a list means on one skeleton. Point n is entry n of both vectors.
struct Choice final {
    std::vector<std::uint32_t> bones; // the index in the skeleton's names, or kLbMissingBone
    std::vector<std::string> names;   // the name as the skeleton has it, or as the list has it when it is missing
    std::vector<std::uint32_t> groups; // the group of the list, from 0; never falls from one point to the next
    struct Message { std::string about, text; }; // about: what it is said of, so that it is said once
    std::vector<Message> messages;
};

// The list is names with commas. A plain name always makes one point, also when it is missing or written twice. A name
// with '*' (anywhere) makes a point of every name that fits and that no plain name and no earlier pattern has, sorted by
// name with numbers read as numbers. Names are compared exactly, then without upper and lower case when nothing was
// found; of two bones with one name the first counts. ';' starts the next group: a line joins the points of one group. A
// group may be empty and keeps its number. At most kLbMaxBonePoints points stay.
LIBERA_RUNTIME_CORE_API Choice choose(const std::string& list, const std::vector<std::string>& names);

// The user columns that a reader of a bone slot wants filled. kLbNoColumn: nothing reads that value, so nobody makes it.
// Rotation is a quaternion in the owner's space: absolute, the bone's or the socket's own axes, or how far the bone has
// turned since its rest pose. Velocity is in metres a second, in the owner's space, with the movement of the owner in it.
inline constexpr std::uint32_t kLbNoColumn = 0xffff;
struct Columns final {
    std::uint32_t alive = kLbNoColumn, group = kLbNoColumn, rotation = kLbNoColumn, velocity = kLbNoColumn;
    bool absolute = false;
};

// A Point Set of the package that reads a bone slot (table kind 16), and the list the package brings, which counts while
// the placed effect has none for the slot. Without columns: External Points of a slot (kind 7), which reads the places only.
struct Read final {
    std::string slot, list;
    Columns columns;
    NameId name; // the slot's, a shared name
};
// The host's key of the set that such a read gets.
LIBERA_RUNTIME_CORE_API PointSetKey setKey(const Read& read);

// The set that one kind of read gets: the one the worlds read, and the one before it. A new pose is written into that one
// when no reader holds it any more.
struct SlotSet final {
    PointSetKey key;
    Columns columns;
    std::shared_ptr<point_set::PointSet> live, before;
};

// Where the points of a slot are, in effect space. A point that never had a bone is at 0 and not turned.
struct Pose final {
    std::vector<float> positions; // xyz a point
    std::vector<float> rotations; // xyzw a point, absolute; as it began while no set reads it
    std::vector<float> turns;     // xyzw a point, since the rest pose; as it began while no set reads it
    void resize(std::size_t points);
    void copyPoint(const Pose& from, std::size_t point);
    bool operator==(const Pose& other) const noexcept {
        return positions == other.positions && rotations == other.rotations && turns == other.turns;
    }
};

// The movement of the points of a slot. A point has a speed from its second step on: the first one says where it was.
struct Motion final {
    std::vector<float> velocities;  // xyz and 0 a point, effect space, metres a second
    std::vector<double> places;     // xyz a point in the world, metres, at the last step
    std::vector<std::uint8_t> known; // 1: places has the point
    void resize(std::size_t points);
    void copyPoint(const Motion& from, std::size_t point);
};

// One bone slot of a host: what its list chose, and where its points were last.
struct Slot final {
    std::string name;
    NameId id;
    Choice choice;
    bool chosen = false, posed = false;
    bool fresh = false; // a pose came in that no set has yet; the next advance makes them, with the velocity
    std::vector<std::string> said;   // what a message was already given about
    Pose pose, next; // next: the pose that comes in
    Motion motion;
    std::vector<SlotSet> sets;
    bool readsAbsolute() const noexcept;
    bool readsTurns() const noexcept;
    bool readsVelocity() const noexcept;
};
}
