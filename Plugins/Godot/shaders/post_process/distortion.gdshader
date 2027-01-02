// #526, docs/design/post-process.md: the module after tone mapping, on a LiberaScreenRect. The values come from the LiberaPostProcessController.
shader_type canvas_item;
render_mode unshaded, blend_disabled;
#include "res://addons/liberafx/shaders/post_process/post_modules.gdshaderinc"
uniform sampler2D libera_distortion : repeat_disable, filter_linear, hint_default_black;
uniform float libera_distortion_strength = 0.0;
void fragment() {
	vec4 here = textureLod(libera_distortion, SCREEN_UV, 0.0);
	vec2 from = LiberaPostDistortionFrom(SCREEN_UV, here.rg * libera_distortion_strength);
	COLOR = vec4(LiberaPostDistortion(SCREEN_UV, from, here.b, textureLod(libera_distortion, from, 0.0).b).rgb, 1.0);
}
