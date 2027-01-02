#pragma once

#include "liberafx/LiberaFX.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// Custom Topology (custom-topology-plan): a per-point rule graph compiled by the
// editor into an "LFTP" binary. The binary is a table of host-computed inputs
// (index, count, nearest point, birth offset) followed by an ordinary Render Graph
// program ("LFRG") whose outputs are Link To, Width and Color. The Render Graph
// evaluator is the Topology VM: it runs the graph once per live point.
namespace liberafx::ribbon_custom {

struct Rule;

struct Segment final {
    LiberaRibbonPoint from{};
    LiberaRibbonPoint to{};
    std::uint64_t fromId = 0, toId = 0; // #193: the joined points' ids
};

// Parses and validates an LFTP binary. Returns null when it is invalid.
auto load(const void* bytes, std::size_t size) -> std::shared_ptr<Rule>;

// #98: the rule graph reads the age, the life or the normalized age of its point.
auto readsTiming(const Rule& rule) -> bool;

// Runs the rule over the live particles sorted by id (birth order: index 0 is the
// oldest) and returns one segment per distinct link. False when the VM fails.
// timing: the age and life of each of them, in the same order, or null for 0.
// time: what its Time nodes read, the seconds the scope has run (#389).
auto build(Rule& rule, const std::vector<LiberaCpuParticleSnapshot>& ordered, const LiberaCpuParticleTiming* timing, double time,
    std::vector<Segment>& out) -> bool;

}
