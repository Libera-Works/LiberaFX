// #526, docs/design/post-process.md: the module after tone mapping, on a LiberaScreenRect. The values come from the LiberaPostProcessController.
shader_type canvas_item;
render_mode unshaded, blend_disabled;
#include "res://addons/liberafx/shaders/post_process/post_modules.gdshaderinc"
uniform float libera_chromatic_aberration_strength = 0.0;
void fragment() { COLOR = vec4(LiberaPostChromaticAberration(SCREEN_UV, libera_chromatic_aberration_strength).rgb, 1.0); }
