// LIBERA FX sprite material helpers for Godot spatial shaders (docs/design/sprite-materials.md).
//
//   shader_type spatial;
//   #include "res://addons/liberafx/shaders/libera_color.gdshaderinc"
//   #include "res://addons/liberafx/shaders/libera_sprite.gdshaderinc"
//   uniform sampler2D Texture : source_color, hint_default_white, filter_linear_mipmap, repeat_disable;
//   void vertex() { LIBERA_SPRITE_VERTEX }
//   void fragment() {
//       vec4 c = LiberaFlipbookSample(Texture, UV);
//       c = vec4(LiberaLinear(c.rgb), c.a) * LiberaColor(); // linear light
//       ALBEDO = LiberaOutput(c.rgb);
//       ALPHA = c.a;
//   }
//
// A Libera sprite is a unit quad instance drawn with this material. Channels 0-3 (the Render Graph
// color) are the instance custom data (INSTANCE_CUSTOM). Channels 4-19 are in the per-instance data
// texture libera_sprite_data, which the Libera runtime binds: four RGBA32F texels per instance,
// 1024 instances per row. The texels hold, in order:
//   4-7    current cell rect (u, v, width, height; top-left origin)
//   8-11   next cell rect
//   12-15  blend, frame position, frame count, phase
//   16-19  age, normalized age, lifetime, random
// Without sprite data the rects are zero and the helpers show the whole texture.
// The cell math is the shader SDK's SpriteMaterial.lsl; keep the two in step.
#ifndef LIBERA_SPRITE_INCLUDED
#define LIBERA_SPRITE_INCLUDED

// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py.
#define LIBERA_SPRITE_ROWS 4
#define LIBERA_SPRITE_RECT_CURRENT 0
#define LIBERA_SPRITE_RECT_NEXT 1
#define LIBERA_SPRITE_FLIPBOOK 2
#define LIBERA_SPRITE_PARTICLE 3
// End of the generated rows.

uniform sampler2D libera_sprite_data : hint_default_black, filter_nearest, repeat_disable;
varying flat vec4 libera_color;
varying flat vec4 libera_rect_current;
varying flat vec4 libera_rect_next;
varying flat vec4 libera_times;
varying flat vec4 libera_ages;
varying flat int libera_instance;

// One block (0-3) of an instance's channels 4-19.
vec4 LiberaSpriteChannels(int index, int block)
{
    return texelFetch(libera_sprite_data, ivec2((index % 1024) * LIBERA_SPRITE_ROWS + block, index / 1024), 0);
}

// Put this in vertex(): it reads the instance's channels for the fragment helpers.
#define LIBERA_SPRITE_VERTEX libera_instance = INSTANCE_ID; libera_color = INSTANCE_CUSTOM; libera_rect_current = LiberaSpriteChannels(INSTANCE_ID, LIBERA_SPRITE_RECT_CURRENT); libera_rect_next = LiberaSpriteChannels(INSTANCE_ID, LIBERA_SPRITE_RECT_NEXT); libera_times = LiberaSpriteChannels(INSTANCE_ID, LIBERA_SPRITE_FLIPBOOK); libera_ages = LiberaSpriteChannels(INSTANCE_ID, LIBERA_SPRITE_PARTICLE);

// The texture coordinate inside a cell rect of the quad's own 0..1 coordinate (top-left origin).
vec2 LiberaFlipbookCellUv(vec2 quad_uv, vec4 rect)
{
    return rect.xy + clamp(quad_uv, vec2(0.0), vec2(1.0)) * rect.zw;
}

// A whole-texture rect for instances drawn without sprite data (channels left at zero).
vec4 LiberaFlipbookRect(vec4 rect)
{
    return rect.z > 0.0 && rect.w > 0.0 ? rect : vec4(0.0, 0.0, 1.0, 1.0);
}

// Mixes the two flipbook samples.
vec4 LiberaFlipbookMix(vec4 sample_a, vec4 sample_b, float blend)
{
    return mix(sample_a, sample_b, clamp(blend, 0.0, 1.0));
}

// Channels 0-3: the Render Graph color.
vec4 LiberaColor()
{
    return libera_color;
}

// The two cell coordinates of the current and next frame and how to mix them (blend is 0 unless
// the renderer has frame blending on).
void LiberaFlipbookUV(vec2 quad_uv, out vec2 uv_a, out vec2 uv_b, out float blend)
{
    vec4 current = LiberaFlipbookRect(libera_rect_current);
    uv_a = LiberaFlipbookCellUv(quad_uv, current);
    uv_b = LiberaFlipbookCellUv(quad_uv, libera_rect_next.z > 0.0 && libera_rect_next.w > 0.0 ? libera_rect_next : current);
    blend = clamp(libera_times.x, 0.0, 1.0);
}

// Samples the current frame, crossfaded with the next one when frame blending is on.
vec4 LiberaFlipbookSample(sampler2D source, vec2 quad_uv)
{
    vec2 uv_a;
    vec2 uv_b;
    float blend;
    LiberaFlipbookUV(quad_uv, uv_a, uv_b, blend);
    vec4 sample_a = texture(source, uv_a);
    return blend > 0.0 ? LiberaFlipbookMix(sample_a, texture(source, uv_b), blend) : sample_a;
}

// The time values, for engine flipbooks and custom effects.
float LiberaFlipbookBlend() { return libera_times.x; }
float LiberaFramePosition() { return libera_times.y; }
float LiberaFrameCount() { return libera_times.z; }
float LiberaFlipbookPhase() { return libera_times.w; }
float LiberaAge() { return libera_ages.x; }
float LiberaNormalizedAge() { return libera_ages.y; }
float LiberaLifetime() { return libera_ages.z; }
float LiberaRandom() { return libera_ages.w; }
// The instance index (a composition draws parts * particles instances).
int LiberaInstance() { return libera_instance; }

#endif
