// The noises of the image nodes (docs/design/procedural-textures-2.md, section 3), by their usual definitions. Every
// kind tiles: the hash wraps its cell at the scale, for each axis. All numbers that move a cell are whole or a short
// binary fraction, so both edges of a picture give the same bits. Hash values are divided by powers of two only: compilers
// turn a division by a constant into a multiplication, which is exact for those. No hardware sine or integer remainder.
// Needs GpuShared/LiberaMath.lsl. Compiled as C++ by liberafx_pixel_noise_tests.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// Kinds: 0 White, 1 Value, 2 Perlin, 3 Simplex, 4 Worley F1 (its cell value is Voronoi cells), 5 Worley F2, 6 Worley
// F2 - F1, 7 Voronoi borders, 8 Gabor, 9 fBm, 10 Turbulence, 11 Ridged multifractal.
// Distances of the Worley kinds: 0 Euclidean, 1 Manhattan, 2 Chebyshev. Voronoi borders are always Euclidean.

// A cell is given as whole floats. The half keeps the floor right on GPUs whose division is not exact.
uint LiberaNoiseHash(float2 cell, float2 period, uint seed)
{
    float2 wrapped = cell - floor((cell + 0.5) / period) * period;
    uint h = (uint(wrapped.x) * 0x8da6b343u) ^ (uint(wrapped.y) * 0xd8163841u) ^ (seed * 0x9e3779b9u);
    h = h ^ (h >> 16u);
    h = h * 0x7feb352du;
    h = h ^ (h >> 15u);
    h = h * 0x846ca68bu;
    return h ^ (h >> 16u);
}
float LiberaNoiseUnit(uint h) { return float(h >> 8u) / 16777216.0; }
float2 LiberaNoisePair(uint h) { return float2(float(h & 65535u), float(h >> 16u)) / 65536.0; }
float2 LiberaNoiseFade(float2 t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
// offset along a direction of any angle: half a turn from the upper bits, the other half by the sign.
float LiberaNoiseGradient(uint h, float2 offset)
{
    float angle = (float(h >> 8u) / 16777216.0 - 0.5) * 3.14159265;
    float along = LiberaMathFKernelCos(angle) * offset.x + LiberaMathFKernelSin(angle) * offset.y;
    return (h & 1u) != 0u ? -along : along;
}

float LiberaNoiseWhite(float2 p, float2 period, uint seed) { return LiberaNoiseUnit(LiberaNoiseHash(floor(p), period, seed)); }

float LiberaNoiseValue(float2 p, float2 period, uint seed)
{
    float2 cell = floor(p);
    float2 t = LiberaNoiseFade(p - cell);
    float a = LiberaNoiseUnit(LiberaNoiseHash(cell, period, seed));
    float b = LiberaNoiseUnit(LiberaNoiseHash(cell + float2(1.0, 0.0), period, seed));
    float c = LiberaNoiseUnit(LiberaNoiseHash(cell + float2(0.0, 1.0), period, seed));
    float d = LiberaNoiseUnit(LiberaNoiseHash(cell + float2(1.0, 1.0), period, seed));
    return lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y);
}

// -1 to 1.
float LiberaNoisePerlin(float2 p, float2 period, uint seed)
{
    float2 cell = floor(p);
    float2 f = p - cell;
    float2 t = LiberaNoiseFade(f);
    float a = LiberaNoiseGradient(LiberaNoiseHash(cell, period, seed), f);
    float b = LiberaNoiseGradient(LiberaNoiseHash(cell + float2(1.0, 0.0), period, seed), f - float2(1.0, 0.0));
    float c = LiberaNoiseGradient(LiberaNoiseHash(cell + float2(0.0, 1.0), period, seed), f - float2(0.0, 1.0));
    float d = LiberaNoiseGradient(LiberaNoiseHash(cell + float2(1.0, 1.0), period, seed), f - float2(1.0, 1.0));
    return lerp(lerp(a, b, t.x), lerp(c, d, t.x), t.y) * 1.41421356;
}

// One corner of Simplex. Rows of corners are one apart, and each row is half a corner further than the one below.
float LiberaNoiseSimplexCorner(float2 corner, float2 p, float2 period, uint seed)
{
    float2 offset = p - float2(corner.x + corner.y * 0.5, corner.y);
    float weight = max(0.75 - dot(offset, offset), 0.0);
    weight = weight * weight;
    uint h = LiberaNoiseHash(float2(corner.x * 2.0 + corner.y, corner.y), float2(period.x * 2.0, period.y), seed);
    return weight * weight * LiberaNoiseGradient(h, offset);
}
// About -1 to 1. Tiles when period.y is even.
float LiberaNoiseSimplex(float2 p, float2 period, uint seed)
{
    float2 skewed = float2(p.x - p.y * 0.5, p.y);
    float2 cell = floor(skewed);
    float2 f = skewed - cell;
    float upper = f.x + f.y > 1.0 ? 1.0 : 0.0;
    return (LiberaNoiseSimplexCorner(cell + float2(1.0, 0.0), p, period, seed) +
        LiberaNoiseSimplexCorner(cell + float2(0.0, 1.0), p, period, seed) +
        LiberaNoiseSimplexCorner(cell + float2(upper, upper), p, period, seed)) * 15.0;
}

float LiberaNoiseDistance(float2 offset, uint metric)
{
    float x = abs(offset.x);
    float y = abs(offset.y);
    if (metric == 1u) return x + y;
    if (metric == 2u) return max(x, y);
    return sqrt(x * x + y * y);
}
// One point in each cell. Returns the distance in cells (result 0: nearest, 1: second, 2: their difference, 3: the
// border between the two nearest cells), the nearest cell's random value, and its point, in cells and not wrapped.
// The rings around the 3 x 3 cells are searched only where they can hold a nearer point.
float4 LiberaNoiseCells(float2 p, float2 period, uint seed, uint metric, uint result)
{
    float2 cell = floor(p);
    float2 f = p - cell;
    float side = min(min(f.x, 1.0 - f.x), min(f.y, 1.0 - f.y));
    float first = 1000.0;
    float second = 1000.0;
    float2 nearest = float2(0.0, 0.0);
    float2 nearestCell = float2(0.0, 0.0);
    LIBERA_LOOP for (int ring = 1; ring <= 3; ring++)
    {
        if (ring == 1 || second > float(ring - 1) + side)
        {
            LIBERA_LOOP for (int y = -ring; y <= ring; y++)
            {
                LIBERA_LOOP for (int x = -ring; x <= ring; x++)
                {
                    if (ring == 1 || max(abs(x), abs(y)) == ring)
                    {
                        float2 place = float2(float(x), float(y));
                        float2 offset = place + LiberaNoisePair(LiberaNoiseHash(cell + place, period, seed)) - f;
                        float d = LiberaNoiseDistance(offset, metric);
                        if (d < first)
                        {
                            second = first;
                            first = d;
                            nearest = offset;
                            nearestCell = place;
                        }
                        else second = min(second, d);
                    }
                }
            }
        }
    }
    float away = result == 0u ? first : result == 1u ? second : second - first;
    if (result == 3u)
    {
        away = 1000.0;
        LIBERA_LOOP for (int borderRing = 1; borderRing <= 3; borderRing++)
        {
            if (borderRing == 1 || away * 2.0 > float(borderRing - 1) + side - first)
            {
                LIBERA_LOOP for (int v = -borderRing; v <= borderRing; v++)
                {
                    LIBERA_LOOP for (int u = -borderRing; u <= borderRing; u++)
                    {
                        if (borderRing == 1 || max(abs(u), abs(v)) == borderRing)
                        {
                            float2 other = float2(float(u), float(v));
                            other = other + LiberaNoisePair(LiberaNoiseHash(cell + other, period, seed)) - f;
                            float2 between = other - nearest;
                            float apart = dot(between, between);
                            if (apart > 0.0) away = min(away, dot(other + nearest, between) * 0.5 / sqrt(apart));
                        }
                    }
                }
            }
        }
    }
    return float4(away, LiberaNoiseUnit(LiberaNoiseHash(cell + nearestCell, period, seed ^ 0x68bc21ebu)), cell.x + (f.x + nearest.x), cell.y + (f.y + nearest.y));
}

// Four waves in each cell, each within one cell's width of its point. shape = (angle in radians, waves in a cell,
// how much the angle varies in radians). About -1 to 1.
float LiberaNoiseGabor(float2 p, float2 period, uint seed, float3 shape)
{
    float2 cell = floor(p);
    float2 f = p - cell;
    float sum = 0.0;
    LIBERA_LOOP for (uint i = 0u; i < 36u; i++)
    {
        uint column = i / 4u;
        float2 place = float2(float(column - (column / 3u) * 3u) - 1.0, float(column / 3u) - 1.0);
        uint salt = seed + (i - column * 4u) * 0x3c6ef372u;
        float2 offset = f - place - LiberaNoisePair(LiberaNoiseHash(cell + place, period, salt));
        float inside = max(1.0 - dot(offset, offset), 0.0);
        if (inside > 0.0)
        {
            uint h = LiberaNoiseHash(cell + place, period, salt ^ 0x68bc21ebu);
            float angle = shape.x + (float(h & 1023u) / 1024.0 - 0.5) * shape.z;
            float along = LiberaMathFCos(angle) * offset.x + LiberaMathFSin(angle) * offset.y;
            float wave = LiberaMathFCos((along * shape.y + float((h >> 10u) & 2047u) / 2048.0) * 6.28318531);
            inside = inside * inside;
            sum = sum + (float(h >> 21u) / 1024.0 - 1.0) * inside * inside * wave;
        }
    }
    return sum;
}

// Layers of Perlin noise. mode 0 fBm, 1 Turbulence, 2 Ridged multifractal; the contrast stays about the same with any
// number of octaves. Turned layers follow the whole-number matrix (2, -1; 1, 2), which tiles only when both periods are
// equal; the others are doubled.
float LiberaNoiseOctaves(float2 p, float2 period, uint seed, uint octaves, float gain, uint mode)
{
    bool turned = period.x == period.y;
    float2 at = p;
    float2 size = period;
    float sum = 0.0;
    float weight = 1.0;
    float squares = 0.0;
    float carried = 1.0;
    LIBERA_LOOP for (uint i = 0u; i < octaves; i++)
    {
        float n = LiberaNoisePerlin(at, size, seed + i * 7u);
        if (mode == 1u) n = abs(n);
        if (mode == 2u)
        {
            n = max(1.0 - abs(n) * 1.3, 0.0);
            n = n * n * carried;
            carried = min(n * 2.0, 1.0);
        }
        sum = sum + n * weight;
        squares = squares + weight * weight;
        weight = weight * gain;
        if (turned) at = float2(at.x * 2.0 - at.y, at.x + at.y * 2.0);
        else
        {
            at = at * 2.0;
            size = size * 2.0;
        }
        at = at + float2(17.375, 9.125);
    }
    return sum / sqrt(squares);
}

// A noise at uv, 0 to 1 in x. The Worley kinds and borders also give the cell's value in y and its point in UV in zw;
// the others repeat x, with 1 in w. scale is whole and 1 or more; Simplex raises an odd scale to the next even one.
float4 LiberaNoise(float2 uv, uint kind, float2 scale, uint seed, uint metric, uint octaves, float gain, float3 shape)
{
    float2 period = scale;
    if (kind == 3u && floor(period.y * 0.5) * 2.0 != period.y)
    {
        if (period.x == period.y) period.x = period.x + 1.0;
        period.y = period.y + 1.0;
    }
    float2 p = uv * period;
    float4 result = float4(0.0, 0.0, 0.0, 1.0);
    if (kind >= 4u && kind <= 7u)
    {
        result = LiberaNoiseCells(p, period, seed, kind == 7u ? 0u : metric, kind - 4u);
        float size = kind == 7u ? 2.0 : kind == 5u ? 0.75 : 1.0;
        if (metric == 1u && kind != 7u) size = size * 0.75;
        result = float4(saturate(result.x * size), result.y, result.z / period.x, result.w / period.y);
    }
    else
    {
        float value = 0.0;
        if (kind == 0u) value = LiberaNoiseWhite(p, period, seed);
        else if (kind == 1u) value = LiberaNoiseValue(p, period, seed);
        else if (kind == 3u) value = 0.5 + 0.5 * LiberaNoiseSimplex(p, period, seed);
        else if (kind == 8u) value = 0.5 + 0.35 * LiberaNoiseGabor(p, period, seed, shape);
        else
        {
            uint mode = kind < 10u ? 0u : kind - 9u;
            value = LiberaNoiseOctaves(p, period, seed, kind == 2u ? 1u : octaves, gain, mode);
            if (kind == 2u) value = 0.5 + 0.5 * value;
            else if (kind == 9u) value = 0.5 + 0.7 * value;
            else if (kind == 11u) value = value * 0.68;
        }
        value = saturate(value);
        result = float4(value, value, value, 1.0);
    }
    return result;
}
