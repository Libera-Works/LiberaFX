// LIBERA FX GPU Metaball surface for Godot spatial shaders (docs/design/metaball-renderer.md).
//
//   shader_type spatial;
//   #include "res://addons/liberafx/shaders/libera_metaball.gdshaderinc"
//   void vertex() { LIBERA_METABALL_VERTEX }
//   void fragment() {
//       ALBEDO = COLOR.rgb;
//   }
//
// The GPU Metaball Renderer builds its surface on the GPU. Godot draws it as chunks of placeholder
// vertices (VERTEX.x is the index inside a chunk, the instance picks the chunk), so an Engine Material
// for a GPU Metaball Renderer must fetch the real vertex in vertex(): LIBERA_METABALL_VERTEX sets
// VERTEX, NORMAL, COLOR (the Render Graph colour blended across the fused particles) and UV. Put it
// first in vertex(); the rest of vertex() sees the fetched values. Vertices past the published count
// collapse to the origin and draw nothing. Positions and normals are in the host scene under an
// identity object transform.
//
// The Libera runtime binds the uniforms below and turns libera_metaball_gpu on only for the GPU
// surface, so the same material also draws a CPU or Direct Metaball Renderer's ordinary mesh. There it turns
// libera_metaball_cpu on: Godot keeps a mesh's COLOR in 8 bits from 0 to 1, CUSTOM0 has the exact colour.
#ifndef LIBERA_METABALL_INCLUDED
#define LIBERA_METABALL_INCLUDED

uniform sampler2D metaball_vertices : filter_nearest, repeat_disable;
uniform int metaball_count_row = 0;
uniform int metaball_chunk_vertices = 6144;
uniform bool libera_metaball_gpu = false;
uniform bool libera_metaball_cpu = false;

// One lane of a published vertex: position, normal, colour, UV; 1024 vertices per row.
vec4 LiberaMetaballTexel(int index, int lane)
{
    return texelFetch(metaball_vertices, ivec2((index % 1024) * 4 + lane, index / 1024), 0);
}

// The surface vertex for placeholder position.x of chunk `chunk` (the instance).
void LiberaMetaballFetch(int chunk, inout vec3 position, inout vec3 normal_out, inout vec4 color_out, inout vec2 uv_out)
{
    if (!libera_metaball_gpu) return;
    int index = chunk * metaball_chunk_vertices + int(position.x + 0.5);
    int count = int(texelFetch(metaball_vertices, ivec2(0, metaball_count_row), 0).x + 0.5);
    position = vec3(0.0);
    normal_out = vec3(0.0, 1.0, 0.0);
    color_out = vec4(0.0);
    uv_out = vec2(0.0);
    if (index < count) {
        position = LiberaMetaballTexel(index, 0).xyz;
        normal_out = LiberaMetaballTexel(index, 1).xyz;
        color_out = LiberaMetaballTexel(index, 2);
        uv_out = LiberaMetaballTexel(index, 3).xy;
    }
}

// Put this first in vertex(): it replaces the placeholder vertex with the GPU surface's vertex, and the colour of a CPU
// surface with the exact one.
#define LIBERA_METABALL_VERTEX LiberaMetaballFetch(INSTANCE_ID, VERTEX, NORMAL, COLOR, UV); if (libera_metaball_cpu && !libera_metaball_gpu) { COLOR = CUSTOM0; }

#endif
