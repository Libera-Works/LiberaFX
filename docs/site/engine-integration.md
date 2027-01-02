---
title: SDK and runtime reference
---

[Documentation home](index.md) · [Getting started](getting-started.md)

<span id="engine-integration"></span>

# SDK and runtime reference

> **Audience:** Engine Programmers & SDK Integrators — native ABI, coordinate conversions, shader/material helpers, and runtime limits.

For the full development process, use the
[Unity / Unreal / Godot production workflow](production-workflow.md):
installation, desktop launch, engine resources, live preview, imported assets
and offline gameplay. See [Batch conversion](batch-conversion.md) for automation.

See [engine and file terms](glossary.md#engine) for SDK, runtime, editable projects, and compiled effects.

### Supported platforms {#platforms}

Effects run on desktop computers today. Phones and the web are not supported yet.

| Engine | Desktop today | Android | iOS | Web |
| --- | --- | --- | --- | --- |
| Unreal Engine | Windows x64 (prebuilt Win64 plugin or source plugin; macOS and Linux rendering is not verified) | Not yet | Not yet | Not yet |
| Unity | Windows x64, macOS arm64 and Linux x64 (native libraries in the package; macOS and Linux rendering is not verified) | Not yet | Not yet | Not yet |
| Godot | Windows x64, macOS arm64 and Linux x64 (GDExtension libraries in the package; macOS and Linux rendering is not verified) | Not yet | Not yet | Not yet |

For Unreal, whose Core is compiled with the game and whose `.uplugin` lists no platform filter, nobody has tried it on a phone.

Download the matching SDK from the latest [Preview release](https://github.com/Libera-Works/LiberaFX/releases).
Use the editor, converter and SDK from the same release. Production playback and Live Preview use the compiled `.lfxp` package format. Preserve the editable `.lfxproj` and re-export it with the matching converter when updating an effect; renaming a file does not convert its contents. Unity import validation also requires the matching native plugin.

**From the editor:** close the project in its engine, choose **File → Install into an Engine Project…** and the folder of your project, then press **Download**.
The editor gets the plugin of its own version and lists the files that it will write. **Install** or **Update** writes them. A file that you changed is marked, and is replaced only
when you agree; the old one stays in a backup folder in the project. At the end the window says what to do in the engine. Without internet, download the file from the table below
on another computer and choose **Use a downloaded file…**. An editor that you built from source uses its own sources: Unreal gets a link to them, Unity and Godot a copy.

**By hand:** close the engine before installing. Extract the archive and copy only the
top-level install folder shown below. Each folder includes `VERSION.json`.

| SDK download | Install folder in your project | Included runtime |
| --- | --- | --- |
| `LiberaForUnity-<version>.zip` | `Packages/works.libera.liberafx` | Native plugin for Windows x64, Linux x64 and macOS arm64 |
| `LiberaForUnreal-<version>-UE5.8-win64.zip` | `Plugins/LiberaRuntimeForUnreal` | Prebuilt plugin for Unreal Engine 5.8, Win64 |
| `LiberaForUnreal-<version>-UE5.9-win64.zip` | `Plugins/LiberaRuntimeForUnreal` | Prebuilt plugin for Unreal Engine 5.9, Win64 |
| `LiberaForUnreal-<version>.zip` | `Plugins/LiberaRuntimeForUnreal` | Source plugin, including the portable Core; build it with your project |
| `LiberaForGodot-<version>.zip` | `addons/liberafx` | Godot 4.8 GDExtension for Windows x64, Linux x64 and macOS arm64, plus the LIBERA FX editor plugin |

Back up any existing installation before updating. For Unity, keep existing
`.meta` files for unchanged assets and remove duplicate package or native
plugin registrations. For Godot, preserve any generated `.gdextension.uid`, then
enable **LIBERA FX** under **Project → Project Settings → Plugins** so that
`.lfxp` files are imported and the **LIBERA FX** live preview panel appears.
For Unreal, replace the installed folder rather than merging old and new files;
do not delete through a development junction.

### Verification boundaries

| Engine | Release build | Checked before release |
| --- | --- | --- |
| Unreal Engine | UE 5.8 and UE 5.9 (prebuilt Win64 plugin per version, or the source plugin) | UE 5.9 and UE 5.8 on Windows with D3D12 |
| Unity | Unity 6.3 LTS and Unity 7.0 (package minimum 6000.0) | Unity 6.3 and Unity 7.0 on Windows |
| Godot | Godot 4.8 | Godot 4.8 on Windows with Forward+ and Mobile |

macOS and Linux rendering, packaged games, other
graphics backends and console SDKs are not verified. LIBERA FX supports the two
latest Unreal Engine versions, currently UE 5.8 and UE 5.9. The source plugin may
still keep code paths for older versions such as UE 5.7, but they are not built
or tested, and there is no guarantee that they compile. GPU particles and fluids need a GPU rendering backend: in Godot's
Compatibility renderer and [without graphics](#no-graphics) they do not run, and the rest of the effect plays. See the
[release notes](release-notes.md) for each release's exact checks; engine
compilation or import tests alone are not visual acceptance.

### Support and verification

- **Not supported: Unity's High Definition Render Pipeline (HDRP).** Use the Universal Render Pipeline (URP), which is Unity's own choice for
  new projects, or in Unity 6.3 the built-in pipeline. In an HDRP project nothing of an effect is drawn, and the Console says so once. The
  effect still plays and sends its Signals.
- **Supported:** Unreal Engine 5.8 and 5.9 (the latest two), Unity 6.3 LTS and
  7.0, Godot 4.8 and later.
- **Tested by the maintainers on real GPUs:** during development, UE 5.9 with
  D3D12, Unity 6.3, and Godot 4.8 with Forward+ and Mobile. Before each release,
  the same tests also run on UE 5.8 and Unity 7.0, so every supported
  version is checked. All on Windows x64.
- **Verified by CI:** builds and CPU/runtime tests. CI has no GPU, so it does not
  check rendering.
- **Not yet verified:** exported players on macOS and Linux, and console SDKs.
- **Not supported yet:** Android, iOS and Web.

### Engine differences

Every feature works the same in Unreal Engine, Unity and Godot except the few
listed in [Engine differences](engine-differences.md).

### Known engine bugs {#known-engine-bugs}

These are bugs in the engines themselves, not in LIBERA FX. Each link gives the workaround.

- **Godot 4.7 and 4.8:** on a project with no `.godot` folder yet, the first
  `godot --headless --import` (or `--editor --quit`) ends with an access violation
  while quitting. The import itself finished. Seen on 4.7.2 and 4.8; an older
  Godot is not a way around it. See
  [Godot exits with an access violation on the first command-line import](troubleshooting.md#godot-first-import).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Coordinates and units

![SDK and runtime architecture: shared C++ Core and Shader SDK feeding Unreal, Unity, and Godot adapters](images/diagrams/engine-architecture-layers.png)

Author spatial values in **metres, X right, Y up, Z forward**. The runtime's coordinate basis converts spatial data at the host boundary; you should not rotate every effect graph to fit each engine.

| Host default | Canonical X / Y / Z map to | Units per metre |
| --- | --- | --- |
| Unity | +X / +Y / +Z | 1 |
| Unreal | +Y / +Z / +X | 100 |
| Godot | +X / +Y / −Z | 1 |

The SDK converts values according to their spatial role: position, vector, direction, normal, angular vector or transform. A colour or arbitrary numeric vector is not automatically a spatial value. Custom hosts must configure their signed axis mapping and units at the runtime boundary, including external spatial inputs. Do not apply the same conversion twice.

There is no editor-side Y-up/Z-up selector in this workflow. Keep authored graphs in the canonical Y-up basis. For a custom host such as a Z-up game, configure the SDK basis for that host rather than changing the meaning of the graph's axes.

The table's values live in each engine's definition (`coordinates` in `Assets/Engines/<engine>.json`); the editor reads them there, and `--engine-resources` fails when an adapter's default differs. A game with its own space sets the basis where the effect plays ([Units](engine-differences.md#units)); a new engine declares its space in its definition ([Integrate into your own engine](custom-engine.md#engine-definition)).

<span id="rendering"></span>


## Drawing

### Unity Sprite ordering limitation

Layered Sprite compositions also use direct submissions, with **no
MeshRenderer fallback**. `LiberaFxRenderOrdering` retains render queue,
authored `drawOrder`, camera depth and stable registration identity in an
independent pre-batch sorting stage. Transparent and explicitly ordered entries
are not instanced together.

This defines submission order, **not guaranteed global transparent ordering**.
The tested Built-in/URP Graphics paths may re-sort by depth and do not reproduce
the old `Renderer.sortingOrder` behavior or interleave reliably with external
Renderers. Renderer removal is intentional; a future sorting/submission backend
can consume the retained metadata without changing graph files. That backend
is not implemented yet.

### Local verification and cost counters

Rendered-pixel checks in all three engines cover ordinary batching, CPU
sprites, ribbons, layered sprite compositions, owner movement and visibility,
Stop and cleanup. These checks do not certify every transparent scene,
engine version, graphics backend or shipped player; consult the adapter's
`USAGE.txt` for the recorded cases. A NullRHI or headless run alone does not
establish rendered pixels.

Adapter statistics describe logical draws/particles, batches, native instances
and submitted/staged data; see each adapter's `USAGE.txt` for exact fields.
Allocated upload capacity can exceed the live particle count: three live
particles in a four-record MultiMesh buffer still submit four records.
Staged bytes are not a measurement of completed GPU transfers or frame time.

### Draws the engine did not draw {#unseen-draws}

Libera skips the per-frame render data of renderer cards the engine did not draw for 2 frames and keeps simulating
them ([Scalability](scalability.md#unseen-draws) explains the rules). How each engine decides that a card was drawn,
the switch, and where to read each card's state:

| Engine | Drawn means | Switch | Per-card state and counts |
|---|---|---|---|
| Unreal | A view drew one of the card's primitives in the previous frame (the renderer's last render time, after frustum and occlusion culling). A paused world never skips. | `bSkipUnseenDraws` on the Libera Effect component | `Visibility`, `BuiltFrames`, `SkippedFrames` in `GetNativePrimitiveSortInfo` |
| Unity | A camera's frustum held the card's culling box (the box its draws give Unity) in the previous frame. A camera that sees a skipped GPU card still evaluates it for itself. | **Skip Unseen Draws** on `LiberaFxEffect` (`SkipUnseenDraws`) | `InspectDrawVisibility()` and `GetDrawVisibility` on `LiberaFxEffect` (CPU and GPU cards) |
| Godot | The card's culling box is inside the frustum of the current camera of the player's viewport, or of any other drawing viewport that shows the same world (split screen). | `skip_unseen_draws` on the effect player | `get_draw_visibility()` (kind, node id, state, built, skipped); `draw_builds`, `draw_skips`, `draws_skipping` and `gpu_draw_*` in `get_render_stats()` |

The state is `drawn`, `unseen` (built during the grace frames), `skipped (not visible)` or `off (quality/LOD)` (off at the current quality tier or in every camera's LOD band, [Quality and LOD](quality-lod.md); skipped whatever the switch says). Ribbons are listed too (kind `ribbon` in Unreal, `cpuRibbon` / `gpuRibbon` in Unity and Godot). A CPU ribbon that is skipped or off builds no strip; its Trail history and its topology keep running. The visibility skip does not apply to GPU ribbons, but while no camera draws them they are `off (quality/LOD)`. The editor's **Mute** and
**Solo** remove a card at compile time; this switch is the runtime side and only decides whether a card's data is
built each frame.

One CPU Particle or Direct Draw can hold several renderers. The visibility lists have one entry for each of them, named by the **renderer's card**.
The calls that ask for one draw by the id of the CPU Particle or Direct Draw, `TryGetRenderMatrix` in Unity and `DrawId` of `FLiberaNativeDrawInfo` in
Unreal, still use the **system's** id: when it has several renderers, the first one answers.

### A server without graphics {#no-graphics}

A game server often runs without a picture: Unity with `-nographics`, Godot with `--headless`, Unreal Engine as a dedicated
server or with `-nullrhi`. An effect plays there too.
It draws nothing, but it goes on step by step, sends its Signals and ends as it does in the game.

* **Nothing is prepared to be drawn.** No material, texture or mesh is looked up for drawing, so a server build may leave
  them out. The game gets no error for them there; a game that draws still does.
* **GPU particles and fluids do not run.** The rest of the effect goes on, and the effect waits for them by their time, so it
  ends at the same step as in the game.
* **Values from the GPU stay empty.** CPU particles then read "nothing" from a World Field made of GPU particles or a Fluid 3D,
  from a Fluid Field, from a Particle Field of GPU particles, from a Point Set of GPU particles and from the Scene Depth. A
  Signal or an Output Property that depends on one of them sends 0 or "no hit". The log warns once for each effect: it names
  these values and the outputs of the effect.
* **Checked so far:** the editors with these options. Dedicated server builds are not verified yet in any engine.

For a hit that decides the game, use what the server computes too: CPU particles with colliders, and Fields that do not come
from a fluid or from GPU particles.

## Play a first effect

Start with an effect that uses no mesh, material or texture of your engine, such as
the sample **CpuFountain** or **GpuFireworks**. It plays without any binding, so you
can check loading first. Save your `.lfxproj`, then compile it using the bundled `LiberaFxConverter`
from the `Converter` directory. For example, on Windows:

```powershell
.\LiberaFxConverter.exe convert C:\Effects\input.lfxproj C:\Effects\effect.lfxp
```

The editor's **Export VFX...** command creates the same `.lfxp` package. Give the graph
an observable output, such as a named Output Signal, so that a successful load
can be distinguished from an effect that never runs.

### Unity

Put the `.lfxp` under `Assets/`; the importer creates a `LiberaFxEffectAsset`
and resolves the Unity assets the package names by `Assets/` or `Packages/`
path or by GUID. Its import settings have **Resource Overrides** and
**Material Overrides** for other keys. Add a `LiberaFxEffect` and
assign the asset to **Package**. Assign a binding asset
(**Assets → Create → LiberaFx → Unity Bindings**) to **Engine Bindings** when
the package needs keys the importer cannot resolve. GPU particles need no
binding. Enable **Play On Enable** and enter Play
Mode, or call `Play()` explicitly. Inspect `LastError` on failure and use
`SignalReceived` and `PropertyChanged` to observe authored outputs.

`LiberaFxEffect` is the one component a game uses:

| Call | What it does |
| --- | --- |
| `Play()` | Starts from 0. Goes on when the effect is paused, and leaves an effect alone that already plays. |
| `Restart()` | Starts again from 0, also while it plays. |
| `Pause()`, `Resume()` | Hold and continue the effect's time. |
| `Finish()`, `Finish(seconds)`, `Stop()` | End it; see [Finish and Stop](signals-and-lifecycle.md#finish). |
| `Stop("Hit")` | Sends the Signal and lets the graph end the effect; see [Ending an effect with a Signal](signals-and-lifecycle.md#end-with-a-signal). |

`State` is `Idle`, `Loading` (a soft library is not bound yet: `LastError` names
it, and the effect starts once it is bound), `Playing`, `Ending`, `Finished` or
`Failed` (`LastError` says why; the `Error` event reports it). An effect that reads
a Skeletal Mesh is `Loading` until its first frame. When the asset
of a **Soft Libraries** entry is missing, the effect plays without the points of
that library, and the Console names it once. If the asset is in an AssetBundle,
load the bundle before `Play`.

Set the project's colour space to Linear (**Project Settings → Player → Other
Settings → Color Space**). LIBERA FX works in linear colour, and its colours
match the other engines only in a Linear project; in a Gamma project Unity
converts and blends in gamma, so colours differ (see
[Engine differences](engine-differences.md#notes)).

The first time a project uses a GPU shader of LIBERA FX in the editor, Unity
compiles every kernel of that shader. In a new project this takes about a minute for the first effect and
several minutes for the first GPU particles, and the editor does not answer meanwhile: let it finish. Unity keeps the result in the project's
`Library` folder, so later plays and the first player build use it again and do
not wait for the same kernels. Deleting `Library` makes the next use compile
them once more.

### Unreal Engine

With the source plugin, build the project's Editor target after copying it. Import the compiled
`.lfxp` package in the Content Browser as a `ULiberaSpawnableAsset`. Drag the
asset into the level to place a **Libera Effect** actor (`ALiberaEffectActor`)
that plays it, or add the **Libera Effect** component (`ULiberaEffectComponent`)
to an actor and assign the asset to **Package**. The component
plays the package automatically by default; inspect `LastError` if playback
fails and use `OnSignal` and `OnPropertyChanged` to observe authored outputs.
Lengths are in metres in the effect; the component converts them to Unreal units and axes
([Units](engine-differences.md#units)).

**Playing and stopping.** `Play` starts the effect at 0, goes on when it is paused, and does nothing when it plays
already; `Restart` always starts again. `SetPaused` stops the time and keeps the picture
(a pause of the whole engine: [births after it](cpu-particles.md#births-after-an-engine-pause)). `Finish` lets the effect
end and `Stop` removes it at once ([Finish and Stop](signals-and-lifecycle.md#finish)); `Stop` with the name of an
Input Signal sends that Signal and leaves the end to the effect. `GetState` tells what the effect does:

| State | Meaning |
| --- | --- |
| Idle | Not started, or stopped. |
| Loading | `Play` was called and a soft library is not bound or not loaded yet, or the effect reads a Skeletal Mesh and waits for its first frame. The effect starts by itself; `LastError` says which library it waits for. When a bound library cannot be loaded, the effect plays without its points, and the log names the library once. |
| Playing | It runs, paused or not (`IsPaused`). |
| Ending | It has been told to finish and still has something alive. |
| Finished | It ended by itself or after `Finish`. |
| Failed | It could not start or broke off. `LastError` and `OnError` say why. |

What an effect answers to `SendSignal` or `Finish` arrives in `OnSignal` with the next frame, not inside the call. `OnFinished` tells that a play is over ([Know when it is over](control-from-the-game.md#over)).

### Godot

With the **LIBERA FX** plugin enabled, a `.lfxp` under `res://` imports as a
`LiberaFxPackage` resource, and the `res://` resources it names are resolved
at import. Add a `LiberaFxEffect` node, assign the package to **Package** and
leave **Autoplay** on; its **Mesh Bindings**, **Texture Bindings** and
**Material Bindings** map other keys to Godot resources. From a script the same
node has `play()`, `restart()`, `finish()` (the soft end: what is alive ends by
itself), `stop()` (nothing is left) and `paused`. `play()` returns `0` when the
package loaded and ran its [start step](time-and-determinism.md#start-step), so
a burst at time 0 is already born, as in Unreal and Unity.

- `get_state()` says what the effect does: `STATE_IDLE`, `STATE_LOADING`,
  `STATE_PLAYING`, `STATE_ENDING`, `STATE_FINISHED` or `STATE_FAILED`. After
  `STATE_FAILED`, `get_gpu_error()` says why.
- While a soft Point Set library of the package is not bound yet, the state is
  `STATE_LOADING`, and the effect starts once it is bound.
- Hiding the node or one of its parents hides the effect; the simulation goes on.
- The effect goes on when the node gets another parent within one frame, with
  `reparent()` or with `remove_child()` and `add_child()`; the graph can react to
  it with [Owner Discontinuity](game-io.md#owner-discontinuity-cuts-switches-teleports).
  When the node is not in the tree again at the end of that frame, the effect stops.
- `signal_received` and `property_changed` carry what the effect sends
  ([Game I/O](game-io.md)). The editor's help (F1) lists the whole class.

#### First GPU play {#godot-first-gpu-play}

The first effect that needs a compute shader waits until the graphics driver has it. On Direct3D 12, Godot first
translates each one for the driver, and that is most of the wait; on Vulkan it is a small part.

- Call `prewarm()` for your GPU effects while the game loads. The wait for these
  compute shaders then falls into the loading screen. Shaders that draw are not part of it.
- The plugin keeps the translated shaders in `user://libera_fx/compute_shaders`, so the next start of the game does not
  translate them again. The first start on a player's PC still does, and so does the first one after an update of
  Godot, of the plugin's shaders or of the graphics driver.
- Files that no start used for 30 days are deleted. If the folder cannot be written, the shaders are made at each
  start, without an error.
- The project setting `libera_fx/runtime/keep_compute_shaders` (on by default) turns the files off.

### The effect's textures as assets {#texture-assets}

An import also makes the effect's **Procedural Textures** as ordinary textures beside the effect and links them: `Fire.lfxp` with a texture node
named *Flame* gives `Fire_Flame` (an `.exr` file in Unity and Godot, a texture asset in Unreal). Rename them, move them to another folder, or
edit them. An effect that is already in your project gets them at its next import. Unity imports every `.lfxp` again when you update the plugin.

| What you do | What the next import does |
| --- | --- |
| Export the effect again with a changed texture | writes the new picture into the same texture. Your settings of the texture stay |
| Edit the texture | keeps your picture and uses it. For the effect's new picture, delete the texture and choose **Make Again** |
| Move or rename the texture in the engine | finds it; nothing is made twice |
| Rename the node in LIBERA FX | keeps the texture and its name |
| Delete the texture | does not make it again. The effect plays with the picture inside it, and the import warns until you choose **Make Again** or **Forget** |
| Set your own texture as the replacement | always uses yours |

| | Unity | Unreal | Godot |
| --- | --- | --- | --- |
| Commit together with the effect | the `.meta` of the `.lfxp` | the effect asset | `Fire.lfxp.assets.tres` |
| Setting for the project | **Project Settings → LIBERA FX Import** | **Project Settings → Plugins → LIBERA FX Import** | **Project Settings → Libera Fx → Import → Keep Textures And Materials Inside** |
| Choice for one effect | import settings of the `.lfxp`: **Textures And Materials** | details of the effect asset: **Textures And Materials** | Import dock: **Place** |
| Replacement | import settings: **Texture Assets → Replacement** | details: **Texture Assets → Replacement** | Import dock: **Replace …** |
| Make Again, Forget | buttons in the import settings | buttons in the details | Import dock: **Missing Files** = *Make again* or *Leave out* |

**Godot asks "The file that manages Fire.lfxp is broken. Make it again?"** when it cannot read the `.assets.tres` file, most often
after a merge conflict. If version control still has a good one, choose **Later**, bring it back and import the effect again.
Else choose **Make it again**: LIBERA FX looks in the project for the libraries and textures of the effect, also those that you
moved, and goes on using them. It deletes nothing, and keeps the textures that you edited. If two files could be the right one, it
names both and changes nothing: delete the one you do not need, and import the effect again.

The project's setting keeps new textures inside the effect; what was made stays linked. The choice for one effect decides for all its textures.

For now this makes textures only. Procedural Materials stay inside the effect, although the settings already name them.

These textures always stay inside the effect:

- A texture that changes with time, or that has a wired value.
- The textures of an effect whose project was never saved. Save the project and export again.
- New textures of an effect that is imported without a window, for example on a build machine.
- Unity: new textures of an effect whose `.meta` is locked by version control. Check it out and import the effect again.

### Place the effect at its owner

Every engine writes the effect's **Owner Matrix** before each update: Unreal
from the Libera Effect component itself when it is the actor's root or is
attached to a component, socket or bone (otherwise, for one created at runtime
and never attached, from the actor's root component), Unity from the component's Transform,
and Godot from the nearest `Node3D` ancestor of the player. Nothing else is
placed at the owner: an unconnected Emitter or Draw Matrix is the world
origin, so wire Owner Matrix in the graph to follow the owner (see
[Place the effect in the world](authoring.md#world-placement)). `SetOwnerMatrix`
(Unity, Unreal) and `set_owner_matrix` (Godot) override the value.

To follow a bone or socket of a character, make the bone the owner. In Unreal
the Libera Effect is a scene component, like the engine's own effect
components: attach it to the skeletal mesh with the socket or bone name (drag
it onto the mesh in the Blueprint's component list and set Parent Socket,
Setup Attachment in C++, or **Spawn Libera Effect Attached** at runtime, which
also takes a relative location and rotation). Attaching the whole actor that
holds it (Attach Actor To Component) works too. In Unity, make the effect's
GameObject a child of the bone Transform; in Godot, put the player under a
`BoneAttachment3D`. With Owner
Matrix wired to the Draw Matrix the effect follows the bone, its rotation and
the character's scale every frame; wired to the Emitter Matrix, new particles
start at the bone and keep their own path afterwards. Each engine checks this
with a moving, turning, scaled character (`Libera.Runtime.EngineContent.SocketAttach`
and `SocketAttachDirect`,
`LiberaEngineContentAttachVerification`, `engine_content_attach_smoke`).

In Unreal the user-facing Libera Effect became the scene component (#209), not
a second "attached" variant beside it: one component to learn, placed the way
the engine's own effect components are. The internal spawnable component that
does the work stays an actor component and takes its owner from the Libera
Effect that plays it. A Libera Effect created at runtime and never attached
still uses the actor's root, so existing levels and Blueprints keep working.

The first Owner Matrix also fixes the effect's origin: inside the effect every
position is relative to where the owner was when the effect started, and the
engine adds that origin back in double precision when it draws. An effect far
from the world origin gives the same result as at the origin. To choose the
origin yourself, call `SetEffectOrigin` (Unreal, Unity) or `set_effect_origin`
(Godot) before the effect plays. See [Large worlds and long play](large-worlds.md).

### Fields, physics and engine meshes

- **World Fields in the game:** the **Libera Field Source** and **Libera Field
  Receiver** components (in Unity `LiberaFxFieldSource` and `LiberaFxFieldReceiver`) and nodes (Godot) put game shapes into
  World Fields and read Fields back, and Fields can push engine rigid bodies (`Rigidbody` / `RigidBody3D`).
  See [Fields from the game](fields.md#fields-from-the-game).
- **Actor Field:** a Field Source can put one shape per bone (Unreal `Bones`: bones or sockets of its attach parent; Unity `bones`: Transforms;
  Godot `bones` + `skeleton`), scale the readers' push (`Strength`), send four values effects read as **Channels** (`Channels` / `channels`),
  hide itself from listed effects (`IgnoredEffects` / `ignoredEffects` / `ignored_effects`; an Unreal Blueprint calls `SetEffectIgnored`) and switch off (`bEnabled`, the Unity component's
  enabled box, Godot `enabled`). The up axis of the transform is the axis Push Around turns around.
  See [Actor Field](fields.md#actor-field-characters-that-push-effects).
- **Scene depth:** Unity passes depth with `LiberaFxSceneDepth.Capture(camera)`, Godot uses `LiberaSceneDepthEffect` on the current camera's Compositor (Forward+ and Mobile), and Unreal captures depth after the base pass in deferred rendering. When a CPU particle uses **Collide Scene Depth**, each engine also reads back a small copy (at most 256 texels a side, one or two frames late) and hands it to the shared effect world before it advances. A custom engine passes its own image with `libera_effect_world_set_scene_depth` (linear depth in host units along the view, row 0 at the top, 0 = nothing drawn, at most 1024 a side; the camera as a row-major matrix with the columns Right, Up, Forward and Position; `p00` and `p11` are the projection's [0][0] and [1][1], both negated for an orthographic camera); `libera_spawnable_host_uses_scene_depth` says whether any effect needs it.
- **Engine meshes, splines, and point arrays as Point Sets:**
  - **Engine Mesh** / **Skeletal Mesh** Point Sets are supplied by the engine when the effect plays. Built games without CPU mesh access bake the mesh in the editor (Unreal **Bake Point Set Meshes** on the component; Unity stores it on the binding asset).
  - **Point Texture** engine textures are bound like meshes (Godot: `set_texture_binding`) and sent once as RGBA8 when the effect plays. Unreal keeps a copy on the component (**Point Set Texture Bakes**, filled in the editor and by **Bake Point Set Meshes**); Unity reads readable textures and bakes others onto the binding asset in the editor.
  - **Splines:** Unity uses `com.unity.splines`; Godot uses `Path3D` bound via `set_point_set_splines(slot, [path, …])`.
  - **Dynamic points:** call `SetPointSetPoints(Slot, Positions, Colors)` in Unreal/Unity, or `set_point_set_points(slot, positions, colors)` in Godot.
  - <a id="bone-slots"></a>**Bones and sockets** ([what the list means](point-sets.md#bones-and-sockets)): an effect can bring its own list. Another list for the slot goes on the placed effect, or comes from code, also while it plays. The points have the pose of the same frame.
    - **Unreal:** **Bone Slots** on the component, or `SetBoneSlot(Slot, Bones, Skeleton)`. Names are bones and sockets. Without a Skeleton it is the skeletal mesh that the effect is attached to, else the only one of the actor. The effect ticks after that mesh.
    - **Unity:** **Bone Slots** on `LiberaFxEffect`, or `SetBoneSlot(slot, bones, skeleton)`. Names are the Transforms of the character. `skeleton` is a Skinned Mesh Renderer or the Transform above the bones. Without it, it is the character that the effect is placed on. With *Optimize Game Objects* only the exposed Transforms are found.
    - **Godot:** `bone_slots`, for example `{"Bones": "hand_l, hand_r"}`, or `set_bone_slot(slot, bones, skeleton)`. Names are the bones of the `Skeleton3D` and the `Node3D` nodes below it; when both have one name, it is the bone. Without a skeleton it is the one above the effect, else the only one below its parent.
    - When there are several skeletons and none is named, the slot is empty and a warning lists them.
    - A custom engine calls `libera_spawnable_host_set_point_set_bones` when the list or the skeleton changes, and `libera_spawnable_host_set_point_set_bone_pose` before each step. `libera_spawnable_host_point_set_bone_slots` lists the slots with the lists that the effect brings. When `libera_spawnable_host_point_set_bone_turns` gives 1, an effect reads how far the bones have turned: then the pose also needs the matrices of the bones now and in the rest pose. The velocity of the points needs nothing from the engine but the owner's transform, which the frame inputs carry.
- **Named cameras & Godot Direct Draw bindings:** supply named camera matrices via `SetCameraView` (Unreal, Unity) or `set_camera_view` (Godot). A mapped camera also draws that [render view](render-graph.md#render-view). In Godot, Direct Draw meshes and textures are bound with `set_mesh_binding` / `set_texture_binding` (see the Godot `USAGE.txt`).

<a id="shared-point-sources"></a>

### Shared Point Sets and package dependencies

- **Publish points under a shared name** ([Shared names](point-sets.md#shared-points)): put a **Libera Point Source** on the object that owns the points.
  - **Unreal** `ULiberaPointSourceComponent`: `SharedName`, `Sockets` (of its attach parent), `LocalPoints`, `bIncludeChildComponents`, `WorldPoints`, `Attributes`. Blueprint functions: `SetWorldPoints`, `SetPointAttribute`, `Publish`, `Unpublish`, `GetPublishedPoints`, and the static `GetSharedPointStats` and `GetUnpublishedSharedPointNames`.
  - **Unity** `LiberaFxPointSource`: `sharedName`, `points` (Transforms), `localPoints`, `includeChildren`, `attributes`. Methods: `SetWorldPoints`, `SetPointAttribute`, `Publish`, `Unpublish`, `GetPublishedPoints`, and the static `GetSharedPointStats` and `GetUnpublishedSharedPointNames`.
  - **Godot** `LiberaPointSource` node: `shared_name`, `points` (NodePaths), `local_points`, `include_children`. Methods: `set_world_points`, `set_point_attribute`, `publish`, `unpublish`, `get_published_points`, `get_shared_point_stats(name)`, `get_unpublished_shared_point_names()`.
  - A source publishes every frame in the engine's units and axes; Libera converts the positions once. It leaves the name when it is disabled or destroyed. Several sources under one name are separate publishers.
  - Give the attributes Normal, Velocity, Rotation and Radius in the engine's own axes and units too: LIBERA FX [converts these names](point-sets.md#shared-points), any other arrives as sent. A rotation is a quaternion in the order x, y, z, w; Godot's `set_point_attribute` also takes a `Quaternion`.
  - A custom engine calls `libera_effect_world_set_shared_points`, `libera_effect_world_remove_shared_point_publisher`, `libera_effect_world_set_shared_point_schema` and `libera_effect_world_shared_point_stats` on the owner thread, between advances. To keep the place of a point that is not there now, send the reserved attribute `Alive` with 0 for it (1 for the others).
- **Dangling reads:** a shared name that effects read but nothing publishes. Each engine checks twice a second and logs one warning for a name that stays dangling for a second. A custom engine reads the list with `libera_effect_world_dangling_shared_reads` and `libera_effect_world_dangling_shared_read`.
- **Dependency table at load:** every package lists the effects it embeds, the resources it needs, and the channels it reads and publishes. Read it with `libera_package_read_info` (`dependencyCount`) and `libera_package_read_dependency`.
- **Hard dependencies:** each engine checks the table's hard entries and warns about each one it cannot satisfy. An export for an engine names each resource by that engine's asset (an object path, a GUID:local id, a `res://` path).
  - A resource that is not in the project and that no override replaces is reported.
  - A resource named only by its display name is reported too. It has no asset for this engine: bind it in the editor and export the effect for this engine again.
  - Embedded effects are inside the package, so they are always there.
  - Unreal logs the table when an asset loads or receives new bytes (`LogLiberaDependencies`) and warns about each problem. `ULiberaSpawnableAsset::CheckDependencies(Problems)` (Blueprint too) returns them.
  - Unity logs the table and warns at import; a development player does both when the asset loads. A player checks the bindings the import resolved, which are Unity's own references. `LiberaFxPackage.ReadDependencies(bytes)` returns the table and `LiberaFxEffectAsset.CheckDependencies()` the problems.
  - Godot prints the table and warns the first time a package plays. `LiberaFxEffect.check_package_dependencies(bytes)` (static) returns the problems.
  - Nothing is loaded to check a dependency: loading stays the engine's.
- **Order across effects:** every effect reads the shared world as it was at the start of the frame, so the order in which effects advance never changes what they read. A publish between two frames reaches every reader at the next frame.

<a id="prepared-playback"></a>

## Prepare playback and share simulation work

The SDK can reserve effect instances during loading and
reuse them at playback. Independent effects advance together in one shared
effect world on the game's threads (#251). LIBERA FX starts no threads of its own.
Rendering and engine callbacks remain at their engine-thread boundaries.

| Engine | Threads LIBERA FX uses |
| --- | --- |
| Unreal | The task graph via `ParallelFor`. Console variable `libera.Threads.Lanes`: 0 automatic (task graph workers + 1, at most 16), 1 one thread. |
| Unity | `LiberaFxWorkerThreads.WorkerCount` managed threads, named "LiberaFX Worker n" (default: processor count - 1, at most 7; 0 one thread). Set it before the first effect plays. The threads stop on quit and before a domain reload. |
| Godot | The WorkerThreadPool. Project Settings > Libera Fx > Threads > Lanes: 0 automatic (processor count, at most 16), 1 one thread. |

**Unreal: the hand-off and the async advance (#256).** After the shared advance, the render data that needs no engine
object (each CPU sprite draw's particles, packed for the GPU sprite chain, its bounds and its Procedural Material
values) is read for every effect at once on the same threads. The game thread then only hands it to the renderer.
One big draw (one effect with many particles, such as an effect that draws a fountain at every point of a Point
Source) is read and packed in pieces of 8,192 particles on those threads too, so it does not stay on one thread (#266).
Many instances of one Spawnable Group (a launcher's hits, each with its own small particle system) advance together
on those threads as well, a run of whole instances per task (#264); each keeps its own time and speed, so effects at
different time scales are not split apart.
The result is the same bits for any thread count. `libera.Threads.PrepareRender 0` reads it on the game thread, one
effect after another. In a game world the advance
itself runs on a task (`libera.Threads.AsyncAdvance`, default 1). It starts at the beginning of `TG_PostUpdateWork`, or
after the actors' tick when an effect ticks later than that. The game thread waits for it just before the frame goes to the renderer,
so the results arrive in the same frame. Any call on a Libera component, Point Source or Field component during that
time waits for the advance first, so do not touch playing effects in `TG_PostUpdateWork` or later: do it in an earlier
tick group. Values the game sets after the advance started count from the next frame. An
effect whose callbacks must run on the game thread keeps that frame on the game thread.

**Unreal: draw batching (#265).** CPU sprites drawn through the GPU sprite chain by different effects of one world
share one engine primitive and one GPU pass per batch, so 500 effects of one template with one live particle each cost about as
much render-thread and GPU time as one. Effects batch when they draw the same card (same compiled Render Graph, sort and sprite timeline),
with the same mesh, material and parameter values, coordinate basis and draw order, within 1 km of each other.
Everything else stays per effect inside the batch: position, Draw Matrix, Draw scale, view, quality tier,
bounds, visibility and time scale (effects at different time dilations batch together). The effects inside a batch are
drawn far to near; particles with a Sort Mode are sorted together. Today this covers CPU sprite cards drawn through the GPU sprite chain; the other renderers and cases each still draw with their own primitive, and batching is being extended to them. `libera.Render.BatchDraws 0` draws every effect on its own.

| Engine | Prepare during loading | Configure before preparation |
| --- | --- | --- |
| Unity | Assigned scene effects prepare in `Awake`; call `Prewarm()` for dynamically assigned assets. Compile the shaders in your loading screen with `LiberaFxPrewarm.Start` ([how](#first-show)). | `usePreparedHosts`, `preparedHostCapacity`, `preparationWorkers` on the `LiberaFxEffect` component. |
| Unreal | Call `Prewarm` on the Libera Effect component while the game loads. Without it, its playback memory is created when it plays for the first time. It does not prepare shaders ([more](#first-show)). | **Use Prepared Hosts**, **Prepared Host Capacity** and **Preparation Workers** under `Libera Runtime\|Performance`. |
| Godot | Assign **Package** and call `prewarm(capacity, workers)` on a `LiberaFxEffect` in the scene tree. | Reserve the needed concurrent playback count before `play()`. Normal processing shares simulation. `prewarm` also makes the compute shaders of GPU particles and of CPU sprites and models, which every effect then shares; without it the first `play()` makes them and the game waits. On Direct3D 12 call it for your GPU effects while the game loads ([why](#godot-first-gpu-play)). |

You do not need to prepare the reading of an effect: in a game, a thread reads it as soon as the engine has loaded the asset.
In the editor it is read at the first play.

Capacity means simultaneous effect playbacks, not the number of particles.

Every effect of a game shares World Fields and points, and counts in the budget. An effect that must not feel a wind reads no Field,
or reads one with another tag.

- **Start:** each package/options pool prepares **16 playbacks** while loading
  (four preparation workers). Components saved with the old default of 256 keep
  that value; lower it to save memory.
- **Growth:** when a pool is nearly empty it prepares another chunk of the same
  size on a background worker; the owner thread adopts the new hosts at its next
  acquire. When every host is in use before that chunk is ready, the acquire
  prepares the chunk itself, which costs that frame time (a small sprite effect
  takes about 10–30 µs per host). Prepare the count you expect at loading time
  to avoid this.
- **Maximum:** a pool grows to at most **1024 playbacks** (the platform
  profile's `preparedHostPool` changes it), and all pools of the game together
  stay within the profile's `preparedPoolMemoryMiB` ([Scalability](scalability.md)).
- **Kinds of effect:** there is one pool for each effect with the same settings, and no limit for their number, only the
  memory budget. An effect that the budget has no room for plays on an ordinary host, and a warning says so once.
- **Lifetime:** the pools belong to the loaded effect asset (`ULiberaSpawnableAsset`, `LiberaFxEffectAsset`, the package
  resource in Godot). They stay after a change of the level or scene while something refers to the asset, and go when the
  engine unloads it or when it gets another package. To keep an effect prepared for the whole game, keep a reference to
  its asset. An effect that is playing keeps its playback until it ends. When Play ends in the editor, all pools go, so the
  next Play starts without any. What was built from the effect (its models, pictures and materials) stays with the
  loaded asset and makes that Play start faster, so measure the first use of an effect in a packaged game.
- **Several worlds:** the worlds of one process (a server and its clients in one editor) share the pools. The statistics
  count all of them, and a trim in one world frees idle playbacks only, never one that plays in another.
- **Exhaustion:** at the maximum or the budget the pool counts the play as
  `exhausted` and prepares nothing. The component then plays on an ordinary
  (unprepared) host, as if nothing had been prepared.
- Return a playback before reusing its capacity. Each new lease starts with
  reset clocks, inputs, matrices, particle identities and events, so configure
  it again. Returned hosts stay prepared and are reused by the next plays.
- **Shrinking:** pools do not shrink by themselves. After a burst (a boss
  fight, a cut scene) call **Trim** at a loading screen or a level change: it
  frees idle hosts down to each pool's starting capacity (or the count you
  pass), never touches playing effects, and returns the memory on a background
  thread. The pools grow again when needed. For automatic shrinking set the
  profile's `preparedPoolIdleTrimSeconds`: a pool then frees its grown hosts
  once no more than its starting capacity has been in use for that many
  seconds. It is off by default because freeing and growing again costs frame
  time; the peak counters (`peakHosts`, `peakActive`) tell you a better starting
  capacity instead.
- **Particle memory:** a prepared host holds the full **particle capacity** of
  the effect's own CPU particle systems, so its playback frames never allocate
  for particles. An ordinary host grows that memory as particles spawn. Lower a
  system's capacity to make its prepared hosts smaller.

Read and trim a world's pools:

| Engine | Pool statistics | Trim |
| --- | --- | --- |
| Unreal | `GetPreparedPoolStatistics` (Blueprint, Libera Prepared Pool Library or the Libera Effect component); `stat LiberaFX` shows prepared hosts, idle hosts, KiB and refused acquires. | `TrimPreparedPools(Keep)` (Blueprint, Libera Prepared Pool Library) |
| Unity | `LiberaFxPreparedPools.Statistics` | `LiberaFxPreparedPools.Trim(keep)` |
| Godot | `get_prepared_pool_statistics()` on a `LiberaFxEffect` (Dictionary) | `trim_prepared_pools(keep)` on a `LiberaFxEffect` |
| C ABI | `libera_prepared_cache_stats`, `libera_prepared_cache_set_limits` (`liberafx/Playback.h`); `libera_spawnable_host_pool_stats` for a single pool. | `libera_prepared_cache_trim`; `libera_prepared_cache_set_idle_trim` with `libera_prepared_cache_update` once a frame |

The statistics also count trimmed hosts and the most hosts prepared and in use
at once (`trimmed`, `peakHosts`, `peakActive`).

Bytes are the runtime's estimate of the prepared hosts; the package bytes they
share are not counted.

<a id="many-small-effects"></a>

#### The first show on a PC {#first-show}

The graphics driver compiles a shader when it is used for the first time, and keeps the result on the disk. So the first
start of a game on a PC can stop when an effect appears for the first time, and again after an update of the driver or of
the game's shaders. Preparing playbacks does not remove this stop.

- **Unity:** `LiberaFxPrewarm.Start` compiles the shaders ahead, in your loading screen (below). Measured in a built game
  on one PC (Direct3D 11 and 12): without it, the longest frame at the first show was 1 to 8.5 seconds; after it, the first
  show was as smooth as at a later start of the game.
- **Godot:** `prewarm()` makes the compute shaders ahead. What is left of the stop after it has not been measured on a PC
  that never ran the game.
- **Unreal:** not measured yet.

In Godot and Unreal, play each effect once behind your loading screen, in view of a camera with the game's own render
settings.

In Unity, give the loading screen all effects of the level, and the camera that will show them:

```csharp
IEnumerator Load(LiberaFxEffect[] effects, Camera gameCamera)
{
    var prewarm = LiberaFxPrewarm.Start(effects, gameCamera);
    while (!prewarm.IsDone)
    {
        progressBar.value = prewarm.Progress; // prewarm.Done of prewarm.All effects
        yield return null;
    }
    if (prewarm.Error != null) Debug.LogWarning(prewarm.Error);
}
```

- The effects can be components in the scene or on prefabs. Each needs its asset.
- It compiles one compute shader per frame, and then plays each effect for a moment into a tiny picture that nobody sees. Nothing of that
  play reaches the game: no Signal, sound, game tag, light, post process value or World Field. Every system and every Spawnable Group is
  shown, also those that wait for a Signal.
- The loading screen moves between two steps and stands still while the driver compiles one shader. The largest one, which
  simulates GPU particles, took 1.4 to 7 seconds on the PC measured.
- The driver's work also depends on the format of the picture that it draws into (HDR, anti-aliasing). With a
  camera of other settings, a short stop can stay at the first show. If you give none, the main camera is used, also while it is disabled.
- The driver's work also depends on the fog and the light of the scene. Prewarm takes the fog of the active scene: if the level has fog, set
  the same `RenderSettings.fog` and `fogMode` in the loading screen. Without a light that casts shadows, each effect is also drawn once with a
  sun, for the shadows that it casts and receives. The shadows of spot and point lights are not prepared.
- After each step of that play it waits for the graphics card. If your game has asked for an `AsyncGPUReadback` of its own, the answer can
  therefore come earlier than usual.
- **Without a progress bar**, one line in a coroutine of the loading screen is enough: `yield return LiberaFxPrewarm.Start(effects, gameCamera);`
- **Without a loading screen**, call it at the start of the game, in `Start()` of a script in the first scene: `LiberaFxPrewarm.Start(effects, gameCamera);`
  On a PC that never ran the game, the picture then stands still for seconds soon after the start. A loading screen is better.
- The component's `Prewarm()` prepares playback only. It compiles no shader.
- **If you forget an effect**, it plays all the same. A development build then writes one warning for its asset.
- **Not included:** what an effect draws only far away or at another quality tier, and the materials of post processes.
- **How far this is checked:** every sample that comes with LIBERA FX, in a built game with Direct3D 12 and Mono, with the Built-in pipeline
  and with URP: nothing was left to compile at the first show, as far as Unity reports its shader work. Direct3D 11 and IL2CPP have not
  been run with all samples.

### Many small effects (bullets, hits, pickups)

Spawning one effect per bullet is supported and is the simplest pattern:

1. **One effect per bullet.** Give the bullet a Libera Effect component with a
   small package (for example one Direct Draw sprite card). Prepare the count
   you expect on screen at loading time. Measured costs in the runtime
   (Release, 9950X, no drawing) for a one-sprite Direct Draw effect: about
   21 KB per playback, 0.5–1.3 µs per frame up to 1,000 playbacks and
   2.7–3.3 µs at 10,000, and no allocation on acquire or return.
   Each playback is still drawn by its own component today (see
   [Draw batching](#draw-batching)), so draws grow with the playback count.
2. **Bullets as particles of one effect.** One effect owns all bullets of a
   weapon or a level and spawns a particle per bullet from Game IO. One update
   and one draw per card serve every bullet, which is cheaper at thousands of
   bullets. Particles can raise events for other parts of the effect
   ([Event Points](point-sets.md#event-points)), but there are no events from
   particles to the game, so game collision still has to stay on the game side.

Choose 1 while the count is in the hundreds or each bullet needs its own
effect; choose 2 for dense patterns.

<a id="draw-batching"></a>

### Draw batching

CPU sprite cards drawn through the GPU sprite chain by different effects of one
shared effect world are merged in all three engines (#265): effects that draw the
same card (same compiled Render Graph, sort and sprite timeline) with the same
mesh, material and parameter values, coordinate basis and draw order, within
1 km of each other, share one engine draw (Unreal one primitive, Unity one
indirect draw, Godot one MultiMesh) and one GPU pass. Inside a batch every effect
keeps its own position, Draw Matrix, Draw scale, view, quality tier,
bounds and visibility; effects are drawn far to near. The picture is the same as
with every effect drawn on its own. Effects started at different times or running
at different speeds batch too, also when their Procedural Material reads Time (a
scrolling texture, for example): each keeps its own time (#300). In Godot and Unity an effect that has no
other effect to batch with draws on its own (a batch of one costs more than the
plain draw); a new effect draws on its own for its first frame and joins a batch
from the next. With only one effect in the world, batching does no work at all.
The models of CPU particles do the same in Unreal and Unity, when they have the
same mesh and the same material in every slot. Blended models with a Sort stay
on their own, and so do Procedural Models.
Other renderers (CPU path, models in Godot, ribbons,
decals, GPU particles) still submit per effect: Unreal one instanced mesh per
draw batch per component, Unity one submission per renderer per component, Godot
one MultiMesh per renderer per player. Godot's Compatibility renderer has no
GPU sprite chain, so nothing batches there.

To draw every effect on its own: Unreal `libera.Render.BatchDraws 0`, Godot the
project setting `libera_fx/render/batch_draws` = false, Unity the environment
variable `LIBERAFX_BATCH_DRAWS=0`.

Nested Spawnables and [procedural mesh emitters](cpu-particles.md) are supported.
Parent/child Signal and retirement order is kept within each host. Memory also
scales with each template's configured child capacity. Animated mesh revisions
and hierarchical routing may allocate during simulation: preparation does not
make every possible frame allocation-free. Engine meshes, textures and materials
still require their normal resource setup.

<a id="preallocate-fluid-grids"></a>

### Preallocate fluid grids

Fluid 2D and Fluid 3D grids belong to each playing fluid. Without preparation
they are created the first time the effect plays, which can stall that frame
for large grids. Prewarm the packages that contain fluids while loading:

| Engine | Prewarm | Release idle grids / read counters |
| --- | --- | --- |
| Unreal | `ULiberaFluidPoolLibrary::PrewarmFluids(Package, Copies)` (also in Blueprint) | `TrimFluidPool()`, `GetFluidPoolStatistics()` |
| Unity | `LiberaFxFluidPool.Prewarm(asset, copies)` | `LiberaFxFluidPool.Trim()`, `LiberaFxFluidPool.Statistics` |
| Godot | `LiberaFxFluidPool.prewarm(package_bytes, copies)` | `LiberaFxFluidPool.trim()`, `LiberaFxFluidPool.statistics()` |

- Prewarm reads every Fluid 2D and Fluid 3D in the package (root and child
  templates) and creates `copies` grid sets of each size ahead of time
  (default 1). It also prepares the fluid shaders.
- Grid sets are shared by size, across packages. Play takes an idle set of
  the same size (cleared, so it starts like a new one); Stop returns it.
- Idle sets stay until you call Trim (for example when a level unloads).
  At most 256 MiB of idle sets is kept; the oldest go first.
- A grid set costs about 144 bytes per cell (a 64 × 64 × 64 volume is 36 MiB,
  a 256 × 256 Fluid 2D is 9 MiB).
- The platform profile's `fluidMemoryMiB` ([Scalability](scalability.md)) caps
  playing plus idle grids. When a new fluid does not fit even after idle sets
  of other sizes are released, that fluid does not start: it is counted as a
  drop and warned once, and the rest of the effect keeps playing. Prewarm
  stops at the cap. Without the key there is no cap. In Unreal, a profile
  without the key keeps the capacity set by the game
  (`LiberaSetFluidPoolCapacity`).
- Unreal prepares the fluid compute pipelines; the volume and surface draw
  pipelines are still created when they first draw.

### Native project callbacks

Custom native nodes can separately declare `reusable`, `workerSafe` and
`parallelPreparation` in `CustomNodePolicy`. Unity/Godot provide policies through
`host::ProjectNodeRegistry`; Unreal uses
`FLiberaNativeNodes::Register(descriptors, policies)`. Rebuild project modules with
the matching SDK. Descriptors use the custom node ABI v2: values are `float`, and each port declares its type
(`inputTypes`, `outputTypes`: Float to Float4, Int32, Matrix3x3/3x4/4x4) with up to 16 inputs and 8 outputs;
the callback finds input `i` at `inputSlots[i].offset` and outputs at `outputSlots`.

With no declaration, a used custom callback cannot enter a prepared pool and
runs on the shared batch's calling thread, after its worker jobs join.
Declaring reuse alone does not permit worker execution or parallel initialization.
Only assert these permissions when the callback, its initialization/cleanup and
any shared external context satisfy the corresponding contract.

### What was checked

Windows tests covered fresh versus reused/shared particle state, child lifetime
and Signal order, callback state/cleanup and thread affinity, and memory checks.
Actual engine checks used Unity 7000.0.0a16/D3D11 with an isolated unlit SRP,
Godot 4.7.2/OpenGL and Unreal 5.7 (a past check; UE 5.7 is no longer supported). Procedural mesh and nested CPU effects used
prepared storage and shared frames. Unity/Godot also verified visible particles,
Stop clearing and replay; Unreal verified task/scene integration, without a
cooked-player or framebuffer-equivalence claim for this path.

Install matching editor/converter and
native integration revisions; older Preview binaries do not acquire them when
the documentation changes. The [release notes](release-notes.md) explains
how to keep the tools and SDK in sync.

## Effect statistics

Each playing effect reports its CPU time, CPU particles, memory and the counters
of dropped, truncated and skipped work, each with the limit behind it: Unreal
`Get Statistics` and `stat LiberaFX`, Unity `Statistics` and
**Window → LIBERA FX → Statistics**, Godot `get_statistics()` and
`liberafx_statistics_overlay.gd`. A custom host uses the C ABI in
`liberafx/Statistics.h`. See [Limits and costs](limits-and-costs.md).

In the Unreal editor, `CompilingMaterials` names the materials whose shaders are not
ready yet. Until then you do not see what the effect draws with them.
The editor makes the shaders of the alpha and additive materials of LIBERA FX when an
effect first draws with them, so the first Play after an installation can take a while
to show its picture. A packaged game has all its shaders.

Effects of one template share one material, whatever their number. The statistics
name each renderer that cannot, with the reason (`Unmerged`; Godot `unmerged`), and
count the shared materials of the whole process (`SharedMaterials`; Godot
`shared_materials`). See [which draws do not merge](limits-and-costs.md#unmerged-draws).

## Engine materials

LIBERA FX draws with your engine's materials, or with materials it generates
itself. A missing or incompatible material stops the draw with an error instead
of showing a placeholder.

**Sprites** (CPU, GPU and Direct Draw sprite renderers) take their look only
from a material; a sprite renderer holds no texture. Each sprite is a unit quad
instance, and its material reads the per-instance channels: 0–3 is the Render
Graph colour, 4–19 the flipbook cells, blend, age and random values.

| Sprite material | Unity | Unreal | Godot |
|---|---|---|---|
| None (no material connected) | A plain Procedural Material that the compiler adds | The same | The same |
| Procedural Material | Generated | Generated | Generated |
| Engine Material | A shader with `#pragma multi_compile_instancing` and `#pragma instancing_options procedural:LiberaSpriteSetup` that includes `LiberaSprite.hlsl` (after the pipeline include) and reads `LiberaColor()` / `LiberaFlipbookSample(...)`; its Properties need `[HideInInspector] _LiberaReadsSpriteInstances("", Float) = 1`, or the sprites are plain, without color, flipbook and material parameters | A material with **Used with Instanced Static Meshes** that reads the instance colour and flipbook with the plugin's `MF_LiberaColor` and `MF_LiberaFlipbook` functions | A `ShaderMaterial` whose spatial shader includes `res://addons/liberafx/shaders/libera_sprite.gdshaderinc`, calls `LIBERA_SPRITE_VERTEX` and reads `LiberaColor()` / `LiberaFlipbookSample(...)` |

On Unreal, sprites need *Used with Instanced Static Meshes* on their material.
In the editor LIBERA FX sets it for you when an effect uses the material (at
import and in the editor viewport), as the engine's own particle system does with
its usage flags: the Output Log names each material changed, and you save it. It
changes nothing else on the material. A cooked game cannot set it, and neither
can play in editor or a material with *Automatically Set Usage in Editor* off:
there a sprite whose material lacks the flag is not drawn, and the Output Log,
the effect statistics (`NotDrawn`) and the check at import name the material.
Save the materials before you cook. LIBERA FX's own materials carry it already.

Bind each texture the material uses in the engine like any other resource.
See [Sprite animation](sprite-animation.md) for flipbooks made in the Sprite editor.

**Metaballs** draw their surface with the material on the Metaball card's
Material pin. Without one, every engine draws the same plain surface: the Color of the Render Graph, lighter where the
surface faces the camera and darker towards its edge. No light of the scene changes it; connect an Engine Material for that. A Metaball
Renderer on GPU particles builds the surface on the GPU, and so does a GPU particle ribbon with an
Engine Material (below). In Godot an Engine Material for either must
be a `ShaderMaterial` whose spatial shader includes
`res://addons/liberafx/shaders/libera_metaball.gdshaderinc` and calls
`LIBERA_METABALL_VERTEX` first in `vertex()`; that call fetches the surface's
position, normal, colour and UV. With any other Godot material
only the colour of the surface is drawn, and Godot warns once. A Metaball Renderer on CPU particles and Direct Metaball Renderers
take any material. Godot keeps the colours of a mesh from 0 to 1, so a shader for them that
needs a colour above 1 calls `LIBERA_METABALL_VERTEX` too; the same shader then draws CPU and GPU metaballs.
In Unreal the **Vertex Color** node gives the colour as linear light, above 1 too.

**Models** draw with the model's own material slots or the materials connected
to the renderer. Each particle gives its model one colour from the Render Graph
(four values). What a material reads depends on the engine:
- **Unreal:** models are instances, and the four values are
  `PerInstanceCustomData` 0–3. Every material of a model (and of a sprite) needs
  *Used with Instanced Static Meshes*; the editor sets it as for sprites (above)
  and the Output Log names the material, which you save. Where it cannot be set
  (a cooked game, play in editor) a renderer whose material lacks it is not
  drawn; the Output Log, the effect statistics (`NotDrawn`) and the check at
  import name the material and the fix: open it, enable that usage, save.
- **Unity:** where compute is available, the copies are expanded into one mesh,
  and the four values arrive in the highest texture coordinate the model does
  not use (TexCoord7 for most models; read it with a Vector4 UV node). A mesh
  needs *Read/Write* enabled; otherwise it stays on the CPU path with
  `_LiberaCustomData`.
- **Godot:** models are MultiMesh instances, and the four values are
  `INSTANCE_CUSTOM`. Any material works.

Give every slot of a model a material. A slot without one has a plain look: the default material of Unreal and Godot, and
white in the particle's colour in Unity, which has none for a built game. The effect plays, and the log names the model and the slot, once.

A material that ignores these values draws without that colour. The vertex
colour is never written: it often carries packed data of your own. Statistics
and the renderer's inspection show the route each draw took.
A Procedural Model (CPU, GPU or Direct Model Renderer) draws with the Engine
Material or the Procedural Material on the Material pin, or white. A Procedural
Material on an Engine Model draws every slot of it; the materials of the model
itself need no binding then. In Unreal a Nanite mesh draws its fallback mesh.

**Ribbons** draw with the material on the card's Material pin over a white
texture (a Fluid 2D output can replace that texture). Bind an Engine Material
on the pin like any other material; its textures and parameters are set by
name. A Procedural Material needs no binding. A GPU particle ribbon with an Engine Material (exactly
one) is turned into a camera-facing surface each frame and drawn like a GPU
Metaball surface (see above for Godot; see [Ribbon renderer](ribbon-renderer.md#ribbons-of-gpu-particles)).
With nothing on the pin, the ribbon of a CPU effect gets a plain unlit material of LIBERA FX in every engine, and there is nothing to bind: white times the color of the ribbon, two-sided, and colors brighter than white stay bright.

Make a material of your own for a ribbon **two-sided**. A one-sided one can show nothing: which side of the strip is its front depends on how the particles are joined.

In Unreal, an Engine Material of your own reads the exact color of a ribbon, including brighter than white (HDR), from **UV2** (`TexCoord[2]`: red, green) and **UV3** (`TexCoord[3]`: blue, alpha); the 8-bit vertex color holds the same color clamped to 0–1.

In Godot, a `ShaderMaterial` of your own reads the exact color of a ribbon from `CUSTOM0` in `vertex()`; `COLOR` holds the same color clamped to 0–1.

Camera-facing ribbons face each camera that draws them: in split screen every view gets its own strip, while the trail is simulated once. They need at least one enabled camera to start in Unity; it does not have to be the Main Camera. Under an orthographic camera they face the view direction instead of the camera position.

## Post Process

An effect does not change the screen by itself. It gives **values**, and a **LIBERA Post Process Controller** in the scene passes them to
materials that run in the engine's own post process. So the game chooses where they run, in which order, and how strong they are.

![A scene with a fire: on the left without a Controller, on the right with a radial blur towards the fire, a vignette and chromatic aberration](images/post-process-controller.png)

### In the effect {#post-process-values}

Add an **Output Property** at the top of the Effect Graph and choose its **Name** from the list, or search the module in **Add Node**. Wire a curve or a
Signal into it to time it. 0 changes nothing.

| Name | Type | Meaning |
| --- | --- | --- |
| `PostProcess.RadialBlur.Strength` | Float | 0 to 1 |
| `PostProcess.RadialBlur.Center` | World Position | the point the blur goes out from; without it, the place of the effect |
| `PostProcess.RadialBlur.Reach` | Float | metres from the centre where the blur ends; 0 = the whole screen (0) |
| `PostProcess.RadialBlur.Falloff` | Float | 0.25 to 8: how it weakens towards the reach; large = close around the centre (1) |
| `PostProcess.RadialBlur.Length` | Float | −1 to 1: how far it smears, as a part of the way to the centre; negative = away from it (0.25) |
| `PostProcess.RadialBlur.Spin` | Float | −45 to 45 degrees: smears around the centre (0) |
| `PostProcess.RadialBlur.InnerRadius` | Float | 0 to 1: stays sharp around the centre; a part of the reach, or of the screen's height without a reach (0) |
| `PostProcess.RadialBlur.Softness` | Float | 0.05 to 1: how much of the inner radius is its soft edge (0.5) |
| `PostProcess.RadialBlur.Opacity` | Float | 0 to 1: how much of the blurred picture covers the sharp one (1) |
| `PostProcess.RadialBlur.DepthTest` | Bool | what stands in front of the centre stays sharp; only with a reach (on) |
| `PostProcess.RadialBlur.DepthMargin` | Float | metres in front of the centre that the blur still reaches (0). Give the size of the blast when solid pieces, such as debris models, fly towards the camera and stay sharp; transparent particles do not need it. A person who stands within that distance blurs too |
| `PostProcess.RadialBlur.AtScreenCenter` | Bool | the blur goes out from the middle of the screen, also when the effect is behind the camera (off) |
| `PostProcess.ChromaticAberration.Strength` | Float | 0 to 0.05 of the screen's width |
| `PostProcess.Negative.Strength` | Float | 0 to 1 |
| `PostProcess.Vignette.Strength` | Float | 0 to 1 |
| `PostProcess.Flash.Color` | Color | the light that is added: RGB × A |
| `PostProcess.Weight` | Float | multiplies all values of this effect (1) |
| `PostProcess.FalloffStart`, `PostProcess.FalloffEnd` | Float | metres from the camera: full until Start, nothing from End on (off) |
| `PostProcess.FadeOffScreen` | Bool | nothing while the effect is outside the view (off) |
| `PostProcess.Priority` | Float | a whole number; larger is more important (0) |
| `PostProcess.Override` | Bool | replaces effects of lower priority (off) |

Distortion has no value here: particles draw it into the [render target](render-targets.md) **Distortion**. When several effects play, flashes add up
and the strongest of the other values counts. The radial blur is made for many at once: each effect keeps its own centre, reach and length, and where two
meet, the nearer centre and the smaller blast count more. Behind the camera there is no blur. For many places in one effect, use the
[Radial Blur renderer](draw.md#radial-blur): every particle is one (sample **BlastField**). The **HitFlash** sample (`Assets/Samples/HitFlash.lfxproj`) uses a flash, radial blur, chromatic
aberration and vignette on a timed pulse.

For exposure, contrast, saturation, tint and bloom, give an Output Property with a name of your own and let the game set it on its own volume or environment.

What stands in front is found in the engine's depth: things without a depth, such as translucent ones, blur with what is behind them. In Unity's built-in
pipeline that is also everything whose shader casts no shadow. In Godot's Compatibility renderer the blur needs a **LiberaScreenRect**; it shows the 8 strongest and tests no depth.

In Unreal the modules run before depth of field. A translucent material of your own is drawn after it unless its **Translucency Pass** is **Before DOF**, and
then no module changes it. The materials that LIBERA FX makes are set so already. In a scene capture, turn on **Always Persist Rendering State**: the radial blur and Distortion need it.

### In the game {#post-process-controller}

- **Unreal**: place the actor **LIBERA Post Process Controller** in the level. Its list **Materials** holds one material for each module. To change a place or an
  order, duplicate a material instance into your project, set **Blendable Location** and **Blendable Priority**, and put it into the list. You can put it into
  a Post Process Volume instead.
- **Unity, URP 17 or later**: select the renderer asset and choose **Assets → LIBERA FX → Add Post Process**. Then add the component
  **Libera Fx Post Process Controller** to an object in the scene. To change the order, drag the features in the renderer's list; to change the place, set
  their **Injection Point**.
- **Unity, built-in pipeline**: add the Controller, and one **Libera Fx Screen Material** to the camera for each material in
  `Runtime/PostProcess`. They run in the order of the components.
- **Godot**: add the node **LiberaPostProcessController** to the scene. To change the order or the place, press **Add LIBERA passes** on it: the Compositor
  then lists one **LiberaScreenEffect** for each module. Move them, or set their callback type. For a module after tone mapping, place a
  **LiberaScreenRect** in a CanvasLayer.

Place one Controller in each world. Without one, no effect changes the screen, and the log says so once. The Controller has a weight for everything and
one for each module, so a game can offer "less screen flash" in its options:

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| On or off | `bPostProcessEnabled` | `enabled` | `enabled` |
| Everything | `Weight` | `Weight` | `weight` |
| One module | `SetModuleWeight` | `SetModuleWeight` | `set_module_weight` |
| Steps of the radial blur, 8 to 48 (24) | `RadialBlurTaps` | `RadialBlurTaps` | `radial_blur_taps` |
| What a camera gets now | `GetModuleValues` | `TryGetModuleValues` | `get_module_values` |

A material of your own can read the same values: Unreal parameters `Libera<Module><Value>`, Unity globals `_Libera<Module><Value>`, Godot uniforms
`libera_<module>_<value>`, for example `LiberaRadialBlurStrength`. The buffer is `LiberaDistortion`, `_LiberaDistortion` or `libera_distortion`.

### In an engine of your own {#post-process-own-engine}

```c
LiberaPostProcessModule entries[64], merged[16]; uint32_t used = 0, count = 0, on = 0;
for each playing effect host:
    libera_spawnable_host_post_process_modules(host, cameraToWorld, projection,
                                               entries + used, 64 - used, &count);
    used += count;
libera_post_process_merge_modules(entries, used, weights, 6, merged, 16, &on);  // only modules that are on
```

`cameraToWorld` is the drawing camera in the same layout as `libera_render_graph_set_view`. `projection` is four doubles in your engine's units: mode (0 perspective, 1 orthographic), vertical field of view in radians or orthographic view height, aspect (width / height) and near. `libera_render_graph_set_view(graph, cameraToWorld, projection)` takes the same four values in effect space (heights and near in metres) for the Render View's **Projection** output; `renderProjectionFromHost` in `LbRenderGraph.h` converts them.
`weights` holds one number for each module, 1 = unchanged. The numbers and values of the modules are in `Core/Shared/PostProcess/Modules.json`, and the
shaders in `Core/Shared/Shaders/PostModules`. The place of the blur is already a point on the screen of this camera.

These two functions give the radial blur of the Output Properties as one strength and one averaged centre, without the places of the Radial Blur renderer. `libera_spawnable_host_radial_blur_points` and
`libera_radial_blur_merge_points` give every centre with its own values. Draw each into a small buffer with `Core/Shared/Shaders/RadialBlur`, then blur
the picture once with `LiberaPostRadialBlurAlong`.

A game can [show an effect to chosen cameras only](render-graph.md#chosen-cameras). When you read the Render View of a scope
(`libera_render_description_render_view`), ask `libera_render_view_of_play(scopeView, scopeViewLength, playView, playViewLength, &ofPlay)` with the
view that the game chose for this play: `ofPlay` is 1 when the scope draws into that view and not into its own.
`libera_render_view_camera_draws` then says for each camera whether it draws the scope.

What draws into a [render target slot](render-targets.md) needs a texture for each slot and view. The list of slots is in the
project's `project.lfxsettings`. A `RenderTargets.json` or an array of slots works too. A game reads no JSON: convert the list when your tools
import or export, and give the game the block:

```c
char message[256];
/* tools; the command line does the same: LiberaFxConverter slots --project project.lfxsettings --output slots.bytes */
uint8_t block[LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES]; uint32_t size = 0;
libera_render_target_slots_convert(json, byteCount, block, sizeof block, &size, message, sizeof message);
/* game: without allocating memory */
LiberaRenderTargetSlot slots[LIBERA_RENDER_TARGET_SLOTS]; uint32_t count = 0;
slots[0].structSize = sizeof slots[0];
libera_render_target_slots_view(block, size, slots, LIBERA_RENDER_TARGET_SLOTS, &count, message, sizeof message);
```

Each record holds the name, the blend, the clear value and mode, the depth test and a format that is enough for the slot. A file without a
list gives the default slot, Distortion. A list with a mistake gives `LIBERA_INVALID_ARGUMENT`, and `message` names the slot and the value.

The block may stand at any address. A block of another version of LIBERA FX is refused: convert the list again.

### From the node Post Process Screen {#post-process-screen-node}

Preview versions had a node **Post Process Screen**. Replace it with Output Properties:

| Old input | New |
| --- | --- |
| Radial Blur | `PostProcess.RadialBlur.Strength` |
| Blur Centre U, V; Blur Centre at Effect | `PostProcess.RadialBlur.Center`; without it, the effect |
| Chromatic Aberration | `PostProcess.ChromaticAberration.Strength` |
| Vignette | `PostProcess.Vignette.Strength` |
| Flash R, G, B | `PostProcess.Flash.Color` |
| Weight, Falloff Start, Falloff End, Fade Off Screen, Priority | the same names after `PostProcess.` |
| Mode: Override | `PostProcess.Override` |
| Distortion | the strength in the material that draws into **Distortion** |
| Exposure, Saturation, Contrast, Tint, Bloom | an Output Property of your own, set by the game |

## Topology backend {#topology-backend}

Where CPU particle topologies are built is chosen when an effect starts playing (see
[Build CPU particle topologies on the GPU](particle-topology.md#topology-backend)). **Parent** is the default;
**ComputeOnly** runs them on the GPU's compute shaders and draws the same lines. GPU particles are not affected.

| Engine | Project setting | Per effect |
| --- | --- | --- |
| Unreal | **Project Settings > Plugins > Libera Topology > Topology Backend** | **Topology Backend** on the Libera Effect component (`Libera Runtime\|Performance`; Project Default, Parent, ComputeOnly). `GetTopologyBackendInUse()` reports the playing host's value. |
| Godot | `libera_fx/runtime/topology_backend` (Parent, ComputeOnly) | `topology_backend` on `LiberaFxEffect` (-1 follows the project setting). `get_topology_ribbons()` reports what each Ribbon renderer used. |
| Unity | `LiberaFxTopology.DefaultBackend`, set from start-up code before effects play | **Topology Backend** on the `LiberaFxEffect` component (`TopologyBackend` in scripts). `TopologyBackendInUse` reports the playing host's value. |

A change applies to effects started afterwards. With ComputeOnly each Ribbon renderer of CPU particles dispatches the
topology kernels and waits for their result in the same frame: one GPU round trip per Ribbon renderer and update. When
the GPU cannot give the same lines the CPU builds them and the engine logs the reason once (Godot's Compatibility
renderer has no compute and always uses the CPU). A custom host passes `topologyBackend` in
`LiberaSpawnableHostOptions` and gives each ribbon adapter an executor
([custom engines](custom-engine.md#topology-backend)).

## Ribbon geometry in a custom host

The packaged renderers above draw ribbons for you. A custom host can generate the same geometry with the portable C API in `Core/include/liberafx/Renderer.h`:

* `libera_ribbon_generate` takes caller-owned point, vertex and 32-bit index buffers. Call it with empty buffers to get the counts, allocate, then call again. It writes two vertices per distinct point and six indices per segment, allocates nothing and accepts at most 4096 points. Buffers must not overlap.
* It is in `liberafx_native` and in the static library `liberafx_static`. Neither needs a definition in your code. A shared module of your own that contains Core defines `LIBERA_INTEROP_API` as its export macro.
* Point history belongs to each effect instance and point source, including each Spawnable instance. Call `liberafx::ribbon_adapter::HistoryScope::beginUpdate()` (`liberafx/engine/Renderer/LbRibbonAdapter.h`) once per scope per update, before its draws. Backwards time clears the history; a forward seek must clear it explicitly with `reset()`.
* Multiply width and colour by the Draw's multipliers on a copy of the history, never on the stored samples.
* Points closer than `1e-6` collapse, and fewer than two distinct points draw nothing. U follows the Ribbon renderer's UV mode (Stretch 0–1 along the length, Tile length / Repeat length, or 3-Slice; see [UV modes](ribbon-renderer.md#uv-modes)); V runs 0–1 across.

## Extend an effect

To exchange values and Signals with the game without code inside the effect, see [Game I/O](game-io.md).

- **C# or GDScript:** On the root graph, use an `action.*` Output Signal. Bind it
  with `BindScriptAction` in Unity or `bind_script_action` in Godot. The handler
  runs on the engine thread and can write a reply to a named Input Property
  for the next evaluation. Direct Draw and particle renderers can handle
  rendering; this path does not require C++ or a custom renderer.
- **Project C++ nodes:** Register the descriptor matching the node JSON's UUID,
  ABI, and ports. Unreal registers descriptors at module startup. Unity and
  Godot build project descriptors into their native bridge. This supports root
  and child programs of the `.lfxp` package. Use a native node when the graph needs the
  result within the current evaluation.

- **Lifecycle & telemetry:** `Finish(seconds)` (Unreal, Unity) or `finish(seconds)` (Godot) stops the emission and lets the effect end; without seconds it waits until everything has ended. `Stop` ends it at once. See [Finish and Stop](signals-and-lifecycle.md#finish). Read Spawnable CPU particle drop counts with `SpawnableHost::cpuParticleDrops` or `libera_spawnable_host_cpu_particle_drops`.
- **Adding a custom engine** (full guide: [Integrate into your own engine](custom-engine.md)): Besides the built-in Unreal, Unity and Godot definitions, the editor reads `%LOCALAPPDATA%\LiberaFx\Engines\*.json` (or `<LIBERAFX_DATA_ROOT>\LiberaFx\Engines`):

```json
{ "id": "MyEngine", "displayName": "My Engine", "fileSuffix": "myengine",
  "bindingFormat": "myengine.path.v1", "binding": "path", "pathPrefix": "content/",
  "preview": { "capability": "myenginePackagePreview", "framing": "package", "signalControl": "myengine_preview_signals" } }
```

`id` matches the engine name reported by the plugin, `fileSuffix` names its exported packages (`Fire.myengine.lfxp`), `binding` is `path` or `engine`, and the optional `preview` tells the editor how to send live package preview to it ([details](custom-engine.md#engine-definition)). Project node JSON definitions can also mark parameters with `"advanced": true` to keep them in the Inspector's advanced section.

See the [SDK distribution reference](https://github.com/Libera-Works/LiberaFX/blob/main/docs/sdk-distribution.md#project-defined-nodes-in-spawnable-packages)
for registration steps, working code examples, and the supported verification
matrix. The Preview's Windows bridge binaries do not certify other target
platforms, render backends, or console SDKs.
