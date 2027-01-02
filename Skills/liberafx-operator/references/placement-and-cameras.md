# Placement and cameras

## Units

**Units** (#162): the runtime converts to Unreal cm/Z-up, Unity and Godot at the border. Sprite size = Render Graph
size × Draw Scale; the Draw Matrix and owner scale move and turn sprites but never resize them (models do scale).

Render Graphs are evaluated in effect world in metres in every engine (camera-distance fades, decal and metaball
sizes, soft-particle fades and Debug Text sizes are metres; debug draw Matrices are effect space shown at the
engine-world place).

Output Property values are effect space (metres, relative to the effect's origin; a World Position is absolute: read
it with the typed getter, never convert it with the origin); engines convert the relative ones with
ConvertEffectToWorld / EffectLocationToWorld (Unreal), ConvertEffectToWorld / EffectPositionToWorld (Unity) or
convert_coordinates + get_effect_origin (Godot). Actor scale is a scale, never a unit conversion: do not tell users to
scale an Unreal actor by 100. Effects sharing a World Field world must use one coordinate basis.

## Matrix types

**Matrix types** (#144): Matrix pins are 3x3, 3x4 or 4x4. Owner Matrix, Transform, Extract TR Matrix, Render Context
and Spawn/Group matrix pins are 3x4; Render View and Matrix Input Properties are 4x4; a Matrix Output Property takes
any type. Matrix nodes follow the type wired into them; Compose Matrix and Break Matrix have a `type` parameter (0
3x3, 1 3x4, 2 4x4; default 1). Mixing types on one node fails compilation; insert To Matrix 4x4 / To Matrix 3x4 / To
Matrix 3x3.

**Transform Between Points** (#206, `TwoPointTransform`) is the way to place something between two points (a beam, a
stretched spark, a Spawn matrix): Start/End/Up/Width → a 3x4 Matrix with Translation at the midpoint (`pivot` 0) or at
Start (1), the `lengthAxis` (0 X, 1 Y default, 2 Z) along End − Start and scaled by the distance, the other two axes
scaled by Width. The axis after the length axis (Y for X and Z, Z for Y) leans toward Up; Up parallel to the direction
falls back to +Z, then +X. Start = End gives no rotation and Length 0. It also outputs Length and Direction. Do not
hand-build aim math from Cross/Normalize/Compose Matrix. Sample: `ReferenceBeam`. **Compose Vector2 / Compose
Vector3** (#205) build a vector from Float lanes (opposites of Break Vector2/3). All three work in the Effect Graph
and in CPU and GPU Render Graphs (they compile into ordinary vector and matrix nodes).

## Owner Matrix and Instance Matrix

Owner Matrix can be placed anywhere (root, Graph Groups, Spawnable Groups, Local Field graphs) any number of times;
the engine feeds it every frame. Every Spawnable Group has a built-in **Instance Matrix** pin (Capture at spawn by
default, or Live; unconnected is the world origin, never the owner) read inside by the **Instance Matrix** node; it is
also the instance's LOD / sort / bounds anchor, so wire the hit position (Transform) or Owner Matrix into it and do
not add a Spawn Input (Matrix) for the instance's place.

World Field reads/writes use each system's own Draw Matrix.

One Draw Matrix per point, the drawer's: a ◆ topology drawn by a particle system's own Ribbon renderer takes that
system's Draw Matrix; drawn by a Direct Draw it takes only the Direct Draw's (the particle system's Draw Matrix does
not reach it; wire the same matrix to the Direct Draw to match).

The owner is the engine object that holds the effect: in Unreal the Libera Effect component itself (a scene component:
attach it to a socket or bone, or use Spawn Libera Effect Attached), in Unity its Transform, in Godot the nearest
Node3D ancestor of the player.

## Large worlds

Large worlds (#144): positions inside an effect are relative to its origin O, the owner's position when the effect
starts (world origin if nothing reads Owner Matrix). An unconnected placement (Draw Matrix of fluids/Direct Draw, a
particle system with both Emitter and Draw unconnected, Spawn Input (Matrix)) is always the world origin (T(-O)
inside). A far effect computes the same bits as one at zero; engines add O back when drawing. For a world-space point
from/to the game use a Game I/O property of type **World Position** (valueType 7, Float3: absolute outside, relative
to O inside); plain Vector3 is unchanged.

## Cameras

**Current Camera** reads a camera by **View**: Game (player camera, default) or any name the project chooses, whose
camera the game supplies (`SetCameraView` / `set_camera_view`). One Current Camera per view. Outputs: Camera Matrix,
Valid, Projection (x 0 perspective / 1 orthographic, y FOV radians or ortho height m, z aspect, w near) and Cut (1 on
a camera jump — use it to reset weather-style emitters). Names starting `__LFX_CAMERA` are reserved.

- **Render View**: each package scope (effect root, each Spawnable Group) names the view it draws into (default Game).
  Read/set it with `libera_render_view` / `libera_render_view_set`. A scope draws only into cameras that draw its
  view: an untagged camera draws Game; a camera tagged with view names (Unreal Libera Render Views component, Unity
  LiberaFxRenderViews, Godot group `libera_view_<Name>`) or mapped with SetCameraView draws those. Any name works; the
  Inspector offers the names the project already uses. The simulation runs once; view-dependent Render Graph inputs,
  facing and Camera bounds evaluate for the view's camera. A view no camera draws is logged.
  For "this player only" (ink on one half of a split screen, rain in one camera) leave the scope in Game: the game sets
  `RenderView` (Unreal, Unity) or `render_view` (Godot) on the component or node before Play, and that name takes the place of Game.

## Effects in UI and 2D games

The effect is an ordinary effect in metres; the game shows it in a rectangle of the screen, a **View Place** (Godot only today: in Unity
and Unreal the game uses a camera and a render texture of its own; say so). When a user asks for an effect on a button, a menu or a 2D level:

- Put no pixels and no "this is for UI" into the effect. The game chooses the pixels for one metre (default 100), so agree on a size in metres: an effect 2 m wide is 200 pixels.
- An effect that runs around the rectangle reads a Vector2 Input Property named `PlaceSize` (metres), which the place keeps up to date.
- What works there: unlit materials, and a glow as a soft additive sprite. What does nothing or looks wrong there: post process, Distortion, lit
  materials, Depth Fade, scene collision, decals, an additive Engine Material. Particles that fly at the viewer do not grow.
- A Render View of its own (`libera_render_view_set`) is only for an effect that the game places itself, for example many hits in one 2D level. Otherwise leave it at Game.

Give the game's programmer the guide page `view-place.md` for the code.

## Weather near the player

Weather near the player (#128) is built from independent options — do not force one pattern; ask or offer the samples
as starting points:

- **Camera Wrap** (Render Graph, CPU/GPU): draws positions wrapped by Box size around the camera (world axes; draw
  only); Edge Fade output for alpha; set renderer bounds to **Camera** (CPU may stay Auto; Fixed is an error).
- **Camera Anchor** (effect): camera matrix → emitter matrix; Follow Position (default) / Position and yaw / Full
  rotation; Offset in anchor axes.
- Samples: `CameraRainVolume`, `CameraSnowFollow`, `CameraDustAhead`, `GpuCameraSnowFollow` (GPU twin).

## Jumps of the owner or the camera

- **Owner Discontinuity** (effect, Game I/O): a general jump signal (cut, camera or bone switch, teleport) reported by
  the game (`ReportOwnerDiscontinuity` / `ReportOwnerJump`) or auto-detected per effect (re-attach Kind −1, teleport
  distance −2, camera cut −3). Outputs Then, Happened, Kind, Offset, Distance, Delta / Previous / New Matrix.
  Reactions are ordinary nodes: Then → Emission external Burst (prefill); Happened → a particle Float input that
  zeroes Life or relocates (gate by Step Delta > 0).
- For a GPU Particle: burst, plus Discontinuity inputs (Happened, Kind, Distance, Offset, Delta Matrix) read in
  Spawn/Update as uniforms `discontinuity`, `discontinuityKind`, `discontinuityDistance`, `discontinuityOffset`,
  `discontinuityDeltaMatrix` (Matrix; `transformPoint(discontinuityDeltaMatrix, @Position)`); unconnected ones
  auto-wire to Owner Discontinuity when read; spare newborns with `greaterthan(@Age, dt)`. GPU Spawn/Update also read
  `emitterDeltaMatrix` / `emitterDeltaPosition` (the Emitter Matrix change since the previous step, as on CPU).
  Matrices feed only `decompose("position|rotation|scale|valid|quaternion", m)`, `transformPoint` and
  `transformDirection`. Names starting `__LFX_DISCONTINUITY` are reserved.
