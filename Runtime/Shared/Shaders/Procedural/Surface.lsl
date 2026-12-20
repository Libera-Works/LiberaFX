// What a Procedural Material's Blend does with a pixel's opacity (docs/design/opaque-masked.md), one rule for every engine.
// surface: procedural_adapter::surfaceValue (LbProceduralAdapter.h): -2 Alpha or Additive, -1 Opaque, else a masked
// material's cutoff. Portable Libera shader source: see docs/design/shader-sdk.md.
// Whether a masked material leaves the pixel out: it draws where the opacity is the cutoff or more.
bool LiberaSurfaceCut(float opacity, float surface) { return surface >= 0.0 && !(opacity >= surface); }
// What is blended: an opaque material, and what a masked one keeps, covers all of the pixel.
float LiberaSurfaceOpacity(float opacity, float surface) { return surface > -1.5 ? 1.0 : opacity; }
