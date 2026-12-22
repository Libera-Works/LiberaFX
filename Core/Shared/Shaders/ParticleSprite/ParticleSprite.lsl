// GPU particle sprites. Timeline records match liberafx/engine/Renderer/LbParticleSprite.h; the including shader
// supplies LiberaSpriteRead(index), which returns one four-component record.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// The sprite cell of one quad part at a particle age: uv = (u, v, width, height) of the cell with
// a top-left origin; offset, scale and angle place the part on the quad (identity when the
// timeline has no transforms).
void LiberaSpriteSample(uint part, float age, out float4 uv, out float2 offset, out float2 scale, out float angle)
{
    float4 h = LiberaSpriteRead(part * 3u);
    float4 k = LiberaSpriteRead(part * 3u + 1u);
    float4 flags = LiberaSpriteRead(part * 3u + 2u);
    float ticks = max(0.0, age) * h.x;
    ticks = flags.x > 0.5 ? fmod(ticks, h.y) : min(ticks, h.y);
    uint low = 0u;
    uint high = uint(h.w) - 1u;
    LIBERA_LOOP while (low < high)
    {
        uint middle = (low + high) / 2u;
        if (ticks < LiberaSpriteRead(uint(h.z) + middle * 2u).x) high = middle; else low = middle + 1u;
    }
    float4 f = LiberaSpriteRead(uint(h.z) + low * 2u);
    float4 g = LiberaSpriteRead(uint(h.z) + low * 2u + 1u);
    uv = float4(f.yzw, g.x);
    offset = float2(0.0, 0.0);
    scale = float2(1.0, 1.0);
    angle = 0.0;
    if (flags.y < 0.5) return;
    scale = uv.zw;
    if (k.y < 0.5) return;
    low = 0u;
    high = uint(k.y) - 1u;
    LIBERA_LOOP while (low < high)
    {
        uint middle = (low + high) / 2u;
        if (ticks <= LiberaSpriteRead(uint(k.x) + middle * 2u).x) high = middle; else low = middle + 1u;
    }
    uint right = uint(k.x) + low * 2u;
    uint left = low > 0u ? right - 2u : right;
    float4 a = LiberaSpriteRead(left);
    float4 b = LiberaSpriteRead(right);
    float t = b.x > a.x ? saturate((ticks - a.x) / (b.x - a.x)) : 0.0;
    float4 pose = lerp(a, b, t);
    float4 sizes = lerp(LiberaSpriteRead(left + 1u), LiberaSpriteRead(right + 1u), t);
    offset = pose.yz;
    angle = pose.w;
    scale *= sizes.xy;
}

// The material flipbook values of one quad part at a particle age (system custom-data channels 4-15,
// docs/design/sprite-materials.md): the current and next cell rects, the blend between them (0 unless
// frameBlend, then the fraction through the current frame), the frame position (index + fraction),
// the frame count and the phase 0..1 through the timeline after looping.
void LiberaSpriteFlipbook(uint part, float age, bool frameBlend, out float4 current, out float4 next,
    out float blend, out float framePosition, out float frameCount, out float phase)
{
    float4 h = LiberaSpriteRead(part * 3u);
    float4 flags = LiberaSpriteRead(part * 3u + 2u);
    bool loop = flags.x > 0.5;
    float ticks = max(0.0, age) * h.x;
    ticks = loop ? fmod(ticks, h.y) : min(ticks, h.y);
    uint count = uint(h.w);
    uint low = 0u;
    uint high = count - 1u;
    LIBERA_LOOP while (low < high)
    {
        uint middle = (low + high) / 2u;
        if (ticks < LiberaSpriteRead(uint(h.z) + middle * 2u).x) high = middle; else low = middle + 1u;
    }
    float4 f = LiberaSpriteRead(uint(h.z) + low * 2u);
    float4 g = LiberaSpriteRead(uint(h.z) + low * 2u + 1u);
    current = float4(f.yzw, g.x);
    uint following = low + 1u < count ? low + 1u : (loop ? 0u : low);
    float4 nf = LiberaSpriteRead(uint(h.z) + following * 2u);
    float4 ng = LiberaSpriteRead(uint(h.z) + following * 2u + 1u);
    next = float4(nf.yzw, ng.x);
    float start = low > 0u ? LiberaSpriteRead(uint(h.z) + (low - 1u) * 2u).x : 0.0;
    float fraction = f.x > start ? saturate((ticks - start) / (f.x - start)) : 0.0;
    blend = frameBlend && following != low ? fraction : 0.0;
    framePosition = float(low) + fraction;
    frameCount = float(count);
    phase = h.y > 0.0 ? saturate(ticks / h.y) : 0.0;
}

// Where a quad corner lands along the billboard's right and up axes. corner is in [-1, 1]
// (x right, y up); size is the particle's full width and height. The sprite part is scaled,
// turned and offset (offset in units of size) first, then the whole quad turns by angle.
float2 LiberaParticleCorner(float2 corner, float2 size, float angle, bool sprite, float2 spriteOffset, float2 spriteScale, float spriteAngle)
{
    float2 shape = sprite ? corner * spriteScale : corner;
    float cs = LiberaMathCos(spriteAngle);
    float ss = LiberaMathSin(spriteAngle);
    shape = float2(cs * shape.x - ss * shape.y, ss * shape.x + cs * shape.y) + 2.0 * spriteOffset;
    shape *= 0.5 * size;
    float s = LiberaMathSin(angle);
    float c = LiberaMathCos(angle);
    return float2(c * shape.x - s * shape.y, s * shape.x + c * shape.y);
}

// The texture coordinate of a quad corner (corner in [-1, 1], y up) inside a sprite cell, with a
// top-left origin. Engines whose textures start at the bottom use 1 - y.
float2 LiberaParticleSpriteUv(float2 corner, float4 spriteUv)
{
    return spriteUv.xy + float2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5) * spriteUv.zw;
}
