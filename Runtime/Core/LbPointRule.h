#pragma once

#include "liberafx/LbPointSet.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// Point Attributes (#106, docs/design/point-sets-attributes.md): a per-point value graph compiled by the editor
// into an "LFPA" binary — a table of host-computed inputs (index, count, fraction, U, V, Point Noise) followed by an
// ordinary Render Graph program ("LFRG") whose output is Color. The Render Graph evaluator runs it once per point
// when a Point Set is built, reading Position, Normal and Color as a Render Particle's position, velocity and color.
namespace liberafx::point_rule {

struct Rule;

// Core vertices: 18 floats a point (Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4), as LbPointSet stores them.
inline constexpr std::uint32_t kVertexFloats = 18;

// Parses and validates an LFPA binary. Returns null when it is invalid.
auto load(const void* bytes, std::size_t size) -> std::shared_ptr<Rule>;

// Runs the rule over count vertices and writes count RGBA colours. False when the VM fails.
auto run(Rule& rule, const float* vertices, std::uint32_t count, float* colors) -> bool;

// Runs the rule over a Point Set's points (rest values) and replaces its colours (PointSet::setColors).
auto apply(Rule& rule, point_set::PointSet& set) -> Result;

}
