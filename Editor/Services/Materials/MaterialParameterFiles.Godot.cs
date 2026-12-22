using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Materials;

// Godot (docs/design/shared-materials.md, section 5): addons/liberafx/shaders/params/parameters.gdshaderinc from LIBERA FX's
// list, with the function that reads an instance's values, and res://liberafx/params/<owner>.gdshaderinc from a project's,
// which includes it. The Visual Shader node (liberafx_parameter_node.gd) and the player's check read the names from these files.
public static partial class MaterialParameterFiles
{
    private const string GodotInclude = "res://addons/liberafx/shaders/params/parameters.gdshaderinc";

    // Lower case, as every file of the add-on's folder.
    private static IReadOnlyList<(string Name, string Text)> GodotFiles(MaterialParameterList list) => Own(list)
        ? [("parameters.gdshaderinc", Names(list, hlsl: false, GodotUsage.ReplaceLineEndings("\n"), GodotReader.ReplaceLineEndings("\n")))]
        : [(BaseName(list) + ".gdshaderinc", Names(list, hlsl: false, $"#include \"{GodotInclude}\"\n"))];

    private const string GodotUsage = """
        //   shader_type spatial;
        //   #include "res://liberafx/params/studio.gdshaderinc"   // the project's names; it includes this file
        //   varying flat vec4 glow;
        //   void vertex() { glow = LIBERA_PARAMETER(studio_Glow); }
        //   void fragment() { ALBEDO = glow.rgb; }
        //
        // An instance's values exist in vertex() only: carry them to fragment() in a varying.

        """;

    // Must agree with src/Renderer/LiberaFxGodotMaterialParameters.cpp (the texture and the place).
    private const string GodotReader = """
        // Every instance's values, one texture for all effects; LIBERA FX registers and fills it.
        global uniform sampler2D libera_parameter_values;
        // Where the drawn instance's values are, set by LIBERA FX on each draw whose material includes this file: the first
        // texel + 1 (0: not drawn by LIBERA FX, every value is its default; -1: the colour only), texels per instance, the
        // sprite's own blocks (first + 256 * count) and the first block after them. A block is four channels, a texel.
        instance uniform ivec4 libera_parameter_place = ivec4(0);

        vec4 LiberaParameterAt(int instance_id, vec4 color, int channel, vec4 other)
        {
            if (libera_parameter_place.x == 0) return other;
            if (channel == 0) return color;
            int count = libera_parameter_place.z >> 8;
            int at = channel / 4 - (libera_parameter_place.z & 255);
            if (at < 0 || at >= count)
            {
                at = count + channel / 4 - libera_parameter_place.w;
                if (at < count || at >= libera_parameter_place.y) return other;
            }
            int texel = libera_parameter_place.x - 1 + instance_id * libera_parameter_place.y + at;
            int width = textureSize(libera_parameter_values, 0).x;
            return texelFetch(libera_parameter_values, ivec2(texel % width, texel / width), 0);
        }

        // In vertex(): the instance's value of owner_Name, or its default when the draw does not pass it.
        #define LIBERA_PARAMETER(name) LiberaParameterAt(INSTANCE_ID, INSTANCE_CUSTOM, LIBERA_CHANNEL_##name, LIBERA_DEFAULT_##name)

        """;
}
