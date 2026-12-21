uniform sampler2D pixel_program : filter_nearest, repeat_disable;
uniform int pixel_count=0;
uniform int pixel_output=0;
uniform float pixel_time=0.0;
// #300: a draw of several effects defines it before this text, to read each particle's own time.
#ifndef LIBERA_PIXEL_TIME
#define LIBERA_PIXEL_TIME pixel_time
#endif
uniform float pixel_emission=1.0;
// #343 (Surface.lsl): opaque and masked materials are drawn with the opaque scene, so their shaders define LIBERA_OPAQUE or
// LIBERA_MASKED before this text and never write ALPHA or read the scene's depth (both make Godot draw them with the
// transparent one).
uniform float pixel_surface=-2.0;
#if defined(LIBERA_MASKED)
#define LIBERA_SURFACE(opacity) if (LiberaSurfaceCut(opacity,pixel_surface)) discard;
#elif defined(LIBERA_OPAQUE)
#define LIBERA_SURFACE(opacity)
#else
#define LIBERA_SURFACE(opacity) ALPHA=opacity;
#endif
uniform sampler2D _Texture0 : filter_linear, repeat_enable;
uniform sampler2D _Texture1 : filter_linear, repeat_enable;
uniform sampler2D _Texture2 : filter_linear, repeat_enable;
uniform sampler2D _Texture3 : filter_linear, repeat_enable;
PixelOperation ReadPixelOperation(int i)
{
    vec4 header=texelFetch(pixel_program,ivec2(0,i),0);
    uint packed=uint(header.x);
    return PixelOperation(packed&63u,uint(header.y),uint(header.z),(packed>>6u)|(uint(header.w)<<16u),texelFetch(pixel_program,ivec2(1,i),0),texelFetch(pixel_program,ivec2(2,i),0),texelFetch(pixel_program,ivec2(3,i),0));
}
// Soft particles (soft-particles.md): how far the scene's depth lies behind a fragment along the view axis, and the
// fragment's camera distance, in metres. Call from fragment() with SCREEN_UV, VERTEX and INV_PROJECTION_MATRIX.
// Forward+ and Mobile use reversed-Z NDC depth 0..1; Compatibility uses -1..1. libera_metres_per_unit is
// 1 / the effect's unitsPerMetre (#162), set with the material binding; 1 at Godot's default basis.
uniform float libera_metres_per_unit=1.0;
#if defined(LIBERA_OPAQUE) || defined(LIBERA_MASKED)
vec4 LiberaSceneView(vec2 screen_uv, vec3 view_vertex, mat4 inv_projection)
{
    return vec4(65504.0,length(view_vertex)*libera_metres_per_unit,0.0,0.0);
}
#else
uniform sampler2D libera_scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
vec4 LiberaSceneView(vec2 screen_uv, vec3 view_vertex, mat4 inv_projection)
{
    float raw=texture(libera_scene_depth,screen_uv).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
    vec3 ndc=vec3(screen_uv,raw)*2.0-1.0;
#else
    vec3 ndc=vec3(screen_uv*2.0-1.0,raw);
#endif
    vec4 view=inv_projection*vec4(ndc,1.0);
    float scene=-view.z/view.w;
    return vec4(max(scene+view_vertex.z,0.0)*libera_metres_per_unit,length(view_vertex)*libera_metres_per_unit,0.0,0.0);
}
#endif
