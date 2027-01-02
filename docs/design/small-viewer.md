# A small program that shows an effect without an engine open (#662)

**Status:** proposal of 2027-01-02, by reading only. Nothing is built, nothing was tried. Line counts marked *estimate* are guesses from reading.

**Decided before** (2026-12-26, [shared-plugin-code.md](shared-plugin-code.md)): no renderer of effects runs in the editor's process, because a crash would take unsaved work with it. A viewer is a separate program that connects through the live preview library, as an engine does. The preview in the user's engine stays the right look.

## Recommendation

**Yes, but do not write a renderer for it.** Make the viewer as a small exported program from our Godot plugin: the plugin already draws everything that Godot can draw, and already talks with the editor. About 1,000 lines (*estimate*), against about 10,000 for a renderer of our own. Do it after the release candidate, and begin with the trial below.

It helps in three cases that the live connection does not cover:

- Somebody tries LIBERA FX and has no engine project yet.
- The user's engine is closed, or takes long to start, and a quick look is enough.
- An AI assistant asks for pictures (`libera_preview_pictures`). Today only Godot answers that. The viewer could answer it for users of Unreal and Unity too, in Godot's look.

For somebody who has the engine open anyway it adds nothing.

## What is there to build on

| Part | Where | State |
| --- | --- | --- |
| Find the editor, check its certificate, connect again | `liberafx/LivePreview.h`, `LiberaPreviewConnection` | done; finding it by itself works on Windows only, elsewhere the invitation is pasted |
| Take packages, timeline, values and motion | `liberafx_live_preview.gd`, `liberafx_package_preview.gd` (726 lines) | done; made to work in a running scene of a debug export, too |
| Draw | the runtime of the Godot plugin (about 41,000 lines) | done |
| Camera, light and background for pictures | `liberafx_preview_pictures.gd` | done for pictures, not for a window |
| Export a program with the plugin | `Tools/Test-GodotFinishedGame.py` | done as a test |
| All the rules of a frame in Core | `GpuWork.h`, `DrawBatches.h`; the draw list of [foundation-2.md](foundation-2.md) (F5, F6) | the draw list is planned |

## Two ways

| | A. A renderer of our own | B. A program from the Godot plugin |
| --- | --- | --- |
| We write | window, graphics device, shader backend, buffers, draws for each renderer, materials, depth, lights, post process, tone mapping | one scene, camera control, background and floor, a line with the state, a button in the editor, packaging |
| Lines | about 10,000 (*estimate*) | about 1,000 (*estimate*): program 400, editor 200, packaging 150, tests 250 |
| To maintain | a fourth adapter: each new feature once more | nothing for each feature; it follows the plugin |
| Size on disk | small | about 115 MB: the program of Godot 4.8 for debug exports is 99 MB, our library 14 MB |
| After F5, F6 | the limits for an own engine in foundation-2.md add up to 1,450 lines. They are goals, and leave out all that an engine has already: device, materials, lights, post process | no change |

B contains an engine, but the user installs none, opens no project and waits for no import. That is what the issue asks for.

## What it would draw

Sprites, models, ribbons, metaballs, GPU particles, fluids, Procedural Textures and Materials, decals, lights, Render Targets and post process: what the column "Godot Forward+" of [Engine differences](../site/engine-differences.md) says, with the same limits.

## What it cannot show

- **Assets of the user's engine**: textures, materials and models of the project. It has no project. A missing asset must be **named in the window**, not silently left out. The small pictures on the cards (#481) need the engine as well.
- **The look of Unreal or Unity**: their lights, exposure, post process and sorting. The title says "Viewer", and a line says that the engine decides.
- **The user's scene**: Scene Depth and collision only meet the viewer's own floor.
- **The user's game**: its Signals and values, except those that the editor sends.
- **The cost in the user's engine.** It must not show times as if they were those.

## The trial, before anything else

Export one scene with the live preview for debug, start it beside the editor, and answer:

1. Does an effect whose Target Engines are only Unreal or Unity come through, or must the editor make a package for the viewer besides? If it must, how much is that?
2. How long from the click to the first picture? If it is no faster than an open engine project, stop.
3. Can the viewer and the user's engine be connected at the same time, each with its own package?
4. Does a crash of the viewer leave the editor alone, and can the viewer be started again?

## For the user to decide

1. **May the viewer be a Godot program inside?** Recommended: yes. Otherwise wait until F6 and F8 are done, and judge way A with their numbers.
2. **In the download of the editor, or a separate one?** Recommended: separate, fetched with a button as the plugins are (#365), because of its 115 MB.
3. **When?** Recommended: after the release candidate. No part of foundation 2 waits for it.
