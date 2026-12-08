// Material-side sprite helpers (docs/design/sprite-materials.md). A sprite instance carries the
// system custom-data channels 4-17: current and next cell rects (u, v, width, height, top-left
// origin), the blend between them, frame position, frame count, phase, age and normalized age.
// Each engine's glue (Unreal MF_LiberaFlipbook, the Unity and Godot includes) reads those channels
// and calls these functions, so every material maps cells the same way.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// The texture coordinate inside a cell rect of the quad's own 0..1 coordinate (top-left origin).
// Engines whose texture coordinates start at the bottom flip v before and after.
float2 LiberaFlipbookCellUv(float2 quadUv, float4 rect)
{
    return rect.xy + saturate(quadUv) * rect.zw;
}

// The two samples a flipbook material takes and how to mix them: sample the texture at uvA and uvB,
// then mix them by blend (LiberaFlipbookMix). blend is 0 unless the renderer has frame blending on.
void LiberaFlipbookUV(float2 quadUv, float4 current, float4 next, float blendIn,
    out float2 uvA, out float2 uvB, out float blend)
{
    uvA = LiberaFlipbookCellUv(quadUv, current);
    uvB = LiberaFlipbookCellUv(quadUv, next);
    blend = saturate(blendIn);
}

// Mixes the two flipbook samples.
float4 LiberaFlipbookMix(float4 sampleA, float4 sampleB, float blend)
{
    return lerp(sampleA, sampleB, saturate(blend));
}

// A whole-texture rect for instances drawn without sprite data (channels left at zero).
float4 LiberaFlipbookRect(float4 rect)
{
    return rect.z > 0.0 && rect.w > 0.0 ? rect : float4(0.0, 0.0, 1.0, 1.0);
}
