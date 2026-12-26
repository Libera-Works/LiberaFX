// Generated from Core/Shared/Shaders by Core/Source/Procedural/VertexAnimationCpp.cmake. DO NOT EDIT.
// Include LbVertexAnimationTexels.h first.

// ==== VertexAnimation/VertexAnimation.lsl
#define LIBERA_DECLARATIONS
#define LIBERA_CONTEXT_PARAMS , const VertexAnimationTexels& Movement
#define LIBERA_CONTEXT_ARGS , Movement
#define LIBERA_LOAD(resource, at) resource.load(at)
// Vertex animation (#351, docs/design/vertex-animation.md, sections 4 and 5). A texel is four fractions, 0 to 1. Core writes the
// texture in the engine's own axes (LbVertexAnimation.h), so nothing here knows about axes; boxMin and boxSize are in its units.
// The engines call LiberaVertexAnimationMove; how one of them reads a texel is the "loads" entry of the .shader.json (#574).
// Compiled as C++ by liberafx_vertex_animation_tests. Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

// The frame at a place in the animation, 0 to 1, that the Render Graph has worked out. A loop goes on beyond 1 and below 0, and
// its 1 is its first frame again. Without a loop the first and the last frame stay.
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

float4 LiberaVertexAnimationRead(float2 column, float frame, float rowsPerFrame, float part LIBERA_CONTEXT_PARAMS)
{
    return LIBERA_LOAD(Movement, LiberaVertexAnimationTexel(column, frame, rowsPerFrame, part));
}

// The whole vertex step: a resting vertex and its normal, moved to a frame, which may lie between two of them.
// shape: frames, rows a frame, 1 = loops, 1 = pieces.
void LiberaVertexAnimationAt(float frame, float2 column, float4 shape, float3 boxMin, float3 boxSize,
    float3& position, float3& normal LIBERA_CONTEXT_PARAMS)
{
    float first = 0.0f;
    float second = 0.0f;
    float blend = 0.0f;
    LiberaVertexAnimationFrames(frame, shape.x, shape.z > 0.5f, first, second, blend);
    float4 placeA = LiberaVertexAnimationRead(column, first, shape.y, 0.0f LIBERA_CONTEXT_ARGS);
    float4 placeB = LiberaVertexAnimationRead(column, second, shape.y, 0.0f LIBERA_CONTEXT_ARGS);
    if (shape.w > 0.5f)
    {
        float4 rotationA = LiberaVertexAnimationRead(column, first, shape.y, 1.0f LIBERA_CONTEXT_ARGS);
        float4 rotationB = LiberaVertexAnimationRead(column, second, shape.y, 1.0f LIBERA_CONTEXT_ARGS);
        float4 rest = LiberaVertexAnimationRead(column, shape.x, shape.y, 0.0f LIBERA_CONTEXT_ARGS);
        LiberaVertexAnimationPiece(placeA, rotationA, placeB, rotationB, rest, blend, boxMin, boxSize, position, normal);
    }
    else
    {
        LiberaVertexAnimationVertex(placeA, placeB, blend, boxMin, boxSize, position, normal);
    }
}

// The same at a place in the animation, 0 to 1, as an instance carries it.
void LiberaVertexAnimationMove(float place, float2 column, float4 shape, float3 boxMin, float3 boxSize,
    float3& position, float3& normal LIBERA_CONTEXT_PARAMS)
{
    LiberaVertexAnimationAt(LiberaVertexAnimationFrame(place, shape.x, shape.z > 0.5f), column, shape, boxMin, boxSize, position, normal LIBERA_CONTEXT_ARGS);
}
#undef LIBERA_DECLARATIONS
#undef LIBERA_CONTEXT_PARAMS
#undef LIBERA_CONTEXT_ARGS
#undef LIBERA_LOAD
