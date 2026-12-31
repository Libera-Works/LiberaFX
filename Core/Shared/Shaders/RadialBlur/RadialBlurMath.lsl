// The numbers of the radial blur (#556, docs/design/post-process.md §10): what one place writes into the buffer Radial Blur, and how the
// picture is read along what stands there. Compiled as C++ by liberafx_radial_blur_tests.
// Portable Libera shader source: see docs/design/shader-sdk.md.
// Distances are in heights of the view, so a round area is round in every view; aspect = width / height.

// 0 where the blast covers what stands there, 1 behind it: what is nearer than the blast stays sharp, softly. Both in metres; blast 0 = no test.
float LiberaRadialBlurSeen(float scene, float blast)
{
    if (blast <= 0.0) return 1.0;
    float edge = 0.3 + 0.12 * blast;
    return smoothstep(blast - edge, blast, scene);
}

// How much of the blur is left at the distance r: the falloff towards the reach, and the sharp middle.
float LiberaRadialBlurFall(float r, float reach, float falloff, float inner, float softness)
{
    float left = 1.0;
    float unit = 1.0;
    if (reach > 0.0)
    {
        float part = r / reach;
        if (part >= 1.0) return 0.0;
        left = 1.0 - part * part;
        left = left / (left + falloff * (1.0 - left)); // no power: this also runs in materials of the engines
        unit = reach;
    }
    float sharp = inner * unit;
    if (sharp > 0.0) left = left * smoothstep(sharp * (1.0 - softness), sharp, r);
    return left;
}

// What a place adds up in the buffer at uv: xy = the vector along which the picture is smeared (part of the view), z = the depth of the
// blast, all times w = how much the place counts here. place: u, v, reach, strength. look: length, falloff, inner, softness.
// more: depth in metres, the sine of the turn, 1 - its cosine (radialBlurRow). The place counts most near its own centre, measured by its own reach, and a small one more than a large one: so each
// blast keeps its own star, and the sum over w changes smoothly wherever two of them meet.
float4 LiberaRadialBlurPlace(float2 uv, float4 place, float4 look, float3 more, float aspect, float seen)
{
    float2 way = float2((place.x - uv.x) * aspect, place.y - uv.y);
    float r = length(way);
    float left = LiberaRadialBlurFall(r, place.z, look.y, look.z, look.w);
    float diagonal = sqrt(1.0 + aspect * aspect);
    float size = place.z > 0.0 ? clamp(place.z, 0.02, diagonal) : diagonal;
    float part = r / size;
    float counts = place.w * left * left * seen * 0.1 / (part * part + 0.1) * 0.1 / size;
    // A centre far outside the view counts as one at the far corner.
    way = way * min(1.0, diagonal / max(r, 0.000001));
    float along = place.w * look.x;
    float2 smear = float2(way.x * along + way.x * more.z - way.y * more.y, way.y * along + way.y * more.z + way.x * more.y) * left;
    return float4(smear.x / aspect * counts, smear.y * counts, more.x * counts, counts);
}

// The vector (xy) and the depth of the blast (z) at a pixel, from the buffer.
float3 LiberaRadialBlurRead(float4 sum)
{
    if (sum.w <= 0.0000001) return float3(0.0, 0.0, 0.0);
    return float3(sum.x / sum.w, sum.y / sum.w, sum.z / sum.w);
}

// 0 to 1, another one for each pixel and the same in every frame: it turns the steps between the taps into fine grain that stands still.
float LiberaRadialBlurGrain(float2 pixel)
{
    float mixed = dot(pixel, float2(0.06711056, 0.00583715));
    mixed = 52.9829189 * (mixed - floor(mixed));
    return mixed - floor(mixed);
}

// Metres from what a depth buffer holds: read.x / (depth + read.y), or (depth + read.y) * read.x where read.z is 1 (an orthographic view;
// an engine that gives metres already passes 1, 0, 1).
float LiberaRadialBlurDistance(float depth, float3 read)
{
    return read.z > 0.5 ? (depth + read.y) * read.x : read.x / max(depth + read.y, 0.0000001);
}
