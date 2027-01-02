#pragma once

#include "LbWorldField.h"

#include <cstdint>
#include <vector>

// SDF Field (#111, docs/design/sdf.md): the parts of world_field::bind / pack / sample for Kind::Sdf.
namespace liberafx::world_field::detail
{
void bindSdf(const Definition &definition, const Matrix &world, Binding &binding) noexcept;
// p and the outputs are in world space.
void sampleSdf(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
               double nearest[3], std::uint32_t needs = NeedAll) noexcept;
// The words of a block whose header and field rows take `fixed`: the rows as zeros, and behind them the grids of every SDF Field
// (world_field_pack::StillWords), which are not written again when out has them already. Returns where the first grid is.
std::uint32_t packSdfGrids(const std::vector<Binding> *bindings, std::size_t fixed, std::vector<std::uint32_t> &out);
// Appends the SDF's data block to out and fills the field words at base (see world_field::pack). grid: where the first grid of its
// shapes is; moved on to that of the next Field.
void packSdf(const Binding &binding, std::vector<std::uint32_t> &out, std::size_t base, std::uint32_t &grid);
std::uint32_t sdfGridKey(const bake::Data &grid) noexcept;

// The signed distance in the Field's local space (local metres).
double sdfLocalDistance(const Binding &binding, const double q[3]) noexcept;
// The distance of the shapes at a local point (also used to bake shapes into a grid).
double sdfShapesDistance(const std::vector<SdfShape> &shapes, const double q[3]) noexcept;
} // namespace liberafx::world_field::detail
