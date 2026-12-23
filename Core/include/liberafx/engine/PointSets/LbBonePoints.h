#pragma once
#include "liberafx/engine/Host/LbRuntimeResult.h"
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
inline constexpr std::uint32_t kLbMaxBonePoints = 256, kLbMissingBone = 0xffffffffu;

// What a list means on one skeleton. Point n is entry n of both vectors.
struct Choice final {
    std::vector<std::uint32_t> bones; // the index in the skeleton's names, or kLbMissingBone
    std::vector<std::string> names;   // the name as the skeleton has it, or as the list has it when it is missing
    struct Message { std::string about, text; }; // about: what it is said of, so that it is said once
    std::vector<Message> messages;
};

// The list is names with commas. A plain name always makes one point, also when it is missing or written twice. A name
// with '*' (anywhere) makes a point of every name that fits and that no plain name and no earlier pattern has, sorted by
// name with numbers read as numbers. Names are compared exactly, then without upper and lower case when nothing was
// found; of two bones with one name the first counts. ';' (groups) is refused with a message and makes no points.
// At most kLbMaxBonePoints points stay.
LIBERA_RUNTIME_CORE_API Choice choose(const std::string& list, const std::vector<std::string>& names);

// One bone slot of a host: what its list chose, and where its points were last.
struct Slot final {
    std::string name;
    Choice choice;
    bool chosen = false, posed = false;
    std::vector<float> positions;    // xyz a point, effect space (0 before its first pose)
    std::vector<std::string> said;   // what a message was already given about
    // The set the worlds read, and the one before it: a new pose is written into that one when no reader holds it any more.
    std::shared_ptr<point_set::PointSet> live, before;
    std::vector<float> next; // the positions of the pose that comes in
    std::string key;         // the name of the set in the host
};
}
