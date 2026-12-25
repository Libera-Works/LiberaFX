// #526, docs/design/post-process.md: the module after tone mapping, on a LiberaScreenRect. The values come from the LiberaPostProcessController.
shader_type canvas_item;
render_mode unshaded, blend_disabled;
#include "res://addons/liberafx/shaders/post_process/post_modules.gdshaderinc"
uniform vec3 libera_flash_color = vec3(0.0);
void fragment() { COLOR = vec4(LiberaPostFlash(SCREEN_UV, libera_flash_color, 1.0).rgb, 1.0); }
