# Camera views (#94, RC pillar)

Status: design, 2026-12-10. Stage 1 (named views in the package and the engines' feed) is being implemented.

## Why before RC

Today an effect reads one camera: the reserved Game I/O properties `__LFX_CAMERA` (Matrix) and `__LFX_CAMERA_VALID`. If "one camera" stays in the runtime contract, split screen, VR, a menu camera and per-view facing cannot be added later without breaking packages and engine glue. The contract becomes **named views**.

## Views

- A **view** is a named camera the engine supplies every frame: `Game` (the player's camera, what exists today), `Menu` (a virtual screen-locked camera), or a user name (letters, digits, `_`, up to 32).
- Per view the engine supplies, at the same update point as the Owner Matrix (after the game has settled its cameras, before the effect steps):
  - `matrix`: the view's world transform (row-major 4x4, effect space after coordinate conversion),
  - `valid`: 1 when the view exists this frame,
  - `projection`: Float4 = (mode 0 perspective / 1 orthographic, vertical FOV in radians or orthographic height in metres, aspect, near),
  - `cut`: 1 on the frame the view jumped (camera cut or teleport), else 0. Blends are not cuts.
- Reserved property names: the `Game` view keeps `__LFX_CAMERA`, `__LFX_CAMERA_VALID`; it adds `__LFX_CAMERA_PROJECTION`, `__LFX_CAMERA_CUT`. Another view `V` uses the same names with `.V` appended (`__LFX_CAMERA.Menu`, …). The engines feed only the names a package declares.

## Authoring

- **Current Camera** gets a `view` parameter (default `Game`) and two more outputs, Projection and Cut. Several Current Camera nodes may exist when they read different views; two nodes on the same view are one error, as today.
- **Render view** (effect setting, stage 2): which view draws the effect (default `Game`). Facing, sorting, size scale and the screen-size LOD measure use the drawing view.

## Engines (stage 1: feed)

| Engine | Game view | Menu view |
|---|---|---|
| Unreal | player camera manager (as today) | a menu camera on the spawnable component: orthographic or perspective, screen-locked, identity transform at the screen centre |
| Unity | Camera.main (as today) | as Unreal, configured on the component |
| Godot | the viewport's active camera (as today) | as Unreal, configured on the player |

Cut: the engine sets `cut` when its camera reports a cut (Unreal `bGameCameraCutThisFrame`) or when the view moved farther than a threshold in one frame (Unity, Godot: configurable, default 10 m).

## Later stages

2. Render view per effect; draw passes per view (Unreal UMG / Composure, Unity overlay camera, Godot CanvasLayer / SubViewport); Facing per view without re-simulation.
3. Common Facing / Orientation (sections 1–3 of #94), Spawn Distance history reset on cut, Camera Relative volumes.
