using LiberaFx.Services.Bake;
using LiberaFx.Services.Native;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// A number of points spread evenly through the inside of a closed model (#658, docs/design/point-files.md §3). Many places inside are drawn by
/// chance, and each point takes the one that has the most room: the distance to the points before it, or twice the distance to the faces, as if a point
/// stood behind them. So there are no holes, the first points alone fill the model too, and no point stands on the skin. Inside is what the SDF bake
/// calls inside. The same file, number and seed give the same points.
/// </summary>
internal static class PointFileFill
{
    /// <summary>Each point looks at some hundred places. More balls than this nobody draws.</summary>
    public const int MostPoints = 100_000;

    // Places drawn for each point. With 4 the largest hole is a fifth larger, with 16 it is hardly smaller.
    private const int Places = 8, FewestPlaces = 2048;
    // The model is looked at in boxes first, so that a thin one does not waste its draws on the air around it.
    private const int Boxes = 32, MostRounds = 64;

    private readonly record struct Place(double X, double Y, double Z, double Depth);

    public static PointFileData Inside(PointFileData data, int count, int seed, IReadOnlySet<string> rotations)
    {
        if (data.Triangles.Length == 0) throw new InvalidDataException("The file has no faces, so it has no inside. Set Points to the vertices of the file.");
        var space = new Space(data);
        var places = Draw(space, count, seed);
        var order = Farthest(places, space, count);

        var positions = new double[count * 3];
        var skin = new PointFileSkin(data, count, rotations);
        Span<double> weights = stackalloc double[3];
        for (var point = 0; point < count; point++)
        {
            var place = places[order[point]];
            space.ToFile(place).CopyTo(positions, point * 3);
            skin.Set(point, space.Nearest(place, weights), weights);
        }
        return skin.With(positions);
    }

    /// <summary>The model with its longest side 1, from 0 on, so that the unit of the file changes nothing.</summary>
    private sealed class Space
    {
        private readonly double[] _low = [double.PositiveInfinity, double.PositiveInfinity, double.PositiveInfinity];
        private readonly double _scale;
        private readonly (double X, double Y, double Z)[] _points;
        private readonly int[] _corners;
        private readonly MeshDistance _distance;
        public double[] Size { get; } = new double[3];

        public Space(PointFileData data)
        {
            _corners = data.Triangles;
            double[] high = [double.NegativeInfinity, double.NegativeInfinity, double.NegativeInfinity];
            foreach (var corner in _corners)
                for (var lane = 0; lane < 3; lane++)
                {
                    var value = data.Positions[corner * 3 + lane];
                    (_low[lane], high[lane]) = (Math.Min(_low[lane], value), Math.Max(high[lane], value));
                }
            for (var lane = 0; lane < 3; lane++) Size[lane] = high[lane] - _low[lane];
            _scale = Size.Max();
            if (!(_scale > 0) || !double.IsFinite(_scale)) throw NoInside();
            for (var lane = 0; lane < 3; lane++) Size[lane] /= _scale;
            _points = new (double, double, double)[data.Count];
            for (var i = 0; i < _points.Length; i++)
                _points[i] = ((data.Positions[i * 3] - _low[0]) / _scale, (data.Positions[i * 3 + 1] - _low[1]) / _scale, (data.Positions[i * 3 + 2] - _low[2]) / _scale);
            var triangles = new (int, int, int)[_corners.Length / 3];
            for (var i = 0; i < triangles.Length; i++) triangles[i] = (_corners[i * 3], _corners[i * 3 + 1], _corners[i * 3 + 2]);
            _distance = new(new SdfBaker.Mesh(_points, triangles));
        }

        /// <summary>How deep a place lies inside; negative outside.</summary>
        public double Depth(double x, double y, double z) => -_distance.Signed(x, y, z);

        public double[] ToFile(Place place) => [_low[0] + place.X * _scale, _low[1] + place.Y * _scale, _low[2] + place.Z * _scale];

        /// <summary>The nearest face, and the weights of its corners at the place of it that is nearest.</summary>
        public int Nearest(Place place, Span<double> weights)
        {
            var (_, face) = _distance.Nearest(place.X, place.Y, place.Z);
            var (x, y, z) = _distance.Closest(face, place.X, place.Y, place.Z);
            Span<double> sides = stackalloc double[3];
            var sum = 0d;
            for (var corner = 0; corner < 3; corner++)
            {
                // The part of the face that lies across from the corner.
                var (a, b) = (_points[_corners[face * 3 + (corner + 1) % 3]], _points[_corners[face * 3 + (corner + 2) % 3]]);
                var (ux, uy, uz, vx, vy, vz) = (a.X - x, a.Y - y, a.Z - z, b.X - x, b.Y - y, b.Z - z);
                var (cx, cy, cz) = (uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx);
                sum += sides[corner] = Math.Sqrt(cx * cx + cy * cy + cz * cz);
            }
            for (var corner = 0; corner < 3; corner++) weights[corner] = sum > 0 ? sides[corner] / sum : 1 / 3d;
            return face;
        }
    }

    private static InvalidDataException NoInside() =>
        new("The model has no inside to spread points in. Its skin must be closed: close the holes in the tool that wrote it, or spread the points over the surface.");

    // Places by chance, equally many in every part of the inside.
    private static Place[] Draw(Space space, int count, int seed)
    {
        const double side = 1d / Boxes;
        var (across, up, deep) = (Steps(space.Size[0]), Steps(space.Size[1]), Steps(space.Size[2]));
        var holds = new bool[across * up * deep];
        Parallel.For(0, holds.Length, box =>
        {
            var (x, y, z) = Corner(box);
            holds[box] = space.Depth(x + side / 2, y + side / 2, z + side / 2) > -side * .8661; // half the diagonal
        });
        var boxes = Enumerable.Range(0, holds.Length).Where(box => holds[box]).ToArray();
        if (boxes.Length == 0) throw NoInside();

        // A round draws from all boxes alike, so only whole rounds are taken.
        var wanted = Math.Max(count * Places, FewestPlaces);
        var (round, found) = (new Place[wanted], new List<Place>(wanted));
        for (var rounds = 0; rounds < MostRounds && found.Count < wanted; rounds++)
        {
            var first = rounds * wanted;
            Parallel.For(0, wanted, i =>
            {
                double Chance(uint question) => CoreRandom.Unit((uint)seed, (uint)(first + i), question);
                var (x, y, z) = Corner(boxes[Math.Min((int)((i + Chance(0)) * boxes.Length / wanted), boxes.Length - 1)]);
                (x, y, z) = (x + Chance(1) * side, y + Chance(2) * side, z + Chance(3) * side);
                round[i] = new(x, y, z, space.Depth(x, y, z));
            });
            foreach (var place in round) if (place.Depth > 0) found.Add(place);
            // No hit in this many draws means that there is no inside.
            if (rounds == 7 && found.Count == 0) break;
        }
        return found.Count >= count ? [.. found] : throw NoInside();

        static int Steps(double size) => Math.Max(1, (int)Math.Ceiling(size * Boxes));
        (double X, double Y, double Z) Corner(int box) => (box % across * side, box / across % up * side, box / across / up * side);
    }

    // The places in the order in which each has the most room among those before it.
    private static int[] Farthest(Place[] places, Space space, int count)
    {
        var room = new double[places.Length]; // squared; negative when the place is taken
        var queue = new PriorityQueue<int, (double Room, int Place)>(places.Length, Comparer<(double Room, int Place)>.Create(
            (a, b) => a.Room != b.Room ? b.Room.CompareTo(a.Room) : a.Place.CompareTo(b.Place)));
        for (var i = 0; i < places.Length; i++)
        {
            room[i] = 4 * places[i].Depth * places[i].Depth;
            queue.Enqueue(i, (room[i], i));
        }
        var grid = new Grid(places, space.Size);
        var order = new int[count];
        for (var point = 0; point < count;)
        {
            var next = queue.Dequeue();
            // Its room became smaller since it was put in: back into the queue, at its right place.
            if (queue.TryPeek(out _, out var behind) && room[next] < behind.Room)
            {
                queue.Enqueue(next, (room[next], next));
                continue;
            }
            order[point++] = next;
            var (from, reach) = (places[next], Math.Sqrt(room[next]));
            room[next] = -1;
            // No place has more room than this one, so farther away nothing changes.
            grid.Each(from, reach, other =>
            {
                if (room[other] < 0) return;
                var (dx, dy, dz) = (places[other].X - from.X, places[other].Y - from.Y, places[other].Z - from.Z);
                room[other] = Math.Min(room[other], dx * dx + dy * dy + dz * dz);
            });
        }
        return order;
    }

    /// <summary>The places by the box that they lie in, about eight in each.</summary>
    private sealed class Grid
    {
        private readonly double _side;
        private readonly int _across, _up, _deep;
        private readonly int[] _first, _places;

        public Grid(Place[] places, double[] size)
        {
            _side = Math.Cbrt(Math.Max(size[0], .01) * Math.Max(size[1], .01) * Math.Max(size[2], .01) * 8 / places.Length);
            (_across, _up, _deep) = (Steps(size[0]), Steps(size[1]), Steps(size[2]));
            _first = new int[_across * _up * _deep + 1];
            foreach (var place in places) _first[Box(place) + 1]++;
            for (var box = 1; box < _first.Length; box++) _first[box] += _first[box - 1];
            _places = new int[places.Length];
            var next = _first.AsSpan(0, _first.Length - 1).ToArray();
            for (var i = 0; i < places.Length; i++) _places[next[Box(places[i])]++] = i;
        }

        private int Steps(double size) => Math.Max(1, (int)Math.Ceiling(size / _side));
        private int At(double value, int steps) => Math.Clamp((int)Math.Floor(value / _side), 0, steps - 1);
        private int Box(Place place) => (At(place.Z, _deep) * _up + At(place.Y, _up)) * _across + At(place.X, _across);

        public void Each(Place from, double reach, Action<int> visit)
        {
            var (left, right) = (At(from.X - reach, _across), At(from.X + reach, _across));
            for (var z = At(from.Z - reach, _deep); z <= At(from.Z + reach, _deep); z++)
                for (var y = At(from.Y - reach, _up); y <= At(from.Y + reach, _up); y++)
                {
                    var row = (z * _up + y) * _across;
                    for (var i = _first[row + left]; i < _first[row + right + 1]; i++) visit(_places[i]);
                }
        }
    }
}
