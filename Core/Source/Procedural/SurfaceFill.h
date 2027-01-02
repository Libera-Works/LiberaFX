#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// #651: triangles inside closed lines (docs/design/fill.md). Knows nothing of letters, curves or meshes.
namespace liberafx::surface_fill {

struct Point {
    double x = 0, y = 0;
};
inline constexpr std::uint32_t kLbNoSource = 0xffffffffu;
inline constexpr std::uint32_t kLbMaxPoints = 65536;

struct Vertex {
    Point place;
    std::uint32_t source = kLbNoSource; // the first point of the lines at this place; none: a crossing or an inner point
    std::uint32_t inner = 0;            // 1: an inner point
};
struct Triangle {
    std::uint32_t corners[3]; // counter-clockwise, X to the right and Y up
};

enum class Holes : std::uint32_t {
    ByDirection,    // inside: the lines turn round the place in sum. A hole runs against its outline, as in a font
    EveryInnerLine, // inside: an odd number of lines lies round the place, whatever their direction
};

enum class Outcome : std::uint32_t {
    Ok,        // also without a triangle: lines that enclose nothing
    NotFinite,
    TooMany,   // points, triangles or crossings
    NoMemory,
};

// Fills lines that close by themselves: the last point of each joins its first one. Parts that overlap in one direction are one
// surface with Holes::ByDirection, and leave out what two of them cover with Holes::EveryInnerLine.
//
// All decisions are made in whole numbers on a grid of 2^20 steps, so that every compiler gives the same triangles. It is no
// error when lines cross, touch, lie on each other or have no length.
//
// Keeps its memory: the second call with lines of the same size takes none.
class Filler final {
public:
    // Line i has the points first[i] to first[i + 1]. spacing > 0 adds inner points about this far apart, and expects edge points that
    // are no farther apart. On an error the result is empty.
    Outcome fill(const Point* points, const std::uint32_t* first, std::uint32_t lines, double spacing = 0, Holes holes = Holes::ByDirection) noexcept;
    const std::vector<Vertex>& vertices() const noexcept { return vertices_; }
    const std::vector<Triangle>& triangles() const noexcept { return triangles_; }
    std::uint32_t crossings() const noexcept { return crossings_; } // places where the lines cross between two points
    // Lines with the surface on both sides of them: an author who wanted a hole there has to hear of it. One that touches the edge of the
    // surface does not count.
    std::uint32_t hiddenLines() const noexcept { return hidden_; }

private:
    struct Place {
        std::int64_t x, y;
    };
    // Counter-clockwise. Edge i lies opposite to corner i, from corner i + 1 to corner i + 2. turns: how often the lines run along
    // the edge in that direction, less those against it. An edge with 0 is free to be exchanged.
    struct Cell {
        std::int32_t corners[3], next[3], turns[3];
        std::int32_t inside; // the sum of the turns round it; after countTurns 0 or 1
    };
    struct Piece {
        std::int32_t from, to, turns;
    };
    struct Edge {
        std::int32_t cell, side;
    };

    Outcome run(const Point* points, const std::uint32_t* first, std::uint32_t lines, double spacing);
    void countHidden(const std::uint32_t* first, std::uint32_t lines);
    void clear();
    auto side(std::int32_t a, std::int32_t b, std::int32_t c) const -> std::int64_t; // > 0: c lies to the left of a to b
    auto inCircle(std::int32_t a, std::int32_t b, std::int32_t c, std::int32_t d) const -> bool;
    auto find(const Place& place, std::int32_t& edge) -> std::int32_t;
    auto insert(const Place& place, std::uint32_t source) -> std::int32_t;
    void setCell(std::int32_t cell, std::int32_t a, std::int32_t b, std::int32_t c);
    void join(std::int32_t cell, std::int32_t side, const Edge& other, std::int32_t turns);
    auto facing(const Edge& edge) const -> Edge;
    void exchange(std::int32_t cell, std::int32_t side);
    void settle();
    auto edgeBetween(std::int32_t from, std::int32_t to) const -> Edge;
    void addTurns(const Edge& edge, std::int32_t turns);
    void drawPiece(const Piece& piece);
    void countTurns();
    auto addInner(double spacing, std::size_t edgePoints) -> bool;
    void publish(const Point* points);

    std::vector<Place> places_;
    std::vector<std::uint32_t> sources_;
    std::vector<std::int32_t> cellOf_, numbers_, ids_; // ids_: the place of each point of the lines
    std::vector<Cell> cells_;
    std::vector<Edge> open_;
    std::vector<Piece> pieces_, crossed_;
    std::vector<std::uint32_t> bucketEnd_, bucket_;
    std::vector<Vertex> vertices_;
    std::vector<Triangle> triangles_;
    Point origin_;
    double step_ = 1;
    std::int32_t last_ = 0;
    std::uint32_t crossings_ = 0, hidden_ = 0;
    Holes holes_ = Holes::ByDirection;
};

}
