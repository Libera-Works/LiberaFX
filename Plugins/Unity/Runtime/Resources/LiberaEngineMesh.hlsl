#ifndef LIBERA_ENGINE_MESH_INCLUDED
#define LIBERA_ENGINE_MESH_INCLUDED
// #380: 1 when the draw's mesh is an imported one, 2 when that has no UVs (LiberaFxProceduralResource.EngineModel). Its V grows up, a Procedural Material's down; its vertex
// colour is not a colour of the effect.
float _LiberaEngineModel;
float2 LiberaMeshUv(float2 uv) { return abs(_LiberaEngineModel - 1.0) < 0.5 ? float2(uv.x, 1.0 - uv.y) : uv; }
float4 LiberaMeshColor(float4 color) { return _LiberaEngineModel > 0.5 ? float4(1, 1, 1, 1) : color; }
#endif
