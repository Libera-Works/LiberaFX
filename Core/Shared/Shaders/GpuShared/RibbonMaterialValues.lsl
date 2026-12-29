// #341 (docs/design/ribbon-materials.md): the particle values a Procedural Material reads on a ribbon. Every strip point has a
// row per value: 0 standard (normalized age, age, lifetime, random), then the custom lanes, four to a row. A vertex carries row, the first point of its
// segment, and t, 0 to 1 along it; the pixel reads those of points row and row + 1 and mixes them here, in every engine. No bindings.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// Random is the older particle's (the segment's first point) over the whole segment, as it is no quantity to mix.
float4 LiberaRibbonStandard(float4 a, float4 b, float t) { return float4(lerp(a.xyz, b.xyz, t), a.w); }
float4 LiberaRibbonCustom(float4 a, float4 b, float t) { return lerp(a, b, t); }
// U in a repeat of Tile and Tile (World): the material sees 0 to 1 in each. repeatU 0: the other modes, as it is.
float LiberaRibbonRepeatU(float u, float repeatU) { return repeatU > 0.5 ? u - floor(u) : u; }
