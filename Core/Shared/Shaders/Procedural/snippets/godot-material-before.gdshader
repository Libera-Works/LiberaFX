uniform sampler2D pixel_program : filter_nearest, repeat_disable;
uniform int pixel_count=0; // one more than the steps; 0 is no program
uniform int pixel_output=0; // a register, or -1 - n for constant row n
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
// LIBERA_WATER (#470, LiberaWaterFade.h) is what the water of a Fluid 3D in front of the pixel leaves of it.
// LIBERA_SURFACE(light, opacity) writes the pixel. The opacity stays as it is, also below 0 and above 1 (#548); LiberaOutput is in libera_color.gdshaderinc.
#if defined(LIBERA_ADDITIVE)
// #647: additive light gets weaker in the fog of the scene. Godot would add the fog's colour too, and a shader cannot ask how much fog there is,
// so this is its formula with the values of the Environment: density, and with a depth the begin, end and curve; then the height and its density.
// For an effect of another view than Game: a camera that sees one layer alone is that of a View Place, which has no fog.
uniform vec4 libera_fog=vec4(0.0);
uniform vec2 libera_fog_height=vec2(0.0);
float LiberaFogThrough(vec3 view_vertex, mat4 inv_view, uint layers)
{
#ifdef LIBERA_LIGHT_SHADER
    if ((layers&(layers-1u))==0u) return 1.0;
#endif
    float metres=length(view_vertex);
    float amount=libera_fog.z>0.0 ? pow(smoothstep(libera_fog.y,libera_fog.z,metres),libera_fog.w)*libera_fog.x : 1.0-exp(min(0.0,-metres*libera_fog.x));
    if (abs(libera_fog_height.y)>=0.0001) amount=max(amount,1.0-exp(min(0.0,((inv_view*vec4(view_vertex,1.0)).y-libera_fog_height.x)*libera_fog_height.y)));
    return 1.0-clamp(amount,0.0,1.0);
}
#define LIBERA_FOGGED(light) ((light)*LiberaFogThrough(VERTEX,INV_VIEW_MATRIX,CAMERA_VISIBLE_LAYERS))
#else
#define LIBERA_FOGGED(light) (light)
#endif
#if defined(LIBERA_MASKED)
#define LIBERA_SURFACE(light, opacity) if (LiberaSurfaceCut(clamp(opacity,0.0,1.0),pixel_surface)) discard; ALBEDO=LiberaOutput(light);
#elif defined(LIBERA_OPAQUE)
#define LIBERA_SURFACE(light, opacity) ALBEDO=LiberaOutput(light);
#elif defined(LIBERA_LIGHT_SHADER)
// #125: light without coverage (LiberaFxGodotSurface.h).
#define LIBERA_SURFACE(light, opacity) LIBERA_LIGHT(LIBERA_FOGGED(light), (opacity)*LIBERA_WATER)
#else
#define LIBERA_SURFACE(light, opacity) ALBEDO=LiberaOutput(LIBERA_FOGGED(light)); ALPHA=(opacity)*LIBERA_WATER;
#endif
LIBERA_EACH(Texture_#){uniform sampler2D _Texture_# : source_color, filter_linear_mipmap, repeat_enable;
}// A Procedural Texture has linear light in every renderer: source_color does nothing to its format. A picture of the project has sRGB
// values, which the Compatibility renderer gives as they are stored: a bit for each slot with one (#647).
uniform int libera_picture_slots = 0;
// #423: a normal map has numbers, which source_color took for sRGB where the format has such a twin: a bit for each slot, to take it back.
uniform int libera_number_slots = 0;
vec4 LiberaPictureLight(vec4 value, int slot)
{
    if (((libera_number_slots>>slot)&1)!=0) return vec4(mix(value.rgb*12.92,1.055*pow(max(value.rgb,vec3(0.0)),vec3(0.416666667))-0.055,step(vec3(0.0031308),value.rgb)),value.a);
    return ((libera_picture_slots>>slot)&1)!=0 ? vec4(LiberaLinear(value.rgb),value.a) : value;
}
// The rows of the program lie in a texture 256 wide.
vec4 ReadPixelRow(uint row) { return texelFetch(pixel_program,ivec2(int(row&255u),int(row>>8u)),0); }
// Soft particles (soft-particles.md): how far the scene's depth lies behind a fragment along the view axis, and the
// fragment's camera distance, in metres. Call from fragment() with SCREEN_UV, VERTEX and INV_PROJECTION_MATRIX.
// Forward+ and Mobile use reversed-Z NDC depth 0..1; Compatibility uses -1..1. libera_metres_per_unit is
// 1 / the effect's unitsPerMetre (#162), set with the material binding; 1 at Godot's default basis.
uniform float libera_metres_per_unit=1.0;
// The last members of ParticleMaterialValues in fragment(), in view space: the normal, the way to the camera, LIBERA's axes of the world (Godot's
// Z looks back, docs/design/material-axes.md), the camera's, which are those of view space, and the plane of the triangle.
#define LIBERA_SURFACE_ANGLE NORMAL,(PROJECTION_MATRIX[3][3]>0.5?vec3(0.0,0.0,1.0):-VERTEX),VIEW_MATRIX[0].xyz,VIEW_MATRIX[1].xyz,-VIEW_MATRIX[2].xyz,vec3(1.0,0.0,0.0),vec3(0.0,1.0,0.0),vec3(0.0,0.0,1.0),dFdx(VERTEX),dFdy(VERTEX)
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
