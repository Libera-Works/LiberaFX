// #526, docs/design/post-process.md: the module after tone mapping, on a LiberaScreenRect. The values come from the LiberaPostProcessController.
shader_type canvas_item;
render_mode unshaded, blend_disabled;
#include "res://addons/liberafx/shaders/post_process/post_modules.gdshaderinc"
uniform float libera_radial_blur_strength = 0.0;
uniform vec2 libera_radial_blur_center = vec2(0.5);
void fragment() { COLOR = vec4(LiberaPostRadialBlur(SCREEN_UV, libera_radial_blur_strength, libera_radial_blur_center).rgb, 1.0); }
