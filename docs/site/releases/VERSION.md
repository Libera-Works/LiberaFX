---
title: VERSION Preview release notes
release_version: "VERSION"
---

# LIBERA FX VERSION (Preview)

> **Preview (pre-release), not a release candidate:** file formats can still change. Verify `SHA256SUMS.txt` on the [GitHub Release page](https://github.com/Libera-Works/LiberaFX/releases/tag/vVERSION) before deploying.

Released on **DATE** (`SHORT_SHA`).

A large release: lights from particles, GPU particles that can do almost all that CPU particles can, new noise and tile pictures, models that move by themselves, new water, and one clear way to control an effect from the game. Many looks and names change, so read [Before you update](#before-you-update) first.

> **A fault of 2026.12.583 can delete graphs without a message.** Read [Check your projects for lost graphs](#lost-graphs) before you update: the steps to get them back need the old version.

## Highlights

- **Particles light the scene.** A [Light renderer](../light-renderer.md) makes each particle of a CPU or GPU particle system a light, or gives a Direct Draw one light. *Fake lights* are made for many lights; *engine lights* are real lights of Unreal, Unity or Godot.
- **GPU particles catch up with CPU particles.** F-Curve, the noises, rotations, Collide, World Field and Point Set nodes work in [GPU kernels](../gpu-particles.md#gpu-graph-groups), also in Graph Groups. The standard modules are the same for both. GPU particles read a fluid of their own effect in the same frame.
- **Pictures without a painting program.** One **Noise** node has [all kinds of noise](../noises.md), and new nodes draw [tiles and shapes](../procedural-resources.md#tiles) and [lines with a core and a rim](../procedural-resources.md#lines). The editor shows what a picture costs. A material reads up to 12 textures instead of 4.
- **Models that move by themselves.** A [Vertex Animation](../vertex-animation.md) plays an animated `.glb` on many particles, each at its own moment, without bones.
- **Water, smoke and fire.** Water has thickness: thin water is clear, deep water is dark. It can throw [spray](../point-sets.md#spray-of-water) (experimental). Smoke and fire take the [light of the scene](../fluid.md#light) and cast a shadow on themselves. [Carry Field](../fields.md#carry-field) lets a noise swirl with the smoke.
- **Words and files become particles.** [Text](../point-sets.md#text) turns letters into points, and [Point File](../point-sets.md#point-files) reads OBJ, PLY, glTF and FBX.
- **One object controls an effect.** Play, Restart, Finish, Stop, Set Property and Send Signal have the same names and rules in the three engines, and the event **Finished** says when an effect is over. Start with [Control an effect from the game](../control-from-the-game.md).
- **Effects in animations and cutscenes.** Play an effect on a range of [an animation, a Timeline, Sequencer or an AnimationPlayer](../animations-and-cutscenes.md). A fast sword leaves an even trail, because births are now spread along the way of a moving emitter.
- **An easier start.** **File > New from template** begins with a finished effect, the tutorial [Make a hit effect](../first-hit.md) goes on from there, and the page [Samples](../samples.md) shows every bundled effect with a picture. The editor has a tighter, grey look.

## Before you update {#before-you-update}

### 1. Check your projects for lost graphs {#lost-graphs}

This is a fault of the editor of 2026.12.583; earlier versions may have it too. It is repaired in this version.

**What happened:** some edits deleted graphs that are not on the open canvas, without a message:

- moving nodes into a Graph Group (by dragging, or by an AI client), or replacing an unknown node, at the top of the effect: its World Field, World Topology, Local Field, Local Topology and Attribute graphs were deleted;
- the same edits inside a particle: its Topology and Constraint cards were deleted.

**What to do:** open the projects in which you made such an edit **in 2026.12.583**, and look whether these graphs are still there. If one is missing:

1. While the project is still open since the edit, Undo brings the graph back.
2. If the project was saved with its undo history, go back in the History panel to the state before the edit.
3. Otherwise take the file from version control or a backup.

Do this before the update: this version does not take over the undo steps of older versions.

### 2. Make a copy, then open your projects

- **Copy your projects first.** A project of 2026.12.583 opens, but without its old undo steps, and the editor says so. The next save removes them from the file.
- **Nodes that no longer exist are not converted.** They show as unknown nodes, and the effect does not export until you replace them. This version has no conversion script, and saving keeps no copy of the old file ([Open a project from an earlier version](../authoring.md#open-a-project-from-an-earlier-version)). What to use instead:

| Gone | Use instead |
| --- | --- |
| Value Noise, Gradient Noise, Cellular, Cell Edges, Fractal, Ridged, Curl (pictures) | [Noise and Curl Noise](../noises.md). A noise always tiles now: for a coarse one, use Scale 16 behind a Transform UV of 0.1 to 0.2 |
| Emitter Sphere, Emitter Box, Emitter Circle | [Emit from Shape](../point-sets.md#emit-from-shape); for a direction, Random In Sphere; in a GPU kernel the modules Sphere, Box and Torus Location. Torus Location lies on the ground; the old circle stood upright |
| CPU Particle Burst, Emitter Burst | The burst in the Emission stage |
| Emitter Delta Row (4 nodes) | Emitter Input → Delta Matrix, with Break Matrix |
| Source (Skeletal Pose Source) | External Points with From = Bones and sockets. It also finds sockets and works on the GPU, in Spawnable Groups and in Godot. Remove the Libera Skeletal Pose Target components |
| Post Process Screen | [Output Properties and a LIBERA Post Process Controller in the scene](../engine-integration.md#post-process-screen-node) |
| **Smoothing** in the Topology rules | The node [Interpolate](../particle-topology.md#interpolate) below the rule. The project opens **without** its smoothing and without an unknown node, so look at your ribbons |
| CPU attributes Custom 0 to 3 | Named attributes in the list **Custom Attributes** of the CPU Particle |
| FSin, FCos, FTan, FAtan2, FPow, FExp, FLog | The node without the F. Its [Precision](../scalar-math-nodes.md#precision) is Fast or Exact |
| Rotate Point, Translate Point | Transform Point or Transform; Add |
| The four Set Material cards, the four Read Particle By ID cards | One Set Material Param with a Type; one Read Particle By ID with a pin for each attribute |
| The Preview Value of an Input Property | Its **Initial value**, for the preview and the game. A number in the old field is not taken over |

### 3. Export everything again

Export **every** effect and every Point Set library again with this version. The plugins refuse old packages with pictures, materials, Spawnable Groups or Point Set libraries, and several fixes need the new export. An older plugin also refuses new packages, so update the editor, the converter and the plugins together. If your project has material parameters, run `LiberaFxConverter parameters` once more.

### 4. In your engine

- **Every engine:** effects that you placed in levels, scenes and prefabs have to be **placed again**, and scripts and Blueprints need the [new names](#new-names). No old name works.
- **Unreal:** after the update, open **Edit → Plugins**, tick **Libera Runtime for Unreal** and restart, before you open a level with effects. The prebuilt plugin is off until a project turns it on. If you linked the plugin from the sources, run `python Plugins/Unreal/Install-LiberaRuntimeForUnreal.py --project-path <project>.uproject --link` again. For render target slots, import `project.lfxsettings` and choose the asset as **Project Asset** ([Slots in Unreal](../render-targets.md)).
- **Unity:** the limits of Spawnable Groups on a component have to be entered again. A Seed that is saved on a placed effect counts only after you switch on **Override Seed**.
- **Godot:** copy both libraries for each system from `bin`: `liberafx_godot` and `liberafx_godot.release`.
- **Every engine:** an import now also makes the effect's Procedural Textures [as assets beside it](../engine-integration.md#texture-assets). Unity does this for every `.lfxp` right after the update. What you edit, move or delete stays as you left it, and a project setting keeps the textures inside the effect.

### 5. Look at your effects

These looks change on purpose:

- **GPU ribbons** are half as wide: Size 1 is 1 m, as for sprites and CPU ribbons. Double the **Width multiplier** to keep the old look.
- **All water of a Fluid 3D** looks different. **Color** is the light that is left in deep water, and its opacity how fast light is lost. **Foam** shows where water rubs on water. Water can also look faster, because it lost time before.
- **Unreal:** Fluid 2D, Fluid 3D and GPU ribbons with the built-in look follow exposure, bloom and tone mapping. Smoke gets darker in a bright scene and brighter in a dim one. Metaballs with a vertex colour are darker; they were too bright.
- **Godot:** colours in the Compatibility renderer are as bright as in the other two; they were too dark.
- **Decals** with a picture lie in Unreal and Godot as they do in Unity. In Unreal they were turned by 90 degrees, in Godot mirrored.
- **Time** in Spawn and Update of CPU particles is the time of the effect, not the particle's age. Wire **Particle Age** for something over a particle's life. The module Noise Force needs its update when you gave it values of your own.
- **World Fields in effects with Spawnable Groups** blow with their own strength. They were counted once more for each running instance, so you may need a higher Strength.
- **An effect that has only Signals and values** now ends after its first step when **End automatically when idle** is on. Switch it off, or give the effect a Life Time.

## Controlling an effect from the game {#new-names}

The most used names, before and after. The [full table for each engine](https://github.com/Libera-Works/LiberaFX/blob/vVERSION/docs/design/game-api.md#3-names-before-and-after) is in the repository.

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| The object | `ULiberaSpawnableComponent` → `ULiberaEffectComponent` | `LiberaFxSpawnableComponent` → `LiberaFxEffect` | `LiberaEffectPlayer` → `LiberaFxEffect` (a Node3D) |
| The asset | `ULiberaSpawnableAsset` (as before) | `LiberaFxSpawnableAsset` → `LiberaFxEffectAsset` | `LiberaFxPackage` (as before) |
| Start again | `Play(true)` → `Restart()` | `Play(true)` → `Restart()` | `play(…)` → `restart()` |
| Stop at once | `ForceTerminate()` → `Stop()` | `ForceTerminate()` → `Stop()` | `force_terminate()` → `stop()` |
| Send a Signal | `FireGameSignal…` → `SendSignal…` | `FireGameSignal…` → `SendSignal…` | `fire_game_signal…` → `send_signal` |
| Set a value | `SetGame…Property` → `SetProperty…` | `SetGameProperty` → `SetProperty` | `set_game_property` → `set_property` |
| Hear a Signal | `OnGameIoEvent` → `OnSignal` | `GameIoEventReceived` → `SignalReceived` | `game_io_event` → `signal_received` |
| Hear a changed value | `OnGameIoEvent` → `OnPropertyChanged` | `GameIoEventReceived` → `PropertyChanged` | `game_io_event` → `property_changed` |
| Time scale | `PlayRate` → `TimeScale` | `playRate` → `timeScale` | `set_time_scale` → `time_scale` |
| Load ahead | `PrewarmEffect` → `Prewarm` | `PrewarmEffect` → `Prewarm` | `prewarm_package(…)` → `prewarm()` |

**What behaves differently:**

- **Play on an effect that is playing does nothing.** Restart starts it again.
- **Set Property works before Play, and the value stays** over Stop, Restart and a new Play, until Clear Property. If you pool objects, call Clear Properties when one goes back.
- An effect has one of six states: Idle, Loading, Playing, Ending, Finished, Failed. *Is playing* is also true while it is paused.
- **Stop always ends the effect in the call**, also one that has not started or has failed. It runs no graph any more.
- A Signal that the effect sends as an answer arrives with the next frame of the effect, not inside your call.
- If the Point Set library of an effect is missing, the effect waits (Loading), and one warning names the library.
- The view name `Menu` has no special meaning any more, and Menu Camera is gone. Use `SetCameraView("Menu", camera)`, in Godot `set_camera_view`.
- The event for CPU particles ("Pop CPU Particle Event") is gone. Wire the **Particle Output Signal** to an Output Signal; the game hears it like every Signal.
- Godot: `duration` is gone; use a Life Time in the effect or `finish(seconds)`. The event is an object `LiberaFxGameIoEvent`, not a Dictionary. Hiding the node or a parent hides the effect.

**New:**

- The event **Finished** comes once for each Play and says why: Ended, Stopped or Failed. **When Finished** hides or removes the object by itself.
- [Globals](../game-io.md#globals-in-the-game): one value or Signal for all effects of the game, such as the wind.
- A Signal says where it was sent, and you can read the effect's Output Properties of that moment. A [State Signal](../game-io.md#state-signal) says which effect sent it and that it is gone.
- [Seeds](../time-and-determinism.md#seeds): repeat the random look of one effect, or of the whole game.
- All three engines play effects on [a server without graphics](../engine-integration.md#no-graphics). Dedicated server builds are not checked yet.

## Changes by area

### Editor

- **Look:** the grey scheme **LiberaFX - Smoky Quartz** is the default. The violet one is now called LiberaFX - Amethyst, the light one LiberaFX - Moonstone; a scheme or text size that you chose stays. Inputs and list rows are lower, the text size is 13, every parameter is one row, and a number with a fraction always shows its point (0.0).
- **Parent** is the first pin of Transform. Wires keep their pins.
- Searches show the whole name of a node.
- **New nodes:** Variable, Read Variable and Set Variable; Select; And, Or, Xor and Not; Branch, which sends a Signal by a condition and takes the place of Quality Branch in the lists.
- **Fewer entries in the lists:** Group Input, Spawn Input, Particle Input and the like are one entry each, with a Type.
- **Project files are smaller:** they hold only the changes of the undo history, compressed. You choose how much is saved.
- A node that a renderer of your project cannot draw is [grey, and says why](../engine-differences.md#grey-nodes). [Feature Levels](../quality-lod.md#feature-levels) switch parts of an effect off for small renderers.
- The preview says when a GPU sprite, model or ribbon is drawn outside its **Bounds**. Before, such an effect vanished without a word. **Fit the box to the preview** sets the box.
- A Procedural Texture can be [written as pictures](../procedural-resources.md#write-pictures) and played as a sprite with its own timing; so can a [fluid](../fluid.md#pictures), with Godot connected. The editor asks for the folder each time.
- Undo, redo, the History panel and the open Node List stay quick in large graphs. Every open window follows a change of the language.
- **[Node packs](../node-packs.md)** of your own: a formula is a node of every graph, a shader function runs in Godot and Unity, and C# code can build nodes. A sample pack comes with the editor.
- **AI clients:** an AI builds a graph in blocks, checks it with pictures and can place modules with `group-add` (`gpu_modules` is gone). `libera_write_pictures` needs the folder.
- 105 samples, many of them new or rebuilt, for example HitShield, SwordTrail, CpuButterflies, CpuTextReveal, CpuWaterMagic and the weather samples. About 30 older ones left the list or have a new name; projects that you made from them are not affected.

### Particles

- **Births are spread** along the way of a moving emitter, for a Rate, by default and also in your old effects. **Spread births when moving** switches it off. A burst stays together.
- **Particle ID** has one meaning: the number of the birth, from 1. In GPU kernels it was the place in the buffer; that pin is now called **Slot**. Read By ID and Exists By ID are no longer accepted in a kernel, where they did nothing.
- **GPU particles start where Spawn places them**: their first Update has a step of 0, as on the CPU. Fast sparks begin nearer to their source. A kernel that divides by Delta Time has to expect 0.
- **A GPU particle without a Lifetime** lives 2 seconds, as on the CPU, not 1.
- A particle whose Lifetime is a whole number of steps ends with its last step. Before, about half of them lived one step longer.
- Each Signal of a particle carries the values of its own particle. Before, all Signals of one step had the values of one particle.
- New: particles can stay until the effect ends; a topology can join points along the [edges of a surface](../topology.md#surface-edges); evenly spread spheres and domes; [Merge Distance](../point-sets.md#merge-distance) makes one point of points at the same place; each link of a net has a random number of its own.
- Events carry their velocity. Two Emit Events of one particle in one step are one point now; they were two.
- A Text or a Point File can have up to 65,536 points in an export. Before, about 4,400 stopped it.
- Ribbons with a material that reads the normal are shaded smoothly along their length.

### Groups and effects inside effects

- **An effect in an Effect node looks and ends as when it is played alone at that place.** Many effects that were refused can be placed now: with Fields, Topology, Attribute graphs, Constraint Solvers, or groups that hand on values. If you added a value by hand to make up for a wrong place, take it out.
- With **Exclude this effect** on, a Field now collects the tagged particles of effects that are placed in it. Use another tag, or **Match**, to leave them out.
- **A Spawnable Group may run 4,096 instances at once**, not 32. One Spawn too many is left out and counted, and one warning names the group and the setting.
- An effect can have a **Life Time** of its own, and Game I/O and Current Camera work inside groups.

### Fluids and Fields

- A fluid is a Field that you wire into other Fields; no tag is needed inside one effect. World Field gives Density and Temperature.
- GPU particles read a finer grid of the fluid, up to 64 × 64 × 64 cells.
- A lower opacity of a Fluid 3D fades the light of smoke and fire too.
- New [Line Velocity Field](../fields.md): a ribbon carries particles along as fast as it moves.
- Lingering wind fades also while no effect plays. A Field that is too large to linger says so.

### Look and materials

- A Procedural Material can draw an Engine Model, on every slot. A decal's material can show a Fluid 2D (Unreal and Unity).
- New material parameters `libera.params/WorldOffset` and `libera.params/WorldDirection` for sprites and models.
- [Post Process](../engine-integration.md#post-process-controller) runs in the engine's own post process: the effect gives values, and a Controller in the scene uses them. So your game decides where, in which order and how strong. HDRP is not supported.
- Metaballs keep colours above 1.
- A Normal Map that reads another Normal Map is right; the inner one was flat.

### Small differences in numbers

CPU, GPU and pictures now use the same formulas, so the last digits of many results can change. You may notice these:

- **Round** and the Scale of noises and tiles take a half away from 0 everywhere: 2.5 gives 3.
- **Mod**, and Divide followed by Floor, are right on the GPU where they could be off by one step. Grids and rows can change there.
- **Smoothstep** with Low above High gives a falling curve, and **Clamp** with Min above Max gives Max, on the CPU too. Both stopped the effect there.
- Sin, Cos, Pow and the like are **Fast** by default, about one millionth off. For the old values, choose Exact under **Settings > Project > Projects and Folders**.

### Unreal

- Effects play in Sequencer and from the notifies **Libera Effect** and **Libera Effect (Timed)**.
- All effects of a level share World Fields, points and budget; the switch **Use Shared Simulation** is gone.
- **On Error** of a failed start comes just before On Finished. A call that is refused only returns its result.
- **Set Package** no longer stops a playing effect. Restart plays the new package, and None stops.
- One-sided materials on a Procedural Model show the outside. Before, they showed the inside. Emitters on an Engine Mesh or Skeletal Mesh start at other random places than before.
- GPU particles draw materials with more than 31 steps.
- A project with Blueprints only can be packaged with the prebuilt plugin.
- The live preview no longer stops the game thread and connects again by itself. It is not part of a Shipping build. `ConnectToEditor` returns before the connection stands: look at `bIsConnected` and `Status`.
- C++: a component that is ticked twice in one frame advances once. `OnHostStarted`, `OnSharedFrameCompleted` and `EvaluateAtTime` are gone. Calls by name have a second form for `FLiberaName`, so `GET_FUNCTION_NAME_CHECKED` does not compile with them; write `FName(TEXT("SendSignal"))`.

### Unity

- The first play of GPU particles in a project waits seconds instead of minutes on Direct3D 12, and about half as long on Direct3D 11.
- Effects make less work for the garbage collector, and effects with ribbons start faster.
- LOD distances are metres, also in a project whose unit is not a metre.
- Decals and Render Texture slots follow a camera that a script renders.
- URP: LIBERA FX's exposure, lights, scene depth and fluids need no Renderer Feature of LIBERA FX, also in a built game. Post Process does.
- All effects share World Fields, points and budget; the switch for shared simulation is gone.
- The Timeline track needs the package `com.unity.timeline`.
- A material parameter works without a mapping when the shader has a property with exactly the same name. A mapping still comes first.
- The live preview connects again by itself, up to five times, and is in the Unity editor only.

### Godot

- The effect is one node, `LiberaFxEffect`. The signal `failed(code, message)` says why an effect could not play. A script on the node cannot have signals of its own named `failed` or `finished`.
- [View Place](../view-place.md): effects in the UI and in 2D games. Unity and Unreal get it later.
- The CPU parts of an effect play in the Compatibility renderer, and the import names the parts that cannot.
- Shaders of GPU particles are kept between starts of the game, so the next start waits less.
- An asset that you pick from a connected Godot project is recorded for it. If the project has an identity from an older version, choose **Keep shared identity** once in **Window → Content → Resource identity**.
- The live preview connects again by itself, up to five times, and its dock shows which attempt runs. It is not part of a release export.

### C interface and your own engine

Rebuild every program that links `liberafx_native`. [Custom engines](../custom-engine.md) shows today's way.

- **Folders:** the runtime is in `Core/Source` and `Core/include` (was `Runtime/`). `liberafx/LiberaFX.h` still includes everything; `LbInterop*.h` is gone. From the sources, start the editor with `dotnet run --project Editor/LiberaFx.csproj -c Release`.
- **Changed:** `libera_effect_world_advance` takes the world's delta as a fourth argument. `LiberaEffectFrame.reserved` is `flags`. `LiberaGameIoEvent` is 192 bytes, `LiberaInstanceOptions` 48 (24 still works), `LiberaSpawnableHostOptions` 64. `LIBERA_QUEUE_REJECTED` from an advance means that nothing was done and events wait to be read. A null name gives NodeNotFound for an effect that plays.
- **GPU Field sources:** call `libera_spawnable_host_set_field_source_scope` once, and take `libera_spawnable_host_field_origin` off the Draw Matrix of a Particle Field's gather pass.
- **Gone:** `InstanceSession`; the CPU topology journal and snapshots (`Topology.h`); the builders in `LbTopology.h`; `libera_gpu_verification_*`; `libera_render_target_slots_read` (convert the list with `LiberaFxConverter slots`); the single steps of a fluid (`libera_fluid2d_plan` and the like: use `libera_gpu_work_make`); `libera_spawnable_host_cpu_particle_pop_event`.
- **New:** `liberafx_live_preview`, a library that does the whole live preview, for development builds only; `GlobalGameIo.h`; calls that take a name as a number (`…_by_id`).
- **Shader kit:** several functions moved to `GpuShared/VmFormulas.generated.lsl` and `GpuShared/GradientNoise.lsl`, and the float2 and float3 forms of `LiberaGpuLength`, `LiberaGpuNormalize` and `LiberaGpuDot` are gone. A module that imports `WorldField.lsl` or `PixelNoise.lsl` imports `Random.lsl` before it.
- **Points that a game sends:** the attributes Normal, Velocity, Rotation and Radius are now converted from the engine's axes and units, like the position. If you convert them yourself, stop doing that, or use another name.
- **Scripts of the repository** are Python now, with options such as `--project-path`. `Tools/Invoke-LocalVerification.ps1` is `Tests/Verify-Packages.py` and `Tools/Select-Tests.py`; `Tools/Measure-VmBaseline.ps1`, `Tools/Invoke-WithEngineLock.ps1` and `review-preflight.ps1` have the same names with `.py`.

## Fixed

These faults were in earlier releases too:

- **Moving nodes into a group, or replacing an unknown node, deleted other graphs** of the effect without a message ([what to do](#lost-graphs)).
- **An effect stood still for good** when more instances of a group were spawned than allowed, when very many starts, ends or Signals were due in one frame, or when a Signal came from inside a group that was already over.
- **Stop and Finish** failed while a group that was over still had particles.
- **Effect Warmup** worked only in the editor's preview. It works in games now, for CPU particles; at most 1,200 steps. The Warmup of a Spawnable Group never did anything, so a value above 0 is refused.
- **Lingering wind** did not blow in some places when several winds lingered more than about 60 m apart.
- **A tag on a Point Set moved the whole effect** to its owner, and ribbons of a topology in a Spawnable Group were drawn beside their particles.
- **A burst that takes its count from a Point Set** was empty in a Spawnable Group.
- **Nested groups** in which only the inner one reads the owner could not be exported ("Sequence contains more than one matching element").
- **An effect that starts particles after a Delay** never ended by itself.
- **Paused effects:** a burst that is triggered while an effect is paused is now born when time moves again, for GPU particles as it always was for CPU particles. Several bursts of one pause are born together. Unity: particles born from GPU events are no longer lost when the effect is paused right after the event.
- **A picked material with parameters** stopped the preview and the export in Unreal and Unity.
- **Keep shared identity** in **Window → Content → Resource identity** could not be pressed for a cloned project, so the assets you picked were not recorded for it.
- **Copied Procedural Materials**, and those inside a placed effect, lost their particle values.
- **GPU ribbons** showed single dark or bright pixels between two pieces. A CPU ribbon that faces the camera stopped the effect when there was no camera.
- **Fluid 3D:** white patches on the walls where the box cuts the water.
- **Unreal and Godot:** rain or snow around the camera was missing for the second player in split screen.
- **Unreal and Unity:** reading a place by name added the origin of the effect twice. Take out a correction that your script makes for it.
- **Unity:** an asset picked from the project was not recorded for it and did not show in the preview. A picked prefab or imported model now stands for its first mesh.
- **Unreal:** the picture of the live preview stood still while the LIBERA FX editor was in front, with Unreal's default setting **Use Less CPU when in Background**. It moves now, and you can leave the setting on.
- **Unreal:** a Procedural Material on a GPU Sprite did not get your own particle attributes.
- **Godot:** two or more CPU sprite effects of one kind that draw into one render target slot appeared in the scene instead. A ribbon near a lamp made Godot draw the lamp's shadow map again in every frame. A script with `_ready` or `_process` on the effect's node stopped the effect.

## Upgrade together {#upgrade-together}

- Replace the editor, the converter and the plugins of your engines **together**, and follow [Before you update](#before-you-update).
- **From a version older than 2026.12.579:** first follow the [steps of 2026.12.579](2026.12.579.md#upgrade-together), then those of this page. The two conversion scripts are on the release page of 2026.12.579.

Supported engines: Unreal Engine 5.8 and 5.9, Unity 6.3 LTS and 7.0, Godot 4.8.

Downloads: editor and converter for Windows x64 (`.zip` / `.msi`), Linux x64 and macOS arm64 (unsigned and not notarized); `LiberaForUnreal-VERSION-UE5.8-win64.zip` and `LiberaForUnreal-VERSION-UE5.9-win64.zip` (prebuilt Win64 plugins), `LiberaForUnreal-VERSION.zip` (source plugin), `LiberaForUnity-VERSION.zip`, `LiberaForGodot-VERSION.zip`, `LiberaSDK-source-VERSION.zip`.

## Known problems

- **Unity:** a picked model does not bring its material. Assign the material as well, or the effect does not show ("No Unity Material binding exists for render material slot 0").
- **Unity:** a material parameter whose name differs from the shader property still needs a mapping, or the effect does not play ([#613](https://github.com/Libera-Works/LiberaFX/issues/613)).
- **Unity:** bright additive colours look white or grey when HDR is off in the URP asset or on the camera.
- **Unity:** the first effect can stop a built game for several seconds when the game runs for the first time on a PC ([#579](https://github.com/Libera-Works/LiberaFX/issues/579)).
- **Unreal:** when you open the Content list for the first time, Unreal can stand still for minutes while it compiles shaders for the thumbnails.
- **Opaque and Masked** materials do not cast shadows yet.
- **Lights** have no shadows and go through walls. Some renderers draw engine lights instead of fake ones; see [Limits of the engine](../light-renderer.md#limits-of-the-engine).
- **Vertex Animation** is not tested yet with Unreal's Forward and Mobile renderers.
- **A Derived Field** reads at most 4,096 points of a ribbon or topology.
- **A metaball** smaller than its Voxel Size may not be drawn.
- **Godot, Mobile and Compatibility:** one mesh shows at most 8 decals. Split a large floor.
- **Godot on Direct3D 12:** the first GPU particle effect stops the game for a moment unless you called `prewarm()` while loading. With about 1,000 GPU effects at once, some may not be drawn ([#617](https://github.com/Libera-Works/LiberaFX/issues/617)).
- **Split screen:** a second view of draws that depend on the camera costs extra time in every engine.
- [Engine differences](../engine-differences.md) lists what works differently in one engine.

## Verified for this release

- [Packaging run RUN](https://github.com/Libera-Works/LiberaFX/actions/runs/RUN) passed every job for source revision `FULL_SHA`.
- The downloads were inspected: version and source revision, editor and converter entry points, licenses and third-party notices, native libraries, the SDK's source hashes, and that no file names the user or the folders of the release machine. The Unreal 5.8 and 5.9 binary plugins were built from the same revision on the release machine.
- The packaged Windows editor starts, and the packaged converter converts the bundled samples. The two samples that read a shared Point Set need its name registered in a project first. Finished games were built with the packaged plugins and played: Unreal Engine 5.9 (Blueprint and C++), Unity 6.3 (built-in and URP, Mono and IL2CPP, Direct3D 11 and 12) and Godot 4.8 (Forward+, Mobile and Compatibility). The Unity and Godot games used build 2026.12.611, whose plugins differ from this release only in the version and source revision.
- Engine tests on the release machine (Windows 11), none failed and none skipped: Unreal Engine 5.9 and 5.8, 252 each; Unity 6000.3.30f1, 183, and 7000.0.0a16, 184; Godot 4.8, 395 checks; and all editor, converter and native tests. They ran on the last commits before this one; what changed after them was tested again with the tests that cover it. The tests of Unreal 5.8 ran in three parts, because the engine's own Water plugin can crash 5.8 when a test removes its world.
- Rendering on macOS and Linux was not checked.

## Downloads

- [GitHub Release vVERSION](https://github.com/Libera-Works/LiberaFX/releases/tag/vVERSION)
- [All release notes](../release-notes.md)

Source: [SHORT_SHA](https://github.com/Libera-Works/LiberaFX/commit/FULL_SHA) · [Packaging run](https://github.com/Libera-Works/LiberaFX/actions/runs/RUN)
