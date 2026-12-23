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
// shape, 5 a filled shape, 6 the lines of a sphere's cells (repeat.x: the cells around it). row is the result of LiberaTiles or LiberaShape. width and softness are in its distance. A line that is thinner than
// a pixel gets weaker instead of flickering, and tiles smaller than a pixel become their mean.
float LiberaEdge(uint what, float4 row, float2 repeat, float width, float softness, float2 pixelSize)
{
    bool tiled = what < 4u || what == 6u;
    float unit = what < 4u ? LiberaTileRadius(what, repeat) : max(row.y, 0.000001);
    if (what == 6u)
    {
        // In radians: half the way between two middles, and how much of the sphere a pixel is at the middle of this cell.
        unit = 2.7678718 / repeat.x;
        pixelSize = float2(pixelSize.x * 6.28318531 * LiberaMathSin(3.14159265 * row.w), pixelSize.y * 3.14159265);
    }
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
    if (tiled && pixel > 0.5)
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

// ---- A sphere, whose UV goes once around it (u) and from the lower pole to the upper one (v), as the Sphere of a Procedural Model has it.

// The arc sine of one weight of a face, times the sine of the angle between two corners.
float LiberaSphereArc(float weight)
{
    float x = saturate(weight * 0.894427191);
    return LiberaMathAtan2(x, sqrt(max(1.0 - x * x, 0.0)));
}
// Hexagons on a sphere: the places nearest to the points of a triangle grid on an icosahedron, one of whose 12 corners is at
// each pole. The cells at the corners have five sides, as no sphere has hexagons alone. parts: how many cells an edge of the icosahedron
// has; there are 5 * parts cells around the middle and 10 * parts * parts + 2 in all. The result is as that of LiberaTiles, with the
// middle in UV and near the place, also over the seam. The sphere is folded to a tenth: half of one of the five sectors, above the equator.
float4 LiberaSphereTiles(float2 uv, float parts, uint seed)
{
    float height = -LiberaMathCos(3.14159265 * saturate(uv.y));
    float reach = sqrt(max(1.0 - height * height, 0.0));
    // The lower half is the upper one, mirrored and turned by half a sector.
    bool low = height < 0.0;
    float around = uv.x - floor(uv.x) + (low ? 0.1 : 0.0);
    float sector = floor(around * 5.0);
    float inside = around * 5.0 - sector - 0.5;
    float side = inside < 0.0 ? -1.0 : 1.0;
    float turn = abs(inside) * 1.25663706;
    float3 place = float3(reach * LiberaMathCos(turn), abs(height), reach * LiberaMathSin(turn));
    // The face, and the weights of its three corners: that at the pole, the two between the equator and the pole, two below the equator.
    float3 weights = float3(place.y - 0.618033989 * place.x, 0.690983006 * place.x - 0.951056516 * place.z, 0.690983006 * place.x + 0.951056516 * place.z);
    float3 first = float3(0.0, 1.0, 0.0);
    float3 second = float3(0.723606798, 0.447213595, -0.525731112);
    float3 third = float3(0.723606798, 0.447213595, 0.525731112);
    bool cap = weights.x >= 0.0;
    bool pointsUp = false;
    if (!cap)
    {
        float both = 0.309016994 * place.x + 0.618033989 * place.y;
        weights = float3(both - 0.951056516 * place.z, both + 0.951056516 * place.z, 0.618033989 * place.x - place.y);
        pointsUp = weights.x < 0.0;
        first = second;
        second = third;
        third = float3(0.894427191, -0.447213595, 0.0);
        if (pointsUp)
        {
            weights = float3(0.5 * place.x + place.y + 0.363271264 * place.z, 0.809016994 * place.x - 0.618033989 * place.y - 0.587785252 * place.z,
                0.951056516 * place.z - 0.309016994 * place.x - 0.618033989 * place.y);
            first = second;
            second = third;
            third = float3(0.276393202, -0.447213595, 0.850650808);
        }
    }
    // Arcs instead of straight lengths: the cells are nearly of one size.
    weights = float3(LiberaSphereArc(weights.x), LiberaSphereArc(weights.y), LiberaSphereArc(weights.z));
    weights = weights * (parts / (weights.x + weights.y + weights.z));
    // The nearest point of the grid: whole numbers whose sum is parts. The one that was rounded most makes up the sum.
    float3 whole = floor(weights + 0.5);
    float3 rounded = abs(whole - weights);
    float left = parts - whole.x - whole.y - whole.z;
    if (rounded.x >= rounded.y && rounded.x >= rounded.z) whole.x = whole.x + left;
    else if (rounded.y >= rounded.z) whole.y = whole.y + left;
    else whole.z = whole.z + left;
    float3 off = weights - whole;
    float edge = 1.0 - max(abs(off.x - off.y), max(abs(off.y - off.z), abs(off.z - off.x)));
    // A whole number for each cell, the same from every face that has a part of it: the ring from the pole, and the place in the
    // ring in half cells.
    float ring = cap ? parts - whole.x : parts + whole.z + (pointsUp ? whole.y : 0.0);
    float width = cap ? ring : parts;
    float beside = cap ? whole.z - whole.y : pointsUp ? whole.x + 2.0 * whole.z : whole.y - whole.x;
    float column = (2.0 * sector + 1.0) * width + side * beside - (low ? width : 0.0);
    float period = max(10.0 * width, 1.0);
    column = column - floor(column / period) * period;
    if (low) ring = 3.0 * parts - ring;
    float value = LiberaNoiseUnit(LiberaNoiseHash(float2(column, ring), float2(10.0 * parts, 4.0 * parts), seed ^ 0x68bc21ebu));
    // The middle: the arcs of the grid's point back to a direction.
    float3 arcs = whole * (1.10714872 / parts);
    float3 middle = first * LiberaMathSin(arcs.x) + second * LiberaMathSin(arcs.y) + third * LiberaMathSin(arcs.z);
    float outward = length(float2(middle.x, middle.z));
    float middleU = (sector + 0.5) * 0.2 - (low ? 0.1 : 0.0);
    if (outward > 0.00001) middleU = middleU + side * LiberaMathAtan2(middle.z, middle.x) * 0.159154943;
    float middleV = LiberaMathAtan2(outward, -middle.y) * 0.318309886;
    if (low) middleV = 1.0 - middleV;
    middleU = middleU - floor(middleU - uv.x + 0.5);
    return float4(saturate(edge), value, middleU, middleV);
}

// What LiberaPolar is on a plane, along the surface of the sphere: (angle around the middle; distance from it, where 1 is the
// opposite side, times scale), or `asPlace` the place itself with the middle at 0.5, x along u and y along v.
float2 LiberaSpherePolar(float2 uv, float2 middle, float turn, float scale, bool asPlace)
{
    float a = 3.14159265 * saturate(uv.y);
    float b = 3.14159265 * saturate(middle.y);
    float around = 6.28318531 * (uv.x - middle.x);
    float reachA = LiberaMathSin(a);
    float reachB = LiberaMathSin(b);
    float heightA = LiberaMathCos(a);
    float heightB = LiberaMathCos(b);
    float ahead = LiberaMathCos(around);
    float2 to = float2(reachA * LiberaMathSin(around), reachA * heightB * ahead - heightA * reachB);
    float sideways = length(to);
    float away = LiberaMathAtan2(sideways, heightA * heightB + reachA * reachB * ahead) * 0.318309886 * scale;
    if (asPlace) return to * (away / max(sideways, 0.0000001)) + 0.5;
    float part = (sideways == 0.0 ? 0.0 : LiberaMathAtan2(to.x, -to.y)) * 0.159154943 - turn;
    return float2(part - floor(part), away);
}
