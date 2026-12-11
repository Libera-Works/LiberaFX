#pragma once

#include "liberafx/LbPointSet.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// Point Attributes (#106, docs/design/point-sets-attributes.md): a per-point value graph compiled by the editor
// into an "LFPA" binary — a table of host-computed inputs (index, count, fraction, U, V, Point Noise), an ordinary
// Render Graph program ("LFRG") whose outputs are Color and the user columns (#107), then the user column table. The Render Graph evaluator runs it once per point
// when a Point Set is built, reading Position, Normal and Color as a Render Particle's position, velocity and color.
namespace liberafx::point_rule {

struct Rule;

// Core vertices: 18 floats a point (Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4), as LbPointSet stores them.
inline constexpr std::uint32_t kLbVertexFloats = 18;

// Parses and validates an LFPA binary. Returns null when it is invalid.
auto load(const void* bytes, std::size_t size) -> std::shared_ptr<Rule>;

// The user columns (#107) the rule writes.
auto columnCount(const Rule& rule) noexcept -> std::uint32_t;

// Runs the rule over count vertices and writes count RGBA colours, and, when user is not null, columnCount(rule) user
// columns one after another, 4 floats a point each. False when the VM fails.
auto run(Rule& rule, const float* vertices, std::uint32_t count, float* colors, float* user = nullptr) -> bool;

// Runs the rule over a Point Set's points (rest values) and replaces its colours (PointSet::setColors).
auto apply(Rule& rule, point_set::PointSet& set) -> Result;

}
