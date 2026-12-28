// Fake lights: a sum of all lights at 1/n of the picture, put onto the picture once. See FakeLight.shader.json.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// A triangle over the whole target.
float4 LiberaFakeLightCorner(uint vertexId)
{
    return float4(vertexId == 1u ? 3.0 : -1.0, vertexId == 2u ? 3.0 : -1.0, 0.0, 1.0);
}

float LiberaFakeLightDistance(float depth)
{
    float4 read = LIBERA_CONST(DepthRead);
    return read.z > 0.5 ? (depth + read.y) * read.x : read.x / (depth + read.y);
}

// Camera space of a pixel of the picture; one outside of it takes the nearest one.
float3 LiberaFakeLightPlace(int2 pixel)
{
    float4 screen = LIBERA_CONST(Screen);
    int2 inside = int2(clamp(pixel.x, 0, int(screen.x) - 1), clamp(pixel.y, 0, int(screen.y) - 1));
    float far = LiberaFakeLightDistance(LIBERA_LOAD(SceneDepth, inside).x);
    float2 uv = (float2(inside) + float2(0.5, 0.5)) * screen.zw;
    float4 map = LIBERA_CONST(Unproject);
    return float3((uv * map.xy + map.zw) * (LIBERA_CONST(DepthRead).z > 0.5 ? 1.0 : far), far);
}

// The pixel of the picture that stands for a small pixel: near the middle of its n x n, in turn on either side of it.
int2 LiberaFakeLightChosen(int2 small)
{
    int n = int(LIBERA_CONST(Small).x);
    int offset = ((small.x + small.y) % 2) == 0 ? (n - 1) / 2 : n / 2;
    int2 last = int2(LIBERA_CONST(Screen).xy) - int2(1, 1);
    return int2(min(small.x * n + offset, last.x), min(small.y * n + offset, last.y));
}

// The normal of the surface at a pixel of the picture, in camera space.
float3 LiberaFakeLightNormal(int2 at)
{
    if (LIBERA_CONST(Options).x > 0.5)
    {
        float3 stored = LIBERA_LOAD(SceneNormal, at).xyz * 2.0 - float3(1.0, 1.0, 1.0);
        return float3(stored.x, stored.y, -stored.z) / max(length(stored), 0.0001);
    }
    // From the depth: to each side the neighbour that is nearer in distance, so an edge does not bend the normal.
    float3 place = LiberaFakeLightPlace(at);
    float3 right = LiberaFakeLightPlace(at + int2(1, 0)) - place;
    float3 left = place - LiberaFakeLightPlace(at - int2(1, 0));
    float3 down = LiberaFakeLightPlace(at + int2(0, 1)) - place;
    float3 up = place - LiberaFakeLightPlace(at - int2(0, 1));
    float4 screen = LIBERA_CONST(Screen);
    bool useRight = at.x < 1 || (at.x < int(screen.x) - 1 && abs(right.z) < abs(left.z));
    bool useDown = at.y < 1 || (at.y < int(screen.y) - 1 && abs(down.z) < abs(up.z));
    float3 normal = cross(useRight ? right : left, useDown ? down : up);
    normal = normal / max(length(normal), 0.0000000001);
    return dot(normal, place) > 0.0 ? -normal : normal;
}

int2 LiberaFakeLightTexel(float2 first, int index)
{
    float4 small = LIBERA_CONST(Small);
    return int2(clamp(int(first.x) + index % 2, 0, int(small.y) - 1), clamp(int(first.y) + index / 2, 0, int(small.z) - 1));
}

float3 LiberaFakeLightReadNormal(int2 texel)
{
    float3 normal = LIBERA_LOAD(SmallNormal, texel).xyz * 2.0 - float3(1.0, 1.0, 1.0);
    return normal / max(length(normal), 0.0001);
}

CopyVaryings CopyVertexMain(uint vertexId)
{
    CopyVaryings result;
    result.position = LiberaFakeLightCorner(vertexId);
    result.uv = float2(0.0, 0.0);
    return result;
}

float4 CopyPixelMain(CopyVaryings varyings)
{
    return LIBERA_LOAD(Picture, int2(varyings.position.xy));
}

NormalsVaryings NormalsVertexMain(uint vertexId)
{
    NormalsVaryings result;
    result.position = LiberaFakeLightCorner(vertexId);
    result.uv = float2(0.0, 0.0);
    return result;
}

float4 NormalsPixelMain(NormalsVaryings varyings)
{
    float3 normal = LiberaFakeLightNormal(LiberaFakeLightChosen(int2(varyings.position.xy)));
    return float4(normal * 0.5 + float3(0.5, 0.5, 0.5), 1.0);
}

// A ball of 8 x 5 quads that is large enough to hold the round one: its flat sides are nearer by cos(pi/8) cos(pi/10).
LightVaryings LightVertexMain(uint vertexId)
{
    LightVaryings result;
    result.which = vertexId / 240u;
    uint quad = (vertexId % 240u) / 6u;
    uint corner = vertexId % 6u;
    uint across = quad % 8u + (corner == 1u || corner == 2u || corner == 4u ? 1u : 0u);
    uint down = quad / 8u + (corner == 2u || corner == 4u || corner == 5u ? 1u : 0u);
    float turn = float(across) * 0.785398163;
    float tilt = float(down) * 0.628318531;
    float3 side = float3(LiberaMathFSin(tilt) * LiberaMathFCos(turn), LiberaMathFCos(tilt), LiberaMathFSin(tilt) * LiberaMathFSin(turn)) * 1.14;
    float4 light = LIBERA_LOAD(Lights, result.which * 2u);
    float3 place = light.xyz + side * light.w;
    // Clip x, y = uv * 2 - 1. The depth stands in the middle of its range: no light is cut at the near or far plane.
    float4 map = LIBERA_CONST(Unproject);
    float w = LIBERA_CONST(DepthRead).z > 0.5 ? 1.0 : place.z;
    float2 uv = (place.xy - map.zw * w) / map.xy;
    float2 clip = uv * 2.0 - float2(w, w);
    result.position = float4(clip.x, clip.y * LIBERA_CONST(Options).z, 0.5 * w, w);
    return result;
}

float4 LightPixelMain(LightVaryings varyings)
{
    int2 small = int2(varyings.position.xy);
    float4 light = LIBERA_LOAD(Lights, varyings.which * 2u);
    float3 place = LiberaFakeLightPlace(LiberaFakeLightChosen(small));
    if (length(light.xyz - place) >= light.w) LIBERA_DISCARD;
    float3 normal = LiberaFakeLightReadNormal(small);
    float4 color = LIBERA_LOAD(Lights, varyings.which * 2u + 1u); // w: its smallest distance
    return float4(color.xyz * LiberaFakeLightArrives(light.xyz, light.w, place, normal, color.w), 0.0);
}

ResolveVaryings ResolveVertexMain(uint vertexId)
{
    ResolveVaryings result;
    result.position = LiberaFakeLightCorner(vertexId);
    // Of the picture, not of the target: a camera may draw into a part of it.
    result.uv = float2(result.position.x, result.position.y * LIBERA_CONST(Options).z) * 0.5 + float2(0.5, 0.5);
    return result;
}

// What the lights add to a pixel of the picture.
float4 LiberaFakeLightAdded(int2 pixel)
{
    float4 small = LIBERA_CONST(Small);
    float3 light = float3(0.0, 0.0, 0.0);
    if (small.x < 1.5) light = LIBERA_LOAD(Sum, pixel).xyz;
    else
    {
        // The four small pixels around, weighted by how close their distance is to this pixel's own. Where they do not face
        // one way there is a crease, whose two sides are equally far: there the pixel's own normal chooses the side (#558).
        float here = LiberaFakeLightDistance(LIBERA_LOAD(SceneDepth, pixel).x);
        float2 at = (float2(pixel) + float2(0.5, 0.5)) / small.x - float2(0.5, 0.5);
        float2 first = floor(at);
        float2 part = at - first;
        float3 one = LiberaFakeLightReadNormal(LiberaFakeLightTexel(first, 0));
        float alike = min(dot(one, LiberaFakeLightReadNormal(LiberaFakeLightTexel(first, 1))),
            min(dot(one, LiberaFakeLightReadNormal(LiberaFakeLightTexel(first, 2))), dot(one, LiberaFakeLightReadNormal(LiberaFakeLightTexel(first, 3)))));
        bool crease = alike < 0.95;
        float3 own = crease ? LiberaFakeLightNormal(pixel) : one;
        float total = 0.0;
        for (int index = 0; index < 4; ++index)
        {
            int2 side = int2(index % 2, index / 2);
            int2 texel = LiberaFakeLightTexel(first, index);
            float there = LiberaFakeLightDistance(LIBERA_LOAD(SceneDepth, LiberaFakeLightChosen(texel)).x);
            float weight = (side.x == 1 ? part.x : 1.0 - part.x) * (side.y == 1 ? part.y : 1.0 - part.y) + 0.001;
            weight = weight / (0.001 + abs(there - here) / max(abs(here), 0.0001));
            if (crease)
            {
                float facing = saturate(dot(own, LiberaFakeLightReadNormal(texel)));
                weight = weight * (facing * facing * facing * facing + 0.0001);
            }
            light += LIBERA_LOAD(Sum, texel).xyz * weight;
            total += weight;
        }
        light = light / total;
    }
    if (max(light.x, max(light.y, light.z)) <= 0.0) LIBERA_DISCARD;
    float stored = LIBERA_CONST(Options).y;
    return float4(light * LiberaFakeLightSurface(LIBERA_LOAD(Picture, pixel).xyz / stored) * stored, 0.0);
}

float4 ResolvePixelMain(ResolveVaryings varyings)
{
    return LiberaFakeLightAdded(int2(varyings.uv * LIBERA_CONST(Screen).xy));
}

LIBERA_INSERT(manySamples)
