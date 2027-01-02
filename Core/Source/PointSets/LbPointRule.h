#pragma once

#include "liberafx/engine/PointSets/LbPointSet.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Point Attributes (#106, docs/design/point-sets-attributes.md): a per-point value graph compiled by the editor
// into an "LFPA" binary — a table of host-computed inputs (index, count, fraction, U, V, Point Noise, #102 Point Texture lanes), an ordinary
// Render Graph program ("LFRG") whose outputs are Color, Normal when something is connected to it (#491), and the user
// columns (#107), then the user column table and the texture table (#102, docs/design/morph-colors.md). The Render Graph
// evaluator runs it once per point when a Point Set is built, reading Position, Normal and Color as a Render Particle's
// position, velocity and color.
namespace liberafx::point_rule {

struct Rule;

// #102 engine textures by asset identity (the host's PointSetMeshes::textures).
using Textures = std::vector<std::pair<std::string, std::shared_ptr<const point_set::Texture>>>;

// Core vertices: 18 floats a point (Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4), as LbPointSet stores them.
inline constexpr std::uint32_t kLbVertexFloats = 18;

// Parses and validates an LFPA binary. Returns null when it is invalid.
auto load(const void* bytes, std::size_t size) -> std::shared_ptr<Rule>;

// The user columns (#107) the rule writes.
auto columnCount(const Rule& rule) noexcept -> std::uint32_t;

// #102 the Engine Texture identities the rule's Point Texture nodes read (empty when it reads none).
auto textureIdentities(const Rule& rule) -> std::vector<std::string>;

// Runs the rule over count vertices and writes count RGBA colours, and, when user is not null, columnCount(rule) user
// columns one after another, 4 floats a point each. False when the VM fails.
// normals, when not null, gets 3 floats a point at length 1 (#491): the point's own one when the rule writes none or its result
// has no direction. Engine Textures read the textures given to the last apply (none: zeros).
auto run(Rule& rule, const float* vertices, std::uint32_t count, float* colors, float* user = nullptr, float* normals = nullptr) -> bool;

// Runs the rule over a Point Set's points (rest values) and replaces its colours (PointSet::setColors) and,
// when the rule writes them, its Normals (PointSet::setNormals; InvalidArgument for a curve). Engine Textures
// are looked up in `textures` (null or missing: zeros).
auto apply(Rule& rule, point_set::PointSet& set, const Textures* textures = nullptr) -> Result;

}
