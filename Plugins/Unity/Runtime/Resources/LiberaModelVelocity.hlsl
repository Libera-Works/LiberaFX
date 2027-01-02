// The programs of LiberaModelVelocity.shader, the same in both pipelines (#573, docs/design/model-velocity.md).
#ifndef LIBERA_MODEL_VELOCITY_INCLUDED
#define LIBERA_MODEL_VELOCITY_INCLUDED
StructuredBuffer<float4> _LiberaModelPlaces; // three rows for each instance: its matrix in the frame before

struct Vertex
{
    float3 position : POSITION;
#if defined(LIBERA_MOVING)
    float3 normal : NORMAL;
    float2 column : TEXCOORD1; // #351
#endif
    UNITY_VERTEX_INPUT_INSTANCE_ID
};
struct Pixel
{
    float4 position : SV_POSITION;
    float4 now : TEXCOORD0;
    float4 before : TEXCOORD1;
    UNITY_VERTEX_OUTPUT_STEREO // #220
};

Pixel vert(Vertex input)
{
    UNITY_SETUP_INSTANCE_ID(input);
    float3 local = input.position;
    float3 before = local;
#if defined(LIBERA_MOVING) && defined(UNITY_PROCEDURAL_INSTANCING_ENABLED)
    // The model's own movement is in the picture, and not in the vectors: only how the particle has moved. The place: channel 20
    // (kLbVertexAnimationChannel), its third lane. The rows that the CPU writes have the colour before the parameters.
    uint block = (_LiberaParameterLayout.z > 0.5 ? 1u : 0u) + (20u - (uint)_LiberaParameterLayout.x) / 4u;
    float place = _LiberaParameters[unity_InstanceID * (uint)_LiberaParameterLayout.y + block].z;
    LiberaMoveModel(place, input.column, local, input.normal);
    before = local;
#endif
    float4 world = mul(unity_ObjectToWorld, float4(local, 1.0));
#if defined(UNITY_PROCEDURAL_INSTANCING_ENABLED)
    uint row = unity_InstanceID * 3u;
    before = float3(dot(_LiberaModelPlaces[row], float4(before, 1.0)), dot(_LiberaModelPlaces[row + 1u], float4(before, 1.0)),
        dot(_LiberaModelPlaces[row + 2u], float4(before, 1.0)));
#else
    before = world.xyz;
#endif
    Pixel output;
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(output);
    output.position = mul(UNITY_MATRIX_VP, world); // as the picture was drawn, with its jitter
    output.now = mul(LIBERA_NOW_VP, world);
    output.before = mul(LIBERA_BEFORE_VP, float4(before, 1.0));
    return output;
}

// The distance from the camera of a depth as the depth buffer has it.
float LiberaDistance(float depth)
{
    if (unity_OrthoParams.w > 0.5)
    {
#if UNITY_REVERSED_Z
        depth = 1.0 - depth;
#endif
        return lerp(_ProjectionParams.y, _ProjectionParams.z, depth);
    }
    return 1.0 / (_ZBufferParams.z * depth + _ZBufferParams.w);
}

float4 frag(Pixel input) : SV_Target
{
    UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input);
    // Only where the camera shows this very surface: not in the holes of a masked material, and not where the material has moved its vertices.
    // There the pixel keeps what the camera's own motion gives.
    float here = LiberaDistance(input.position.z);
    clip(0.0005 * max(abs(here), 0.01) - abs(LiberaDistance(LiberaDrawnDepth(input.position.xy)) - here));
    float2 velocity = input.now.xy / input.now.w - input.before.xy / input.before.w;
#if UNITY_UV_STARTS_AT_TOP
    velocity.y = -velocity.y;
#endif
    return float4(velocity * 0.5, 0.0, 0.0);
}
#endif
