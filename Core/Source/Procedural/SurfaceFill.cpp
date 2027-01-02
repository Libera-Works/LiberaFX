#include "SurfaceFill.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <utility>

// A constrained Delaunay triangulation: every point goes into a mesh that covers a large square, then every line is drawn into it
// as edges, and the numbers of turns on the edges say which cells are inside.
namespace liberafx::surface_fill {

namespace {
constexpr std::int32_t kSquare = 4; // the corners of the large square are the first places
constexpr std::int64_t kGrid = std::int64_t{1} << 20;
constexpr auto after(std::int32_t i) { return i == 2 ? 0 : i + 1; }
constexpr auto before(std::int32_t i) { return i == 0 ? 2 : i - 1; }

// A sum of products of two numbers of 64 bits each, in 128 bits.
struct Wide {
    std::uint64_t low = 0, high = 0;

    void add(std::int64_t a, std::int64_t b)
    {
        const auto negative = (a < 0) != (b < 0);
        const auto x = a < 0 ? std::uint64_t{} - static_cast<std::uint64_t>(a) : static_cast<std::uint64_t>(a);
        const auto y = b < 0 ? std::uint64_t{} - static_cast<std::uint64_t>(b) : static_cast<std::uint64_t>(b);
        constexpr auto mask = std::uint64_t{0xffffffffu};
        const auto ll = (x & mask) * (y & mask), lh = (x & mask) * (y >> 32), hl = (x >> 32) * (y & mask);
        const auto middle = (ll >> 32) + (lh & mask) + (hl & mask);
        auto productLow = (ll & mask) | middle << 32;
        auto productHigh = (x >> 32) * (y >> 32) + (lh >> 32) + (hl >> 32) + (middle >> 32);
        if (negative)
        {
            productLow = std::uint64_t{} - productLow;
            productHigh = ~productHigh + (productLow == 0 ? 1u : 0u);
        }
        low += productLow;
        high += productHigh + (low < productLow ? 1u : 0u);
    }
    auto positive() const { return high >> 63 == 0 && (high | low) != 0; }
};
}

void Filler::clear()
{
    places_.clear(); sources_.clear(); cellOf_.clear(); ids_.clear(); cells_.clear(); open_.clear(); pieces_.clear(); crossed_.clear();
    vertices_.clear(); triangles_.clear();
    last_ = 0;
    crossings_ = hidden_ = 0;
}

auto Filler::side(std::int32_t a, std::int32_t b, std::int32_t c) const -> std::int64_t
{
    const auto &p = places_[a], &q = places_[b], &r = places_[c];
    return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
}

// d lies inside the circle through a, b and c, which are counter-clockwise.
auto Filler::inCircle(std::int32_t a, std::int32_t b, std::int32_t c, std::int32_t d) const -> bool
{
    const auto& o = places_[d];
    const auto from = [&](std::int32_t i) { return Place{places_[i].x - o.x, places_[i].y - o.y}; };
    const auto p = from(a), q = from(b), r = from(c);
    const auto square = [](const Place& v) { return v.x * v.x + v.y * v.y; };
    auto sum = Wide{};
    sum.add(square(p), q.x * r.y - q.y * r.x);
    sum.add(square(q), r.x * p.y - r.y * p.x);
    sum.add(square(r), p.x * q.y - p.y * q.x);
    return sum.positive();
}

void Filler::setCell(std::int32_t cell, std::int32_t a, std::int32_t b, std::int32_t c)
{
    auto& corners = cells_[cell].corners;
    corners[0] = a; corners[1] = b; corners[2] = c;
    cellOf_[a] = cellOf_[b] = cellOf_[c] = cell;
}

auto Filler::facing(const Edge& edge) const -> Edge
{
    const auto other = cells_[edge.cell].next[edge.side];
    if (other < 0) return {-1, 0};
    const auto& next = cells_[other].next;
    const auto from = cells_[edge.cell].corners[after(edge.side)];
    // Two cells can share two edges only through the same corners, so the corner decides.
    for (auto i = 0; i < 3; ++i)
        if (next[i] == edge.cell && cells_[other].corners[before(i)] == from) return {other, i};
    return {-1, 0};
}

// Puts two edges together; turns count in the direction of the first.
void Filler::join(std::int32_t cell, std::int32_t side, const Edge& other, std::int32_t turns)
{
    cells_[cell].next[side] = other.cell;
    cells_[cell].turns[side] = turns;
    if (other.cell < 0) return;
    cells_[other.cell].next[other.side] = cell;
    cells_[other.cell].turns[other.side] = -turns;
}

// The cell that holds the place; edge: the side it lies on, else -1. Never outside: the square is larger than the grid.
auto Filler::find(const Place& place, std::int32_t& edge) -> std::int32_t
{
    const auto sideOf = [&](const Cell& cell, std::int32_t i)
    {
        const auto &a = places_[cell.corners[after(i)]], &b = places_[cell.corners[before(i)]];
        return (b.x - a.x) * (place.y - a.y) - (b.y - a.y) * (place.x - a.x);
    };
    const auto holds = [&](std::int32_t cell)
    {
        edge = -1;
        for (auto i = 0; i < 3; ++i)
        {
            const auto s = sideOf(cells_[cell], i);
            if (s < 0) return false;
            if (s == 0) edge = i;
        }
        return true;
    };
    auto cell = last_;
    for (auto left = cells_.size() + 8, turn = std::size_t{}; left > 0; --left, ++turn)
    {
        auto moved = false;
        for (auto k = 0; k < 3 && !moved; ++k)
        {
            const auto i = static_cast<std::int32_t>((turn + k) % 3); // never the same order, so that a walk cannot go in a circle for long
            if (sideOf(cells_[cell], i) < 0)
            {
                cell = cells_[cell].next[i];
                moved = true;
            }
        }
        if (!moved)
        {
            (void)holds(cell);
            return cell;
        }
    }
    for (cell = 0; !holds(cell);) ++cell;
    return cell;
}

// Exchanges the edge of two cells for the other diagonal of their four corners.
void Filler::exchange(std::int32_t cell, std::int32_t side)
{
    const auto other = facing({cell, side});
    const auto one = cells_[cell], two = cells_[other.cell];
    const auto a = one.corners[side], b = one.corners[after(side)], c = one.corners[before(side)], d = two.corners[other.side];
    const auto ab = facing({cell, before(side)}), ca = facing({cell, after(side)});
    // In the other cell the edge runs from c to b: its corner c comes after d.
    const auto bd = facing({other.cell, after(other.side)}), dc = facing({other.cell, before(other.side)});
    const auto abTurns = one.turns[before(side)], caTurns = one.turns[after(side)];
    const auto bdTurns = two.turns[after(other.side)], dcTurns = two.turns[before(other.side)];
    setCell(cell, a, b, d);
    setCell(other.cell, a, d, c);
    join(cell, 0, bd, bdTurns);
    join(cell, 2, ab, abTurns);
    join(other.cell, 0, dc, dcTurns);
    join(other.cell, 1, ca, caTurns);
    join(cell, 1, {other.cell, 2}, 0);
}

// Exchanges the open edges until each free edge is the better one of the two diagonals.
void Filler::settle()
{
    while (!open_.empty())
    {
        const auto edge = open_.back();
        open_.pop_back();
        const auto& cell = cells_[edge.cell];
        if (cell.turns[edge.side] != 0 || cell.next[edge.side] < 0) continue;
        const auto other = facing(edge);
        if (!inCircle(cell.corners[0], cell.corners[1], cell.corners[2], cells_[other.cell].corners[other.side])) continue;
        exchange(edge.cell, edge.side);
        open_.push_back({edge.cell, 0});
        open_.push_back({edge.cell, 2});
        open_.push_back({other.cell, 0});
        open_.push_back({other.cell, 1});
    }
}

auto Filler::insert(const Place& place, std::uint32_t source) -> std::int32_t
{
    auto edge = -1;
    const auto cell = find(place, edge);
    last_ = cell;
    if (edge >= 0)
        for (const auto corner : cells_[cell].corners)
            if (places_[corner].x == place.x && places_[corner].y == place.y)
            {
                sources_[corner] = std::min(sources_[corner], source);
                return corner;
            }
    const auto added = static_cast<std::int32_t>(places_.size());
    places_.push_back(place);
    sources_.push_back(source);
    cellOf_.push_back(cell);
    const auto count = static_cast<std::int32_t>(cells_.size());
    const auto old = cells_[cell];
    if (edge < 0)
    {
        const Edge outer[] = {facing({cell, 0}), facing({cell, 1}), facing({cell, 2})};
        cells_.push_back(old);
        cells_.push_back(old);
        const std::int32_t made[] = {cell, count, count + 1};
        for (auto i = 0; i < 3; ++i) setCell(made[i], added, old.corners[after(i)], old.corners[before(i)]);
        for (auto i = 0; i < 3; ++i)
        {
            join(made[i], 0, outer[i], old.turns[i]);
            join(made[i], 1, {made[after(i)], 2}, 0);
            open_.push_back({made[i], 0});
        }
    }
    else
    {
        // The edge from b to c gets the new point; a and d lie opposite to it.
        const auto other = facing({cell, edge});
        const auto beyond = cells_[other.cell];
        const auto a = old.corners[edge], b = old.corners[after(edge)], c = old.corners[before(edge)], d = beyond.corners[other.side];
        const auto ab = facing({cell, before(edge)}), ca = facing({cell, after(edge)});
        const auto bd = facing({other.cell, after(other.side)}), dc = facing({other.cell, before(other.side)});
        const auto turns = old.turns[edge];
        cells_.push_back(old);
        cells_.push_back(beyond);
        const auto left = count, right = count + 1;
        setCell(cell, added, a, b);
        setCell(left, added, c, a);
        setCell(other.cell, added, b, d);
        setCell(right, added, d, c);
        join(cell, 0, ab, old.turns[before(edge)]);
        join(left, 0, ca, old.turns[after(edge)]);
        join(other.cell, 0, bd, beyond.turns[after(other.side)]);
        join(right, 0, dc, beyond.turns[before(other.side)]);
        join(cell, 2, {left, 1}, 0);
        join(other.cell, 1, {right, 2}, 0);
        join(cell, 1, {other.cell, 2}, turns); // from b to the new point
        join(left, 2, {right, 1}, turns);      // from the new point to c
        for (const auto i : {cell, left, other.cell, right}) open_.push_back({i, 0});
    }
    settle();
    return added;
}

auto Filler::edgeBetween(std::int32_t from, std::int32_t to) const -> Edge
{
    const auto start = cellOf_[from];
    auto cell = start;
    do
    {
        const auto& c = cells_[cell];
        const auto i = c.corners[0] == from ? 0 : c.corners[1] == from ? 1 : 2;
        if (c.corners[after(i)] == to) return {cell, before(i)};
        cell = c.next[after(i)];
    } while (cell >= 0 && cell != start);
    return {-1, 0};
}

void Filler::addTurns(const Edge& edge, std::int32_t turns)
{
    const auto other = facing(edge);
    cells_[edge.cell].turns[edge.side] += turns;
    cells_[other.cell].turns[other.side] -= turns;
}

// Makes the piece an edge of the mesh. Where it meets a point or another line it is cut, and the parts go back into the list.
void Filler::drawPiece(const Piece& piece)
{
    const auto a = piece.from, b = piece.to;
    const auto cut = [&](std::int32_t at)
    {
        if (at != b) pieces_.push_back({at, b, piece.turns});
        if (at != a) pieces_.push_back({a, at, piece.turns});
    };
    // The cell round a that the piece goes through.
    const auto start = cellOf_[a];
    auto at = Edge{start, 0};
    std::int32_t right = 0, left = 0;
    while (true)
    {
        const auto& c = cells_[at.cell];
        const auto i = c.corners[0] == a ? 0 : c.corners[1] == a ? 1 : 2;
        right = c.corners[after(i)];
        left = c.corners[before(i)];
        if (right == b) return addTurns({at.cell, before(i)}, piece.turns);
        const auto toRight = side(a, b, right), toLeft = side(a, b, left);
        if (toRight == 0 && toLeft > 0) return cut(right);
        at.side = i;
        if (toRight < 0 && toLeft > 0) break;
        at.cell = c.next[after(i)];
    }
    crossed_.clear();
    while (true)
    {
        const auto turns = cells_[at.cell].turns[at.side];
        if (turns != 0)
        {
            // The place where both lines cross, on the grid. It may be one of their ends, or a point that is there already.
            const auto &p = places_[a], &q = places_[b], &r = places_[right], &s = places_[left];
            const auto over = static_cast<double>((r.x - p.x) * (s.y - r.y) - (r.y - p.y) * (s.x - r.x));
            const auto under = static_cast<double>((q.x - p.x) * (s.y - r.y) - (q.y - p.y) * (s.x - r.x));
            const auto along = over / under;
            const auto place = Place{p.x + static_cast<std::int64_t>(std::floor(static_cast<double>(q.x - p.x) * along + .5)),
                p.y + static_cast<std::int64_t>(std::floor(static_cast<double>(q.y - p.y) * along + .5))};
            addTurns(at, -turns);
            const auto middle = insert(place, kLbNoSource);
            ++crossings_;
            if (middle != left) pieces_.push_back({middle, left, turns});
            if (middle != right) pieces_.push_back({right, middle, turns});
            return cut(middle);
        }
        crossed_.push_back({right, left, 0});
        at = facing(at);
        const auto ahead = cells_[at.cell].corners[at.side];
        if (ahead == b) break;
        const auto s = side(a, b, ahead);
        if (s == 0) return cut(ahead);
        // In this cell the edge runs from left to right, and the corner ahead lies opposite to it.
        at.side = s > 0 ? after(at.side) : before(at.side);
        (s > 0 ? left : right) = ahead;
    }
    // Free edges only: exchange them until none crosses the piece.
    for (auto next = std::size_t{}; next < crossed_.size(); ++next)
    {
        const auto pair = crossed_[next];
        const auto from = pair.from < kSquare ? pair.to : pair.from, to = pair.from < kSquare ? pair.from : pair.to;
        const auto edge = edgeBetween(from, to);
        const auto other = facing(edge);
        const auto one = cells_[edge.cell].corners[edge.side], two = cells_[other.cell].corners[other.side];
        if (side(one, from, two) <= 0 || side(one, two, to) <= 0)
        {
            crossed_.push_back(pair); // the four corners make no convex shape yet
            continue;
        }
        exchange(edge.cell, edge.side);
        if (one == a || one == b || two == a || two == b) continue;
        const auto s = side(a, b, one), t = side(a, b, two);
        if ((s > 0 && t < 0) || (s < 0 && t > 0)) crossed_.push_back({one, two, 0});
    }
    addTurns(edgeBetween(a, b), piece.turns);
}

// Starts outside, where the sum is 0; each edge with turns changes it.
void Filler::countTurns()
{
    constexpr auto unknown = std::numeric_limits<std::int32_t>::min();
    for (auto& cell : cells_) cell.inside = unknown;
    open_.clear();
    cells_[cellOf_[0]].inside = 0;
    open_.push_back({cellOf_[0], 0});
    while (!open_.empty())
    {
        const auto& cell = cells_[open_.back().cell];
        open_.pop_back();
        for (auto i = 0; i < 3; ++i)
        {
            if (cell.next[i] < 0 || cells_[cell.next[i]].inside != unknown) continue;
            cells_[cell.next[i]].inside = cell.inside - cell.turns[i];
            open_.push_back({cell.next[i], 0});
        }
    }
    // Each line changes the sum by 1 up or down, so the sum is odd exactly when the number of lines is.
    for (auto& cell : cells_) cell.inside = (holes_ == Holes::EveryInnerLine ? cell.inside & 1 : cell.inside) != 0 ? 1 : 0;
}

void Filler::countHidden(const std::uint32_t* first, std::uint32_t lines)
{
    // For each place: 1 when it has the surface round it, 2 when it lies on the edge of the surface or outside.
    numbers_.assign(places_.size(), 1);
    for (const auto& cell : cells_)
        if (cell.inside == 0)
            for (const auto corner : cell.corners) numbers_[corner] = 2;
    for (auto line = 0u; line < lines; ++line)
    {
        auto hidden = first[line + 1] - first[line] > 2;
        for (auto i = first[line]; i < first[line + 1] && hidden; ++i) hidden = numbers_[ids_[i]] == 1;
        hidden_ += hidden ? 1 : 0;
    }
}

// Rows of points, every second one moved by half a step, no closer than 0.6 of the spacing to a point of the edge.
auto Filler::addInner(double spacing, std::size_t edgePoints) -> bool
{
    auto low = Place{kGrid, kGrid}, high = Place{0, 0};
    for (auto i = std::size_t{kSquare}; i < edgePoints; ++i)
    {
        low = {std::min(low.x, places_[i].x), std::min(low.y, places_[i].y)};
        high = {std::max(high.x, places_[i].x), std::max(high.y, places_[i].y)};
    }
    const auto across = spacing / step_, up = across * .8660254037844386; // the height of a triangle with equal sides
    const auto width = static_cast<double>(high.x - low.x), height = static_cast<double>(high.y - low.y);
    if (!((width / across + 1) * (height / across + 1) < 1 << 20)) return false;
    const auto columns = static_cast<std::uint32_t>(width / across) + 1, rows = static_cast<std::uint32_t>(height / across) + 1;
    const auto columnOf = [&](double x) { return static_cast<std::uint32_t>(std::clamp(x / across, 0.0, columns - 1.0)); };
    const auto rowOf = [&](double y) { return static_cast<std::uint32_t>(std::clamp(y / across, 0.0, rows - 1.0)); };
    // The points of the edge by squares of one spacing.
    bucketEnd_.assign(std::size_t{columns} * rows + 1, 0);
    const auto squareOf = [&](const Place& p) { return rowOf(static_cast<double>(p.y - low.y)) * std::size_t{columns} + columnOf(static_cast<double>(p.x - low.x)); };
    for (auto i = std::size_t{kSquare}; i < edgePoints; ++i) ++bucketEnd_[squareOf(places_[i]) + 1];
    for (auto i = std::size_t{1}; i < bucketEnd_.size(); ++i) bucketEnd_[i] += bucketEnd_[i - 1];
    bucket_.resize(edgePoints);
    for (auto i = edgePoints; i-- > kSquare;) bucket_[--bucketEnd_[squareOf(places_[i]) + 1]] = static_cast<std::uint32_t>(i);
    // Each entry has moved to the start of its square; the next one's start is its end.
    const auto nearest = .36 * across * across;
    const auto free = [&](double x, double y)
    {
        const auto column = columnOf(x), row = rowOf(y);
        for (auto r = row > 0 ? row - 1 : 0; r <= std::min(row + 1, rows - 1); ++r)
            for (auto c = column > 0 ? column - 1 : 0; c <= std::min(column + 1, columns - 1); ++c)
            {
                const auto square = std::size_t{r} * columns + c;
                const auto end = square + 2 < bucketEnd_.size() ? bucketEnd_[square + 2] : edgePoints - kSquare;
                for (auto i = std::size_t{bucketEnd_[square + 1]}; i < end; ++i)
                {
                    const auto& p = places_[bucket_[i]];
                    const auto dx = static_cast<double>(p.x - low.x) - x, dy = static_cast<double>(p.y - low.y) - y;
                    if (dx * dx + dy * dy < nearest) return false;
                }
            }
        return true;
    };
    const auto lines = static_cast<std::uint32_t>(height / up);
    for (auto line = 1u; line <= lines; ++line)
    {
        const auto y = line * up, from = (line & 1u) != 0 ? across * .5 : across;
        for (auto i = 0u; from + i * across < width; ++i)
        {
            const auto x = from + i * across;
            if (!free(x, y)) continue;
            const auto place = Place{low.x + static_cast<std::int64_t>(std::floor(x + .5)), low.y + static_cast<std::int64_t>(std::floor(y + .5))};
            auto edge = -1;
            last_ = find(place, edge);
            if (cells_[last_].inside == 0) continue;
            if (places_.size() >= kLbMaxPoints + kSquare) return false;
            (void)insert(place, kLbNoSource);
        }
    }
    return true;
}

void Filler::publish(const Point* points)
{
    numbers_.assign(places_.size(), -1);
    for (const auto& cell : cells_)
        if (cell.inside != 0)
            for (const auto corner : cell.corners) numbers_[corner] = 0;
    // In the order of the lines; then the crossings and the inner points.
    const auto add = [&](std::size_t i)
    {
        if (numbers_[i] != 0) return;
        numbers_[i] = static_cast<std::int32_t>(vertices_.size()) + 1;
        const auto source = sources_[i];
        vertices_.push_back({source != kLbNoSource ? points[source] :
            Point{origin_.x + static_cast<double>(places_[i].x) * step_, origin_.y + static_cast<double>(places_[i].y) * step_}, source, 0});
    };
    for (const auto id : ids_) add(static_cast<std::size_t>(id));
    for (auto i = std::size_t{kSquare}; i < places_.size(); ++i) add(i);
    for (auto& number : numbers_) --number; // -2: not used
    for (const auto& cell : cells_)
    {
        if (cell.inside == 0) continue;
        // The smallest number first: how the mesh came about does not show.
        const auto& c = cell.corners;
        const auto i = c[0] < c[1] ? (c[0] < c[2] ? 0 : 2) : c[1] < c[2] ? 1 : 2;
        triangles_.push_back({{static_cast<std::uint32_t>(numbers_[c[i]]), static_cast<std::uint32_t>(numbers_[c[after(i)]]),
            static_cast<std::uint32_t>(numbers_[c[before(i)]])}});
    }
    std::sort(triangles_.begin(), triangles_.end(), [](const Triangle& a, const Triangle& b)
    { return std::lexicographical_compare(a.corners, a.corners + 3, b.corners, b.corners + 3); });
}

auto Filler::run(const Point* points, const std::uint32_t* first, std::uint32_t lines, double spacing) -> Outcome
{
    const auto count = lines == 0 ? 0u : first[lines];
    if (count > kLbMaxPoints) return Outcome::TooMany;
    if (!std::isfinite(spacing)) return Outcome::NotFinite;
    auto low = Point{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()}, high = Point{-low.x, -low.y};
    for (auto i = 0u; i < count; ++i)
    {
        const auto& p = points[i];
        if (!(std::abs(p.x) < 1e30 && std::abs(p.y) < 1e30)) return Outcome::NotFinite;
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    const auto size = count == 0 ? 0.0 : std::max(high.x - low.x, high.y - low.y);
    if (!(size > 1e-30)) return Outcome::Ok;
    // A power of two, so that the way to the grid and back rounds nothing but the place itself.
    auto exponent = 0;
    (void)std::frexp(size, &exponent);
    step_ = std::ldexp(1.0, exponent - 20);
    origin_ = low;
    for (const auto& corner : {Place{-kGrid, -kGrid}, Place{2 * kGrid, -kGrid}, Place{2 * kGrid, 2 * kGrid}, Place{-kGrid, 2 * kGrid}})
    {
        places_.push_back(corner);
        sources_.push_back(kLbNoSource);
        cellOf_.push_back(0);
    }
    cells_.resize(2);
    setCell(0, 0, 1, 2);
    setCell(1, 0, 2, 3);
    for (auto i = 0; i < 3; ++i) { join(0, i, {-1, 0}, 0); join(1, i, {-1, 0}, 0); }
    join(0, 1, {1, 2}, 0);
    ids_.resize(count);
    const auto onGrid = [&](double value, double from) { return static_cast<std::int64_t>(std::floor((value - from) / step_ + .5)); };
    // Every 2^n-th point first, then those halfway between: in the order of the lines a round one makes a fan with all its points.
    auto stride = 1u;
    while (stride < count) stride *= 2;
    for (auto start = 0u; stride > 0; start = stride /= 2)
        for (auto i = start; i < count; i += start == 0 ? stride : stride * 2)
            ids_[i] = insert({onGrid(points[i].x, low.x), onGrid(points[i].y, low.y)}, i);
    // Every cut makes shorter pieces; the number is a guard against lines that cross everywhere.
    auto left = std::size_t{count} * 64 + 1024;
    for (auto line = 0u; line < lines; ++line)
        for (auto i = first[line]; i < first[line + 1]; ++i)
        {
            pieces_.push_back({ids_[i], ids_[i + 1 < first[line + 1] ? i + 1 : first[line]], 1});
            while (!pieces_.empty())
            {
                if (left-- == 0 || places_.size() > kLbMaxPoints + std::size_t{kSquare}) return Outcome::TooMany;
                const auto piece = pieces_.back();
                pieces_.pop_back();
                if (piece.from != piece.to) drawPiece(piece);
            }
        }
    countTurns();
    countHidden(first, lines);
    for (auto cell = 0; cell < static_cast<std::int32_t>(cells_.size()); ++cell)
        for (auto i = 0; i < 3; ++i) open_.push_back({cell, i});
    settle();
    const auto edgePoints = places_.size();
    if (spacing > 0 && !addInner(spacing, edgePoints)) return Outcome::TooMany;
    publish(points);
    for (auto& vertex : vertices_) vertex.inner = 0;
    for (auto i = edgePoints; i < places_.size(); ++i)
        if (numbers_[i] >= 0) vertices_[numbers_[i]].inner = 1;
    return Outcome::Ok;
}

auto Filler::fill(const Point* points, const std::uint32_t* first, std::uint32_t lines, double spacing, Holes holes) noexcept -> Outcome
{
    auto outcome = Outcome::NoMemory;
    try
    {
        clear();
        holes_ = holes;
        outcome = run(points, first, lines, spacing);
    }
    catch (...)
    {
    }
    if (outcome != Outcome::Ok)
    {
        vertices_.clear();
        triangles_.clear();
        crossings_ = hidden_ = 0;
    }
    return outcome;
}

}
