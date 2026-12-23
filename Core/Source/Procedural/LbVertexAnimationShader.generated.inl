// Generated from Core/Shared/Shaders by Core/Source/Procedural/VertexAnimationCpp.cmake. DO NOT EDIT.

// ==== VertexAnimation/VertexAnimation.lsl
// Vertex animation (#351, docs/design/vertex-animation.md, sections 4 and 5). A texel is four fractions, 0 to 1. Core writes the
// texture in the engine's own axes (LbVertexAnimation.h), so nothing here knows about axes; boxMin and boxSize are in its units.
// Compiled as C++ by liberafx_vertex_animation_tests. Portable Libera shader source: see docs/design/shader-sdk.md.

// The place in the animation, 0 to 1, that an item has by itself after some seconds: the age of a particle, however long it lives, or
// the time of the effect for a Direct Draw. A loop begins again after its last frame, at the part `start` of itself (0 to 1). Without
// a loop it stops at 1, and `start` has no meaning.
float LiberaVertexAnimationOwnPlace(float seconds, float start, float frameRate, float frames, bool loops)
{
    if (frameRate <= 0.0f || frames <= 1.0f) return 0.0f;
    float time = max(seconds, 0.0f);
    float length = (loops ? frames : frames - 1.0f) / frameRate;
    if (!loops) return min(time / length, 1.0f);
    // The whole loops go first: a large number of seconds would lose the part between two frames.
    return fmod(fmod(time, length) / length + saturate(start), 1.0f);
}

// The frame at a place in the animation, wherever the place comes from. A loop goes on beyond 1 and below 0, and its 1 is its first
// frame again. Without a loop the first and the last frame stay.
float LiberaVertexAnimationFrame(float place, float frames, bool loops)
{
    if (loops) return (place - floor(place)) * frames;
    return saturate(place) * (frames - 1.0f);
}

// The two frames around a frame number, and how far it is from the first to the second. A loop goes from the last to the first.
void LiberaVertexAnimationFrames(float frame, float frames, bool loops, float& first, float& second, float& blend)
{
    float last = frames - 1.0f;
    float place = clamp(frame, 0.0f, loops ? frames : last);
    first = min(floor(place), last);
    second = first < last ? first + 1.0f : (loops ? 0.0f : last);
    blend = place - first;
}

// The texel of a vertex: `column` is the vertex's second UV (column, row inside the frame). `part` is 0, or 1 for the rotation of
// a piece. The resting pivots of the pieces are the frame after the last one.
int2 LiberaVertexAnimationTexel(float2 column, float frame, float rowsPerFrame, float part)
{
    return int2(int(column.x + part + 0.5f), int(frame * rowsPerFrame + column.y + 0.5f));
}

// A normal from 16 bits: two octahedral numbers, 0 to 254 with 127 as zero.
float3 LiberaVertexAnimationNormal(float bits)
{
    float code = floor(bits * 65535.0f + 0.5f);
    float high = floor(code / 256.0f);
    float x = (high - 127.0f) / 127.0f;
    float y = (code - high * 256.0f - 127.0f) / 127.0f;
    float z = 1.0f - abs(x) - abs(y);
    float fold = max(0.0f - z, 0.0f);
    return normalize(float3(x >= 0.0f ? x - fold : x + fold, y >= 0.0f ? y - fold : y + fold, z));
}

// Vertices: the place and the normal between two texels of one vertex.
void LiberaVertexAnimationVertex(float4 texelA, float4 texelB, float blend, float3 boxMin, float3 boxSize,
    float3& position, float3& normal)
{
    float4 texel = lerp(texelA, texelB, blend);
    position = boxMin + float3(texel.x, texel.y, texel.z) * boxSize;
    float3 mixed = lerp(LiberaVertexAnimationNormal(texelA.w), LiberaVertexAnimationNormal(texelB.w), blend);
    float square = dot(mixed, mixed);
    if (square > 0.000001f) normal = mixed / sqrt(square);
}

// The rotation between two texels, on the shorter way.
float4 LiberaVertexAnimationRotation(float4 texelA, float4 texelB, float blend)
{
    float4 one = float4(1.0f, 1.0f, 1.0f, 1.0f);
    float4 first = texelA * 2.0f - one;
    float4 second = texelB * 2.0f - one;
    if (dot(first, second) < 0.0f) second = second * (0.0f - 1.0f);
    float4 mixed = lerp(first, second, blend);
    return mixed / sqrt(max(dot(mixed, mixed), 0.000001f));
}

// A direction or an arm turned by a rotation; also for a tangent.
float3 LiberaVertexAnimationTurn(float4 rotation, float3 arm)
{
    float3 axis = float3(rotation.x, rotation.y, rotation.z);
    float3 side = cross(axis, arm) * 2.0f;
    return arm + side * rotation.w + cross(axis, side);
}

// Pieces: a resting vertex turned about its piece's resting pivot, sized and put at the piece's place. The place texels have the
// size in w; `rest` is the texel of the resting pivot.
void LiberaVertexAnimationPiece(float4 placeA, float4 rotationA, float4 placeB, float4 rotationB, float4 rest, float blend,
    float3 boxMin, float3 boxSize, float3& position, float3& normal)
{
    float4 place = lerp(placeA, placeB, blend);
    float4 rotation = LiberaVertexAnimationRotation(rotationA, rotationB, blend);
    float3 pivot = boxMin + float3(rest.x, rest.y, rest.z) * boxSize;
    float3 arm = (position - pivot) * place.w;
    position = boxMin + float3(place.x, place.y, place.z) * boxSize + LiberaVertexAnimationTurn(rotation, arm);
    normal = LiberaVertexAnimationTurn(rotation, normal);
}
