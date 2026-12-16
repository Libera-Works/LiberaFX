# SOURCE skeletal pose input

`Source` reads the current animated pose of one explicitly selected bone. It
has a `Matrix` output and a separate `Valid` (`Float`, 1 or 0) output. Always
gate use of the matrix on `Valid`; unavailable targets, replaced meshes and
missing bones produce `Valid = 0` and a zero matrix, never identity or a
different target.

The target is either the effect owner or a target registered under the exact
key saved on the node. There is no global scene-name search. A bone path is
relative to the registered skeletal target and uses exact `/`-separated
hierarchy segments. `Bone Local` is relative to that bone's parent, `Component`
is relative to the selected skeletal component, and `World` is engine world
space. Matrices use LIBERA FX's existing row-major storage, column-vector
transform convention. Adapters capture the matrix in engine coordinates and
publish it with `setGameSpatialProperty(..., SpatialValueKind::Transform, ...)`,
so the Core converts it with the host's coordinate basis like the Owner Matrix:
the effect reads metres and its own axes (X right, Y up, Z forward), the
translation scaled by units per metre and the rotation conjugated by the axis
mapping (#162). An invalid pose stays a zero matrix and is published unconverted
(a zero matrix is not a transform).

`SkeletalPoseSchema.Lower` expands SOURCE to hidden `InputProperty` nodes:
one Matrix property and one scalar validity property. The existing named-I/O
Matrix lowering binds its four runtime rows. Their versioned names carry the
serialized source selection so adapters can resolve it without modifying
bytecode. The current binding limit is 63 combined UTF-8 bytes for the
registered key and bone path (owner keys must be empty). SOURCE must currently
be in the effect root graph. It is explicitly rejected inside Spawnable Group
templates: current engine adapters publish only effect-root named inputs, not
generation-safe per-instance template inputs. Template SOURCE support requires
instance-scoped pose acquisition and publication; it is not silently left at
the compiled Game I/O default.

Engine adapters must:

* Register targets explicitly and hold weak object references with a
  generation that changes on replacement, destruction or mesh replacement.
  A source binding remains tied to the generation it first resolved; a later
  registration under the same key is not a silent retarget.
* Resolve owner targets only from the effect owner and keyed targets only from
  the explicit registry. Do not search the scene by object or bone name.
* Capture on Unity's main thread in `LateUpdate` after Animator pose evaluation,
  or on Unreal's game thread in a tick group with a prerequisite on the target
  skeletal mesh after animation/pose refresh. Copy all 16 matrix scalars and
  validity into immutable per-frame data before worker evaluation.

For Unity, add `LiberaFxSkeletalPoseTarget` directly to the intended
`SkinnedMeshRenderer` object, assign its renderer and skeleton root, then
register keyed targets with
`LiberaFxSkeletalPoseTarget.RegisterTarget("hero.skeleton", target)`. Keep the
returned `IDisposable` alive for the registration lifetime and dispose it to
unregister. Owner selection reads only the target component on the effect
owner's GameObject. Unity bone paths are relative to the configured skeleton
root, and the selected transform must still belong to the renderer's current
`bones` array.

For Unreal, add one `Libera Skeletal Pose Target` component to the intended
actor, assign its `Skeletal Mesh` component, and set `Registration Key` for
keyed acquisition. It registers that exact weak mesh reference while the
component is registered. Owner selection requires exactly one such target
component on the effect owner. Unreal bone paths include the full reference
skeleton path from its root (for example `root/spine/hand_r`), and the adapter
samples current component-space pose transforms on the game thread. Bone
Local is derived relative to the parent's pose matrix; World composes the
component-to-world matrix without decomposing the result into TRS. If a
keyed target first appears after playback starts, the adapter installs its
pose tick prerequisite and publishes unavailable until the following tick.

## Execution support boundary

SOURCE snapshot publication is supported only for the root of a compiled
`SpawnableGroupPackage` played by the engine package adapters:

* Unity `LiberaFxSpawnableComponent` acquires and publishes the Matrix and
  Valid inputs through `NativeSpawnableHost` in `LateUpdate` before the first
  and each subsequent native advance. Low-level `NativeSpawnableHost` alone
  does not resolve bones.
* Unreal `ULiberaSpawnableComponent` publishes them on the game thread in its
  post-pose tick before the first and each subsequent native advance.

This is not a general raw-CPU program feature. `VfxProgram.Compile` rejects
SOURCE rather than producing a program whose hidden input defaults may be
mistaken for a resolved pose. SOURCE is also rejected by desktop
`render_scene` generation, editor-native preview, and live-game transfer:
those paths do not acquire engine bones and must not imply that a static
render scene is a live SOURCE preview. SOURCE inside Spawnable Group templates
is separately rejected until adapters publish per-instance pose inputs through
generation-checked instance APIs.

Unity 7 Play Mode and Unreal 5.7 automation have verified animated Matrix
values from compiled packages for owner and registered targets in all three
spaces. The rendered fixture also connects the owner's Component matrix to
Transform Point and then to an ordinary Model Draw position. Component space
is used because the draw is attached to the effect owner; connecting the World
translation directly there would apply the owner's transform again. `Valid`
gates the marker's scale. Both engines capture two distinct animated poses and
check the marker's projected position in the framebuffer. After invalidation
the same camera must see no marker pixels.

To reproduce the checks, run the managed `--source-batch-contracts` tests
with `LIBERAFX_SKELETAL_FIXTURES` set to the output directory. In isolated
Unity, set `LIBERAFX_SKELETAL_FIXTURE` to `AnimatedSkeletalRender.lfxp` and
run `LiberaFx.Unity.Editor.LiberaFxSourceBatchAcceptanceVerification.RunSkeletalPosePlayModeAcceptance`
with a graphics device. It generates its own skinned mesh and animation and
writes `source-batch-skeletal-*.png` into the isolated project.

For Unreal, `regen-fixtures.sh` sets `LIBERAFX_UNREAL_TEST_BONE_PATH` (default
`Root/pelvis/spine_01/spine_02/spine_03/clavicle_r`,
a child bone of the engine's tutorial mannequin; SOURCE key and bone path total at most 63 bytes) and writes
`UnrealAnimatedSkeletalSpaces.lfxp`. `run-ue-tests.ps1` runs
`Libera.Runtime.SkeletalPose.AnimatedPackage` with `-LiberaSkeletalFixture`
pointing to it, `-LiberaSkeletalBone` set to the same bone path, and
`-LiberaSkeletalMesh` / `-LiberaSkeletalAnimation` set to the engine content
`TutorialTPP` mesh and `Tutorial_Idle` clip, which share a skeleton. It needs a
real graphics device, not NullRHI, and writes `unreal-source-*.png` next to the
fixture. A run without these flags reports the test as skipped (#280), and a
full engine run fails on that skip. The mesh and clip are engine content, not
bundled or published project samples.
