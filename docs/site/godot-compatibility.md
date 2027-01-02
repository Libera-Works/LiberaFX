---
title: "What plays in Godot's Compatibility renderer"
---

# What plays in Godot's Compatibility renderer

Forward+ and Mobile play every effect; Mobile shows at most 8 decals on one mesh. **Compatibility** draws with OpenGL and has no compute shaders, so some parts of an
effect cannot run there.

| Part of the effect | In Compatibility |
| --- | --- |
| CPU particles: sprites, ribbons, models, metaballs, lights | Plays |
| Decals of CPU particles and of a Direct Draw | Play, at most [8 on one mesh](decal-renderer.md#eight-decals) and 64 in one view. Mobile has the limit of 8 too |
| Procedural Models and Procedural Materials | Play |
| Procedural Texture that a file shows (made by the import, or your own replacement) | Plays |
| Procedural Texture without a file | Left out; its materials read [black, fully transparent](procedural-resources.md#no-picture), and the other parts play |
| Sprites and models whose Render Graph reads the camera, or that sort by View Depth or Distance | Play, but follow one camera: a second camera that draws at the same time (split screen) sees them as the first one does. Ribbons and metaballs follow each camera |
| GPU particles | Left out; the other parts play |
| Fluid 2D and Fluid 3D, and what shows their texture | Left out; the other parts play |
| Post process (flash, vignette, colours, blur) and distortion | Left out, without a warning; the other parts play |
| Scene Depth | Cannot be captured |
| Post process | Left out; the other parts play |
| [Exposure compensation](procedural-resources.md#exposure-compensation) in your own materials (`exposure.gdshaderinc`) | Changes nothing: the camera's exposure does not reach `EMISSION` here |

## Colours

An effect has the same colours in every renderer of Godot. Two things are different in Compatibility:

* **Transparent draws over each other.** Compatibility mixes transparent and additive pixels in sRGB values, Forward+ and Mobile in
  linear light. A half-transparent edge and overlapping glows look a little different there. This is how the renderer works.
* **Your own shaders.** The colours of an effect are linear light, but `ALBEDO` and `EMISSION` take sRGB values in Compatibility, and a
  `source_color` texture gives them. Without a conversion the effect looks too dark. Two functions do it, and change nothing in
  Forward+ and Mobile:

```glsl
shader_type spatial;
render_mode unshaded;
#include "res://addons/liberafx/shaders/libera_color.gdshaderinc"
#include "res://addons/liberafx/shaders/libera_sprite.gdshaderinc"
uniform sampler2D Texture : source_color;
void vertex() { LIBERA_SPRITE_VERTEX }
void fragment() {
    vec4 c = LiberaFlipbookSample(Texture, UV);
    c = vec4(LiberaLinear(c.rgb), c.a) * LiberaColor(); // the texture as linear light, times the effect's colour
    ALBEDO = LiberaOutput(c.rgb);                       // once, at the end
    ALPHA = c.a;
}
```

Materials without a shader of their own, such as `StandardMaterial3D`, take vertex colours as they are: a CPU metaball with one that uses
the vertex colour as albedo looks too dark in Compatibility. Use the built-in look or a shader with `LiberaOutput(COLOR.rgb)`.

## Procedural Textures

The import makes a file for each Procedural Texture that does not change over time ([textures as files](engine-integration.md#texture-assets)),
and the effect plays from that file. In Compatibility the import draws the picture on the CPU; it is the same picture that
the GPU draws in Forward+ and Mobile. The files stay when you change the renderer of the project.

There is no file, and so the effect plays [without the picture](procedural-resources.md#no-picture) in Compatibility, when:

* the effect's project was never saved in the LIBERA FX editor: save it and export it again;
* the effect was imported without a window, for example on a build machine: import it once in the editor and commit the files;
* **Inside the effect** is chosen in the import settings or in the project settings;
* the file was deleted: set **Missing Files** to *Make again*.

A texture that changes over time has no file. To see all of an effect that uses one, such as most flames, use Forward+ or Mobile.

## Warnings

* **At import**, when the project uses Compatibility: the parts of this effect that cannot play, with the names of the textures.
* **In the game**, once for each effect: GPU particles or fluids were left out. Once for each card: a Procedural Texture was left out.

Changing the renderer of a project does not import its effects again. To see the import warnings after the change, select the
effects and press **Reimport** in the Import dock. Two more cases need your attention:

* **Effects that an earlier version of LIBERA FX imported in Compatibility** have no files for their textures until you reimport them.
* **When you lose the effect's `.assets.tres` file and also change the renderer**, the next import does not recognize the texture
  file that is already there and makes a second one beside it. Commit the `.assets.tres` together with the effect; if it did
  happen, delete the file you do not need and reimport.
