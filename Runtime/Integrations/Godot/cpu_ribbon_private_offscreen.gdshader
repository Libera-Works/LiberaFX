shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, blend_mix;
uniform sampler2D albedo_texture : source_color, filter_linear;
void fragment() {
    vec4 texel = texture(albedo_texture, UV);
    ALBEDO = texel.rgb * COLOR.rgb;
    ALPHA = texel.a * COLOR.a;
}
