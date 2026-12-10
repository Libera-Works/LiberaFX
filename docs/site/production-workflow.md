---
title: "Production workflow: Unity, Unreal and Godot"
---

# Production workflow: Unity, Unreal and Godot

> **Audience:** Programmers & Technical Artists — install the engine SDK, connect Live Preview, bind engine assets, and ship `.lfxp` packages.

Choose your engine below and follow the path from installation to a playable game effect:

**Install SDK → launch LIBERA FX → obtain/bind engine resources → author and
preview → export → import and play without LIBERA FX → automate conversion.**

Choose [Unreal](#unreal), [Unity](#unity) or [Godot](#godot).
For unattended builds, see [Batch conversion](batch-conversion.md).
The [installation reference](engine-integration.md) and
[release notes](release-notes.md) cover versions and platform limits.

![Production workflow: Install SDK -> Launch & Connect -> Bind Resources -> Export .lfxp -> Ship & Play](images/diagrams/production-workflow-pipeline.png)

![Engine Connection panel in LIBERA FX](images/editor/engine-connection-en.png)

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## What moves between the tools?

| Item | Purpose |
| --- | --- |
| `.lfxproj` | Editable source and history. Keep it in source control; it is not the game's runtime payload. |
| Engine mesh, material and texture | Stay in the engine project. Resource browsing transfers references and metadata, not copies of an engine's assets into LIBERA FX. |
| Live preview | A temporary, authenticated editor connection. Useful while authoring; not a saved runtime asset. |
| `.lfxp` | Compiled effect package to import/load for offline gameplay. Includes the supported CPU/GPU payloads, not arbitrary engine resource files. |
| Engine asset/bindings | Unity imported assets and serialized references, Unreal `.uasset` and cookable overrides, or Godot resources plus explicit player bindings. |

### Important current differences

| Operation | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| Browse an engine asset catalog in Content | Supported (`/Game/`, `/Engine/`) | Supported (`Assets/`, `Packages/`) | Supported (`res://`) |
| Exact resource/property lookup through Resource Identity | Supported | Supported | Supported (`godot.res-path.v1`) |
| Desktop live preview | **LIBERA FX Preview** window | **LIBERA FX Preview** window (**Paste Connection**; rendering on by default) | **LIBERA FX** bottom-panel dock, or a script connection in a running scene |
| Create a playable effect for the game | Import `.lfxp` as `ULiberaSpawnableAsset`; place a **Libera Effect** actor or component | Import `.lfxp` as `LiberaFxSpawnableAsset`; add `LiberaFxSpawnableComponent` | Import `.lfxp` as `LiberaFxPackage`; add a `LiberaFxEffect` node |

<span id="engine-resources"></span>

### Engine resources per engine

A project names its **target engines** (inspector, root effect settings, **Target engines**; all engines by
default). Every engine asset slot (a model, a material slot, a texture parameter, an **Engine Texture**, a Point
Set mesh) holds one asset per target engine:

- **Pick from the connected engine.** Under each asset parameter the inspector lists the target engines with the
  asset each one has, and a pick button (open icon), enabled while that engine is connected. It opens **View → Content** on that
  engine; choosing an asset there (or with **Assign to selected target**) sets it for that engine in one undo
  step. With three engines connected you set three assets, with one connected only that one, and with none an
  asset cannot be set. What is already set stays.
- The editor stores each engine's own reference: an Unreal object path, a Unity GUID and local file ID, a Godot
  `res://` path. The engine project is registered on the first pick.
- An **Engine Texture** node wired into a texture parameter pin of an **Engine Material** (or a renderer's
  material) gives that parameter its texture, per engine.

**File → Export VFX...** writes **one package per target engine**: choosing `Fire.lfxp` writes
`Fire.unreal.lfxp`, `Fire.unity.lfxp` and `Fire.godot.lfxp` (only the target engines). The packages are the same
apart from the asset references, which come from the assets set for that engine; no engine needs to be connected.
The save stops, naming the engine and the node, when an asset used by the effect is not set for a target engine:
pick it, or turn that engine off. Import the file for your engine; an engine refuses a package made for another
one. Live preview and Live Game use the assets set for the connected engine; a slot with nothing set for it yet
shows the asset last picked. The [batch converter](batch-conversion.md) writes the same files.

#### Adding an engine

Engines are defined by small JSON files. Besides the built-in Unreal, Unity and Godot, the editor reads
`%LOCALAPPDATA%\LiberaFx\Engines\*.json` (or `<LIBERAFX_DATA_ROOT>\LiberaFx\Engines`):

```json
{ "id": "MyEngine", "displayName": "My Engine", "fileSuffix": "myengine",
  "bindingFormat": "myengine.path.v1", "binding": "path", "pathPrefix": "content/" }
```

`id` is the engine name the engine's LIBERA FX plugin reports when it connects. `fileSuffix` names its packages
(`Fire.myengine.lfxp`). `binding` is `path` when the asset path is the reference, or `engine` when the plugin
sends its own reference with the asset details. The plugin provides browsing and asset details over the editor
connection and checks the engine name in the packages it loads; the editor and the runtime core need no change.

<span id="unreal"></span>

## Unreal Engine

### 1. Install in the engine project

Close Unreal and copy a `LiberaRuntimeForUnreal` folder to
`<Project>\Plugins\LiberaRuntimeForUnreal`:

- For **UE 5.7 on Win64**, use the prebuilt `LiberaForUnreal-<version>-UE5.7-win64.zip`
  and open the project; no plugin build is needed.
- Otherwise use the source plugin from `LiberaForUnreal-<version>.zip`,
  rebuild the project's **Editor target**, and open the project. Only UE 5.7 is
  verified.

See the [installation and verification reference](engine-integration.md).

### 2. Launch LIBERA FX and connect

Start `LiberaFx.exe`, create/open an effect with **File → New / Open**, then save
the `.lfxproj` in your team's authoring folder. In Unreal open
**Window → LIBERA FX Preview** and click **Connect to Libera** in its header.

On Windows, a single valid local editor is discovered; with multiple instances,
use **Select Libera** to choose explicitly. Manual fallback: in LIBERA FX open
**View → Preview connections**, click **Copy manual connection information**,
then click **Paste Connection** in Unreal's preview header.
Keep this temporary invitation private. Restarting LIBERA FX requires reconnecting.

### 3. Obtain the engine's resources

In LIBERA FX open **View → Content → Connected engine assets**. Select the
intended Unreal peer, search by name/type, and select a result to obtain its
thumbnail and material details. **Add model** adds an Engine Model with a
Direct Draw that draws it; **Add sprite** adds a Direct Draw that draws the
texture through the built-in sprite material. To use the asset on an existing
node, select that node, choose the **Assignment target**, then
**Assign to selected target**. Wait for details before assigning; with multiple
texture/material targets, choose the exact slot or resource. Undo/Redo applies
to the graph edit.

The engine resolves its `/Game` or `/Engine` references. A file with the same
name in another project is not automatically equivalent. Local PNG/JPEG
previews in Content are not imported engine textures.
Resource identity registration is a separate, optional mapping; see the
export rule above.

### 4. Author and transfer the preview

Edit the graph, connect compatible pins and change the timeline/playback.
The connected Unreal preview receives compiled data and renders in its isolated
scene; it does not edit your gameplay level. Watch **Preview connections** and
**View → Log** for compilation, binding or shader failures. Check actual motion
and pixels in Unreal, not just a connection indicator.

For GPU authoring, follow [GPU particles](gpu-particles.md) or
[2D smoke and ink](fluid-2d.md). Unreal GPU forward seeking is not supported;
backward seeking resets simulation rather than reconstructing an arbitrary
requested time. A compilation failure is not a successful preview update.

### 5. Create the engine asset and verify gameplay

Save the project and use **File → Export VFX...** to
write the packages, and import `Name.unreal.lfxp` in Unreal's **Content Browser** as a
`ULiberaSpawnableAsset`. Drag it into the level to place a **Libera Effect**
actor, or add the **Libera Effect** component to your own actor and assign the
asset to **Package**; it plays automatically by default. Blueprint/C++ can
consume `OnGameIoEvent`. To follow the actor, the graph must wire
[Owner Matrix](authoring.md#world-placement).

The imported asset's **LIBERA FX Resource Overrides** can assign project-local
Static Mesh, Texture2D and Material objects to the delivered keys. Save the
`.uasset`; these are cookable references, not edits to the source graph.
Component-level **Asset Bindings** take priority over package overrides; a
key with neither is loaded as an object path.

Set the asset's editor-only **Source Project Path** to its `.lfxproj` for
**Open LIBERA FX**. This is distinct from the `.lfxp` reimport filename.
On Windows, register LIBERA FX as the `.lfxproj` handler or set
`LIBERAFX_EDITOR_EXECUTABLE` before starting Unreal. If LIBERA FX is already
running, open the source in its existing window; launch arguments are not forwarded.

### 6. Iterate and prepare distribution

Re-export the same package, reimport in Unreal, and restart playback. Review
bindings if resource keys change; overrides are not inferred for a new key.
Verify Play, natural completion, Stop and replay with LIBERA FX disconnected.
Cook the imported effect and referenced engine resources; the user's machine
must not need the original `.lfxproj` or its authoring path.
Automate exports using the [batch converter](batch-conversion.md),
then run the project's normal Unreal import/cook pipeline.

<span id="unity"></span>

## Unity

### 1. Install in the engine project

Close Unity. Extract `LiberaForUnity` and copy `works.libera.liberafx` to
`<Project>\Packages\works.libera.liberafx`. The copy-ready package already includes
the native plugin for Windows x64, Linux x64 and macOS arm64; do not install a
second copy under `Assets`. Reopen Unity and resolve package/native-load errors
first. Other OS/CPU targets need matching native binaries. See
[installation](engine-integration.md).

### 2. Launch and pair the editors

Start LIBERA FX and save your `.lfxproj`. In Unity choose
**Tools → LiberaFx → Preview → Connect to LIBERA FX** (the same window is under
**Tools → LiberaFx → Resources**). In LIBERA FX use
**View → Preview connections → Copy manual connection information**, then click
**Paste Connection** in Unity's **LIBERA FX Preview** window. It fills these
fields from the copied JSON; you can also enter them by hand:

| Unity field | Value |
| --- | --- |
| WSS endpoint | `wss://<host>:<port>/preview?protocol=3`, using the invitation's host/port |
| Preview token | `accessToken` |
| TLS SHA-256 fingerprint | `certificateFingerprint` |

Leave **Render desktop preview in Unity** on (the default) if you want
rendering; it cannot be changed while connected. Then click **Connect**. A
connection with rendering off only serves resources.
These are preview credentials, not MCP or debugger credentials; do not save
the invitation in assets, scripts, logs or source control.

### 3. Obtain exact Unity resource bindings

Unity exposes `Assets/` and `Packages/` to **View → Content** (`catalog` /
`folders` / `details` / `thumbnail`), and also supports mapped **Resource
identity** live authoring (`unity.asset-guid-local-id.v1`):

1. Choose **Tools → LiberaFx → Resources → Initialize or Resolve Project Identity**.
   If this is a clone, deliberately keep the shared identity or fork it.
2. Select a saved Mesh, Texture2D or Material in Unity and choose
   **Copy Selected Asset Binding** in the same Resources menu.
3. In LIBERA FX open **View → Content → Resource identity**, select the Unity
   editor, and **Read project identity**. Choose the node and resource location,
   paste the exact GUID/local-file-ID binding, and **Query this exact binding**.
4. On success, use **Register and assign selected location**. For materials,
   read the exact schema and explicitly bind properties; names are not guessed.

Assets picked from this Unity editor are recorded with their Unity GUID
references, and **Export VFX...** writes them into `Name.unity.lfxp`; the
importer resolves them in this project (see
[Engine resources per engine](#engine-resources)). The other way is to keep
ordinary lookup keys and assign Unity objects explicitly in step 5.

### 4. Author and transfer the preview

With the rendering option enabled at connection time, graph updates send a
compiled package and verified project bindings to the Unity window's isolated
preview. Timeline changes advance that preview; backward seeks restart and
replay, with a 0–120 second range. It is not your gameplay scene.
Inspect the window's diagnostics and the rendered result.

Use **Deliver Unity runtime bindings** in Resource identity when you explicitly
want to write/update `Assets\LiberaFx\LiberaFxBindings.asset`.
Preview bindings alone are transient, and delivery alone does not export the
effect.
This WSS mapping preview does not support SOURCE skeletal input, manual Editor
Send or GPU resource mappings. It is separate from the Live Game connection.

### 5. Create the engine asset and verify gameplay

**File → Export VFX...** writes the packages. Copy `Name.unity.lfxp` under Unity's `Assets` and let
the importer create a `LiberaFxSpawnableAsset`. Do not rename a new package to
`.bytes`. The importer resolves references that are `Assets/` or `Packages/`
paths or Unity GUIDs; its **Resource Overrides** and **Material Overrides**
import settings replace or add others.

For any other key, create **Assets → Create → LiberaFx → Unity Bindings**. In
**Render Assets**, map each exact authored `assetIdentity` to its Unity
Mesh/Texture and required default materials; use **Materials** and explicit
shader property mappings where needed. These keys are opaque lookup keys, not
guessed Unity asset paths, and the binding asset wins over the importer's
values. GPU particles also need a GPU program binding per node; see the
[GPU guide](gpu-particles.md).
Attach `LiberaFxSpawnableComponent` to a GameObject and assign **Effect** (and
**Engine Bindings** when used). Enable **Play On Enable** and enter Play Mode, or call
`Play()` yourself. Inspect `LastError` and `GameIoEventReceived`.

### 6. Iterate and prepare distribution

Update the exported `.lfxp`, wait for reimport, and restart playback.
Keep unchanged `.meta` files and serialized references. Verify load, Play,
completion, Stop and replay without the desktop connection.
Build the imported asset and referenced Unity resources with the normal game
pipeline; include matching native plugins for each target.
The [batch converter](batch-conversion.md) creates executable effect packages, not
Unity scenes, binding assets or Player builds.

<span id="godot"></span>

## Godot

### 1. Install in the engine project

Close Godot. Extract `LiberaForGodot` and copy `liberafx` to
`<Project>\addons\liberafx`. Keep the `.gdextension` and its `bin` folder together.
The supplied extension targets **Godot 4.7** with Windows x64, Linux x64 and
macOS ARM64 binaries; other platforms need a matching build. Reopen Godot,
enable **LIBERA FX** under **Project → Project Settings → Plugins**, and
confirm that `LiberaEffectPlayer` and `LiberaFxEffect` are available. The
plugin imports `.lfxp` files and adds the **LIBERA FX** preview dock.
GPU particles and fluids need the Forward+ or Mobile renderer.

### 2. Launch LIBERA FX and connect the preview dock

Start LIBERA FX and open/save the effect's `.lfxproj`. In LIBERA FX open
**View → Preview connections**, click **Copy manual connection information**,
and in Godot's **LIBERA FX** bottom panel click **Paste Invitation**. Do the same
with **Copy public TLS certificate for Godot** and **Paste Certificate**, then
click **Connect to LIBERA FX**. The dock plays the effect in its own small 3D
view with a camera and a light; it does not touch your scenes. Keep the
invitation private; restarting LIBERA FX requires reconnecting.

The dock's player has no resource bindings of its own. To preview an effect
that uses Godot meshes, textures or materials, or to preview inside a running
scene, use the script connection in step 4.

### 3. Bind resources in Godot

A `.lfxp` imported as `LiberaFxPackage` resolves the `res://` resources it names
(assets picked in **View → Content**, or Resource identity mappings exported
for this project). Map any other key on the `LiberaFxEffect` node's
**Mesh Bindings**, **Texture Bindings** and **Material Bindings**, or on a
`LiberaEffectPlayer` while it is stopped:

```gdscript
$LiberaEffectPlayer.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", BoxMesh.new())
$LiberaEffectPlayer.set_texture_binding("/Game/FX/T_Atlas.T_Atlas", preload("res://atlas.png"))
```

The strings are **example authored lookup keys**, not Godot paths or automatic
Unreal imports. Replace them with the exact identities in your effect.
Use `set_material_binding(identity, material)` for material overrides.
A missing binding rejects playback; no placeholder is substituted.
While connected through the script connection below (with
`liberafx_resource_adapter.gd` beside it), Godot also serves `res://` browsing to
**View → Content** and `godot.res-path.v1` mapping to
**View → Content → Resource identity**.

### 4. Preview in a running scene (script connection)

Make a Godot test scene with a dedicated, idle `LiberaEffectPlayer`, a Camera3D
and appropriate lighting/environment; do not connect a player already used by
gameplay. Both the player and the connection Node must be in the scene tree.
Use **Copy manual connection information** and **Copy public TLS certificate for Godot**
as above, and add the provided connection script:

```gdscript
var desktop_preview: Node

func _ready() -> void:
    desktop_preview = preload("res://addons/liberafx/liberafx_live_preview.gd").new()
    add_child(desktop_preview)
    # Register this effect's resources before connecting.

func connect_desktop(invitation_json: String, public_pem: String) -> Error:
    return desktop_preview.connect_package_local(
        $LiberaEffectPlayer, invitation_json, public_pem)
```

Pass the current invitation and certificate through your temporary local
connection UI/in-memory caller. Do not hardcode the invitation or persist it in
the scene. Check the returned error and connect `preview_error` /
`frame_rejected` for diagnostics. Keep `liberafx_package_preview.gd` beside the
connection script; the copy-ready folder does this already.

After connecting, author/play in LIBERA FX and inspect the Godot viewport.
Do not separately play, stop or advance the dedicated player while attached.
Backward seeks rebuild/replay up to 120 seconds; catch-up is bounded and not
frame-exact GPU reconstruction. See the
[Godot live-preview reference](https://github.com/Libera-Works/LiberaFX/blob/main/Runtime/Integrations/Godot/LIVE_PREVIEW.txt).

### 5. Play the effect in the game

Export with **File → Export VFX...** and place `Name.godot.lfxp` in the Godot
project. Add a `LiberaFxEffect` node where the effect belongs, assign the
imported package to **Package** and leave **Autoplay** on, or call its `play()`.
To control playback from script instead, use a `LiberaEffectPlayer` in the
scene tree, set the same bindings, then:

```gdscript
var result = $LiberaEffectPlayer.play_package(
    FileAccess.get_file_as_bytes("res://effects/firework.lfxp"))
if result != 0:
    push_error("LIBERA FX package load failed: %s" % result)
```

`0` means the package was admitted, not proof of rendered pixels. Observe
`game_io_event` for authored outputs. Wait for the first process tick before
sending gameplay input signals. Disconnect live preview before reusing its player.
The player feeds Owner Matrix from its nearest `Node3D` ancestor; wire
[Owner Matrix](authoring.md#world-placement) in the graph to follow it.

### 6. Iterate and prepare distribution

Re-export, replace the package and restart playback; resource bindings remain
the Godot project's responsibility. When you load packages through
`FileAccess`, add `*.lfxp` to the export preset's **non-resource include
filter**; imported `LiberaFxPackage` resources are exported like other resources.
Include the matching GDExtension binary and bound resources in the game export;
do not depend on the authoring project's local path.
Use the [batch converter](batch-conversion.md) for unattended exports,
then the normal Godot export pipeline.

## Before handing an effect to the game team

Verify the correct engine project/bindings, visible playback, natural completion,
Stop/restart and playback **with LIBERA FX disconnected**. An accepted preview
transfer is not a shipped asset. For a launcher waiting for future game signals
or a continuously running root GPU effect, review **End automatically when idle**
rather than assuming timeline looping controls runtime lifetime.

Keep editable sources, group/node libraries and engine bindings in source
control. Never commit preview/debug invitations or tokens. Console SDKs,
every rendering backend and exported players are not all verified; use the
[release notes](release-notes.md) for the actual acceptance scope.
