// #526, docs/design/post-process.md: the module after tone mapping, on a LiberaScreenRect. The values come from the LiberaPostProcessController.
shader_type canvas_item;
render_mode unshaded, blend_disabled;
#include "res://addons/liberafx/shaders/post_process/post_modules.gdshaderinc"
uniform sampler2D libera_distortion : repeat_disable, filter_linear, hint_default_black;
uniform float libera_distortion_strength = 0.0;
void fragment() { COLOR = vec4(LiberaPostDistortion(SCREEN_UV, textureLod(libera_distortion, SCREEN_UV, 0.0).rg * libera_distortion_strength).rgb, 1.0); }
