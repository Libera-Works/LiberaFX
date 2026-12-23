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

## Procedural Textures

The import makes a file for each Procedural Texture that does not change over time, but it draws the picture on the GPU, so it
cannot make one while the editor itself runs in Compatibility. Import the effect once with the editor in Forward+ or Mobile
and commit the files; the effect then plays in Compatibility too.

A texture that changes over time has no file. An effect that uses one, such as most flames, needs Forward+ or Mobile.

## Warnings

* **At import**, when the project uses Compatibility: the parts of this effect that cannot play, with the names of the textures.
* **In the game**, once for each effect: GPU particles or fluids were left out.

Changing the renderer of a project does not import its effects again. To see the import warnings after the change, select the
effects and press **Reimport** in the Import dock.
