// LIBERA FX LOD Fade for Unity materials (docs/design/quality-lod.md §8.2.9).
//
// Give the shader the property
//     [HideInInspector] _LiberaLodFade ("Libera LOD Fade", Vector) = (0, 0, 0, 0)
// and the uniform `float4 _LiberaLodFade;` (in UnityPerMaterial with the SRP Batcher), then call
//     float3 lod = LiberaLodFade(_LiberaLodFade);   // x fade, y progress, z direction
// In Shader Graph: an exposed Vector4 property with the reference _LiberaLodFade into the sub graph
// LodFade (Create Node, LIBERA FX).
// The property is what tells LIBERA FX that the material reads it: the draw then keeps drawing through the LOD
// transition, and each camera gets its own value.
//
// fade: 1 = fully shown. progress: 0 to 1 through the transition, 1 outside one. direction: +1 coming in, -1 going out,
// 0 not switching.
#ifndef LIBERA_LOD_FADE_INCLUDED
#define LIBERA_LOD_FADE_INCLUDED

// stored: _LiberaLodFade. Zeros (nothing set) are (1, 1, 0): fully shown.
float3 LiberaLodFade(float4 stored)
{
    return float3(1.0 - stored.x, 1.0 - stored.y, stored.z);
}

// Shader Graph Custom Function.
void LiberaLodFade_float(float4 Stored, out float Fade, out float Progress, out float Direction)
{
    float3 value = LiberaLodFade(Stored);
    Fade = value.x;
    Progress = value.y;
    Direction = value.z;
}

void LiberaLodFade_half(half4 Stored, out half Fade, out half Progress, out half Direction)
{
    float3 value = LiberaLodFade(Stored);
    Fade = value.x;
    Progress = value.y;
    Direction = value.z;
}
#endif
