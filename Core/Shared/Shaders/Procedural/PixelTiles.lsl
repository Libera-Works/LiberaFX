// Tiles and shapes of the image nodes (#348, docs/design/procedural-textures-2.md, section 5). Every tiling meets itself at the
// edges of the picture when its repeats are whole, and the number of rows is even for the kinds whose rows are shifted.
// Distances are measured in the picture, so a line is equally wide on every side of a stretched tile.
// Needs GpuShared/LiberaMath.lsl and PixelNoise.lsl. Compiled as C++ by liberafx_pixel_tile_tests.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// Tiles: 0 Hexagons, 1 Bricks, 2 Triangles, 3 Rhombuses. repeat.x is the number of tiles in a row, repeat.y the number of rows.

// How far the middle of a tile is from its nearest edge, in the picture's width: the distance that counts as 1.
float LiberaTileRadius(uint kind, float2 repeat)
{
    if (kind == 1u) return 0.5 / max(repeat.x, repeat.y);
    if (kind == 2u) return 1.0 / (repeat.y + 2.0 * length(float2(repeat.x, repeat.y * 0.5)));
    if (kind == 3u) return 0.5 / length(repeat);
    return 0.5 / max(repeat.x, length(float2(repeat.x * 0.5, repeat.y * 0.75)));
}
// Whole rows with an odd number are shifted by `shift` tiles.
float LiberaTileShift(float row, float shift) { return row - floor(row * 0.5) * 2.0 >= 0.5 ? shift : 0.0; }

// (distance to the edge: 0 at the edge, 1 in the middle; the tile's random value; its middle in UV, not wrapped).
// shift: how far every second row of bricks is moved, in bricks. turned: the rows run upwards.
float4 LiberaTiles(float2 uv, uint kind, float2 repeat, uint seed, float shift, bool turned)
{
    float2 p = (turned ? float2(uv.y, uv.x) : uv) * repeat;
    float2 middle = float2(0.0, 0.0);
    float2 cell = float2(0.0, 0.0);
    float2 period = float2(repeat.x * 2.0, repeat.y);
    float edge = 0.0;
    if (kind == 1u)
    {
        float row = floor(p.y);
        float moved = LiberaTileShift(row, shift);
        float column = floor(p.x - moved);
        middle = float2(column + moved + 0.5, row + 0.5);
        cell = float2(column * 2.0, row);
        float2 away = float2(abs(p.x - middle.x), abs(p.y - middle.y));
        edge = min((0.5 - away.x) / repeat.x, (0.5 - away.y) / repeat.y);
    }
    else if (kind == 2u)
    {
        float row = floor(p.y);
        float up = p.y - row;
        float moved = LiberaTileShift(row, 0.5);
        float skewed = p.x - moved - up * 0.5;
        float column = floor(skewed);
        float right = skewed - column;
        // The three edges as parts of the tile's height above each of them.
        bool down = right + up >= 1.0;
        float3 heights = down ? float3(1.0 - up, 1.0 - right, right + up - 1.0) : float3(up, right, 1.0 - right - up);
        float slope = length(float2(repeat.x, repeat.y * 0.5));
        edge = min(heights.x / repeat.y, min(heights.y, heights.z) / slope);
        // The place that is equally far from all three edges.
        float above = LiberaTileRadius(kind, repeat) * repeat.y;
        middle = float2(column + moved + (down ? 1.0 : 0.5), row + (down ? 1.0 - above : above));
        cell = float2(column * 2.0 + (down ? 1.0 : 0.0), row);
    }
    else if (kind == 3u)
    {
        float a = floor(p.x + p.y + 0.5);
        float b = floor(p.x - p.y + 0.5);
        middle = float2((a + b) * 0.5, (a - b) * 0.5);
        cell = middle * 2.0;
        period.y = repeat.y * 2.0;
        float2 away = float2(abs(p.x - middle.x), abs(p.y - middle.y));
        edge = (0.5 - away.x - away.y) / length(repeat);
    }
    else
    {
        // The nearer of the nearest middles in the two rows around the place.
        float low = floor(p.y);
        float lowMoved = LiberaTileShift(low, 0.5);
        float highMoved = 0.5 - lowMoved;
        float2 lower = float2(floor(p.x - lowMoved + 0.5) + lowMoved, low);
        float2 upper = float2(floor(p.x - highMoved + 0.5) + highMoved, low + 1.0);
        float2 toLower = p - lower;
        float2 toUpper = p - upper;
        bool first = toLower.x * toLower.x + toLower.y * toLower.y * 0.75 <= toUpper.x * toUpper.x + toUpper.y * toUpper.y * 0.75;
        middle = first ? lower : upper;
        cell = float2(middle.x * 2.0, middle.y);
        float2 away = float2(abs(p.x - middle.x), abs(p.y - middle.y));
        edge = min((0.5 - away.x) / repeat.x, (0.5 - away.x * 0.5 - away.y * 0.75) / length(float2(repeat.x * 0.5, repeat.y * 0.75)));
    }
    float value = LiberaNoiseUnit(LiberaNoiseHash(cell, period, seed ^ 0x68bc21ebu));
    middle = middle / repeat;
    if (turned) middle = float2(middle.y, middle.x);
    return float4(saturate(edge / LiberaTileRadius(kind, repeat)), value, middle.x, middle.y);
}

// A polygon, or a star whose corners between the tips lie at `dent` of its size. (distance to the edge: 1 in the middle, 0 at the
// edge, negative outside; how long 1 is, in UV; 0; 0). size: from the middle to a corner. A polygon stands on a flat side, whatever
// the number of its corners; a star has a tip above. turn: in radians, clockwise. roundness 0 to 1: at 1 the shape is a circle.
float4 LiberaShape(float2 uv, bool star, float2 middle, float size, float turn, float corners, float dent, float roundness)
{
    float2 p = uv - middle;
    float halfSide = 3.14159265 / corners;
    float angle = LiberaMathAtan2(p.x, -p.y) - turn - (star ? 0.0 : 3.14159265 + halfSide);
    // Every half side is the same one, mirrored and turned.
    angle = abs(angle - floor(angle / (halfSide * 2.0) + 0.5) * halfSide * 2.0);
    float2 place = float2(LiberaMathCos(angle), LiberaMathSin(angle)) * length(p);
    float2 tip = float2(size, 0.0);
    float2 between = float2(LiberaMathCos(halfSide), LiberaMathSin(halfSide)) * (star ? size * dent : size * LiberaMathCos(halfSide));
    float2 side = between - tip;
    float straight = tip.x * between.y / length(side);
    // A smaller shape with a round border around it. The straight sides stay where they were.
    tip = tip * (1.0 - roundness);
    side = side * (1.0 - roundness);
    float border = roundness * straight;
    float squared = dot(side, side);
    float2 from = place - tip;
    float away = length(from - side * saturate(dot(from, side) / squared));
    if (side.x * from.y - side.y * from.x < 0.0) away = -away;
    float deepest = length(tip + side * saturate(-dot(tip, side) / squared)) + border;
    return float4((away + border) / deepest, deepest, 0.0, 0.0);
}

// The edge of a tile or shape as a line or a filled area, 0 to 1. what: 0 to 3 the lines of that kind of tiles, 4 the outline of a
// shape, 5 a filled shape. row is the result of LiberaTiles or LiberaShape. width and softness are in its distance. A line that is thinner than
// a pixel gets weaker instead of flickering, and tiles smaller than a pixel become their mean.
float LiberaEdge(uint what, float4 row, float2 repeat, float width, float softness, float2 pixelSize)
{
    float unit = what < 4u ? LiberaTileRadius(what, repeat) : max(row.y, 0.000001);
    float pixel = max(max(pixelSize.x, pixelSize.y) / unit, 0.000001);
    if (what == 5u)
    {
        float t = saturate((row.x + pixel * 0.5) / (pixel + softness));
        return saturate(t * t * (3.0 - 2.0 * t));
    }
    float low = max(width - pixel * 0.5, 0.0);
    float high = width + pixel * 0.5 + softness;
    float s = saturate((abs(row.x) - low) / (high - low));
    float result = (1.0 - s * s * (3.0 - 2.0 * s)) * saturate((width * 2.0 + softness) / pixel);
    if (what < 4u && pixel > 0.5)
    {
        float inside = 1.0 - saturate(width + softness * 0.5);
        result = lerp(result, 1.0 - inside * inside, saturate(pixel - 0.5));
    }
    return saturate(result);
}

// (angle around the middle as a part of a whole turn, 0 up and clockwise; distance from the middle times scale).
float2 LiberaPolar(float2 uv, float2 middle, float turn, float scale)
{
    float2 p = uv - middle;
    float part = (p.x == 0.0 && p.y == 0.0 ? 0.0 : LiberaMathAtan2(p.x, -p.y)) * 0.159154943 - turn;
    return float2(part - floor(part), length(p) * scale);
}
