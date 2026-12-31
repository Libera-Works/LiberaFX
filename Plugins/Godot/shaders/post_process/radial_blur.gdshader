// #526, #556, docs/design/post-process.md: the module after tone mapping, on a LiberaScreenRect. The values come from the LiberaPostProcessController.
shader_type canvas_item;
render_mode unshaded, blend_disabled;
#include "res://addons/liberafx/shaders/post_process/post_modules.gdshaderinc"
uniform float libera_radial_blur_opacity = 1.0;
uniform float libera_radial_blur_taps = 24.0;
// Only where nothing can draw the buffer (Compatibility): up to 8 places, 3 rows each.
uniform int libera_radial_blur_count = 0;
uniform vec4 libera_radial_blur_places[24];
void fragment()
{
	vec4 sum = vec4(textureLod(libera_radial_blur, SCREEN_UV, 0.0).xyz, 1.0);
	if (libera_radial_blur_count > 0)
	{
		sum = vec4(0.0);
		for (int place = 0; place < libera_radial_blur_count; ++place)
			sum += LiberaRadialBlurPlace(SCREEN_UV, libera_radial_blur_places[place * 3], libera_radial_blur_places[place * 3 + 1],
				libera_radial_blur_places[place * 3 + 2].xyz, SCREEN_PIXEL_SIZE.y / SCREEN_PIXEL_SIZE.x, 1.0);
	}
	COLOR = vec4(LiberaPostRadialBlurAlong(SCREEN_UV, FRAGCOORD.xy, sum, libera_radial_blur_opacity, libera_radial_blur_taps, vec3(1.0, 0.0, 1.0)).rgb, 1.0);
}
