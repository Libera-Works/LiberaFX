# What plays in Godot's Compatibility renderer

Forward+ and Mobile play every effect. **Compatibility** draws with OpenGL and has no compute shaders, so some parts of an
effect cannot run there.

| Part of the effect | In Compatibility |
| --- | --- |
| CPU particles: sprites, ribbons, models, metaballs, lights | Plays |
| Procedural Models and Procedural Materials | Play |
| Procedural Texture that a file shows (made by the import, or your own replacement) | Plays |
| Procedural Texture without a file | **The effect does not start** |
| GPU particles | Left out; the other parts play |
| Fluid 2D and Fluid 3D, and what shows their texture | Left out; the other parts play |
| Scene Depth | Cannot be captured |
| [Exposure compensation](procedural-resources.md#exposure-compensation) in your own materials (`exposure.gdshaderinc`) | Changes nothing: the camera's exposure does not reach `EMISSION` here |

## Procedural Textures

The import makes a file for each Procedural Texture that does not change over time ([textures as files](engine-integration.md#texture-assets)),
and the effect plays from that file. In Compatibility the import draws the picture on the CPU; it is the same picture that
the GPU draws in Forward+ and Mobile. The files stay when you change the renderer of the project.

There is no file, and so the effect does not start in Compatibility, when:

* the effect's project was never saved in the LIBERA FX editor: save it and export it again;
* the effect was imported without a window, for example on a build machine: import it once in the editor and commit the files;
* **Inside the effect** is chosen in the import settings or in the project settings;
* the file was deleted: set **Missing Files** to *Make again*.

A texture that changes over time has no file. An effect that uses one, such as most flames, needs Forward+ or Mobile.

## Warnings

* **At import**, when the project uses Compatibility: the parts of this effect that cannot play, with the names of the textures.
* **In the game**, once for each effect: GPU particles or fluids were left out.

Changing the renderer of a project does not import its effects again. To see the import warnings after the change, select the
effects and press **Reimport** in the Import dock. Two more cases need your attention:

* **Effects that an earlier version of LIBERA FX imported in Compatibility** have no files for their textures until you reimport them.
* **When you lose the effect's `.assets.tres` file and also change the renderer**, the next import does not recognize the texture
  file that is already there and makes a second one beside it. Commit the `.assets.tres` together with the effect; if it did
  happen, delete the file you do not need and reimport.
