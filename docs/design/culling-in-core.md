# Culling in Core (#571, #394)

Status: decided 2026-12-26. The border is decided (user, 2026-12-26): the plugin hands over to the scene and draws; whether something is in view,
and a division of space if it proves good, is one question in every engine, so Core answers it once. B is written with
its tests; nothing is measured yet.
The setting itself is in [bounds.md](bounds.md) §7.

## 1. The border

| Core | Plugin |
| --- | --- |
| the box of every draw: Automatic, Fixed, Camera, Never, padding, the owner's movement, the growth of a late measurement | the views: planes, position, once a frame |
| the test of boxes against views | what each view may draw at all: layers, Render View |
| the answer of Quality and LOD (the rule is in Core today, the loop over effects and views is not) | the values that the GPU gave back, and the boxes that only the engine knows (a mesh asset) |
| later: cells | the draws themselves; occlusion and shadows |

An engine may cull again with the same box. That is never wrong, only sometimes work done twice.

## 2. Two calls

**A. The boxes, once a frame for a world** (`EffectWorld`, which already takes the views for the budget; owner thread, after the advance).

- In: the measurements that came back (draw, epoch, time, box), and the views' places for the mode Camera. Plain arrays.
- Out: a table with one row for each draw: box, and a state: *normal*, *unknown*, *never cull*. Rows keep their number while the draw lives.
- CPU particles: the box is measured in the job that evaluates the Render Graph, where the values are. Core already does that in `RendererFrame::measure`;
  the paths on which the plugin does it itself move there.
- GPU particles: `MeasuredBounds` turns the late values into a box that surely holds.
- The table is finished once and then not changed: a snapshot. The next frame writes another one.

**B. The test, a pure function.** No state, no memory taken, no engine types, any thread. Unreal calls it on the render thread when a view family begins,
while the simulation may be in the next frame.

- In, for each draw: the box (float, relative to an origin that is given once; the caller subtracts in double), the state, one bit for each view "may draw"
  (LOD, layers, Render View; up to 64 views).
- In, for each view: its planes with a count, so a view without a far plane and an orthographic one work.
- Out: groups of views, and for each group the numbers of the draws that stay, **in the order of the input**, since that is the drawing order of
  see-through draws. Views with the same bits for all draws share a group, whose test is "in view of any of them".
- *Unknown* and *never cull* pass the box, not the bits. When in doubt a draw stays: rounding only ever keeps, also 100 km from the origin, where a float
  steps by 8 mm.
- *Around the view*: a box of the mode Camera is given relative to the view's place, and B puts it at each view. So it is right for every view and after a
  camera cut, and A needs no camera for it.
- The result does not depend on the thread or on the compiler's vector code (`LbFloatPolicy.h`).
- C ABI: one call with pointers to arrays, so Unity pays for one native call, not for one per effect.

**Units.** Boxes and planes are in the engine's own units and axes. Core converts the package's metres when it makes the table, planes are never converted.

**LOD.** (Coordinator, 2026-12-26.) The state of the bands (hysteresis, fade) moves to A, once for all engines, from the same views; B only gets the
bits. The loops, the trackers and Unity's own copy of the transition rule go in the same request.

- A new table of bands starts without hysteresis, also when it has as many bands as the old one. Unity compares only the number today.
- Distances are metres in every engine. Unity compares its own units today, so its LOD borders move in a project whose unit is not a metre. Both
  are named in the release notes, each with a test that is red before.
- **Feature Level:** the rule is in Core once, and the engine chooses when it asks (coordinator, 2026-12-26). Unreal and Godot hand their level to
  Core's readers (`describeRender`, `readGpuPayload`), which leave out what is off, so that no texture and no GPU program is loaded that the renderer
  may not even run. Unity makes everything and asks at each draw (`reach`), since the game may change its pipeline while an effect plays. In Unreal only the
  editor's preview of another renderer changes the level, and the effect begins again then. Godot's renderer cannot change while it runs.

**The order in a frame.** Each engine: the simulation, then A, then the views, then B where it is used, then the drawing.

| | Simulation and A | The views of this frame are known | B, or the engine's own test |
| --- | --- | --- | --- |
| **Unreal** | game thread, `OnWorldPostActorTick`: after all actors and after the player cameras have moved | game thread, when a view family is set up, after A | render thread, when the family begins: B for the direct draw, with the snapshot of A that belongs to this frame |
| **Unity** | `LateUpdate` of the shared simulation, last in the order of scripts | when a camera begins to render, after A | there, once for each camera |
| **Godot** | the process step of the effects | at `frame_pre_draw`: a script may still move a camera after the effects | the engine, after `frame_pre_draw` |

Which cameras A uses, and what a camera cut does:

- **B never uses an old view.** It gets the planes that the picture is drawn with, so a cut costs nothing where a list is used.
- **Only the mode Camera needs a camera before that**, and only where the engine tests the box (Godot, Unreal's ordinary primitives). Unreal takes the players'
  cameras as they are after the actors, and those of scene captures where they are then. Only a camera that the game moves later than that, in the
  same frame, is missed. Godot places these boxes at `frame_pre_draw`, where everything has moved; today it does so in the process step.
- **The visibility skip** asks about the last frame. After a cut, a draw that was out of view shows what was built last, for one frame (Unreal;
  [visibility-skip.md](visibility-skip.md)). Its box is of this frame all the same, since A works out every box in every frame, also of skipped draws.

## 3. What each engine does with it

| | Today (from the code) | With the table (A) | With the list (B) |
| --- | --- | --- | --- |
| **Unreal** | each draw is a primitive in the scene with its bounds; the engine culls it in parallel with everything else, with occlusion | the primitive's bounds come from it | **only for the direct draw** of #394, where many effects are one primitive and the engine cannot tell them apart |
| **Unity** | a loop over all draws for each camera, with one native call each for the test, and again to build a card that comes into view. A draw out of view is still handed over, and Unity culls it again | the draw's bounds come from it | **for all draws**: one call replaces the calls for each draw, and what is not on the list is not handed over |
| **Godot** | each draw is an instance that stays in the scene, with its own box; the engine culls it in every viewport | the instance's box comes from it, set only when it changed | **not for drawing**. An instance has no switch for each viewport apart from its layers, so a list would cost a call for each draw and win nothing. Only for the visibility skip |

- **Visibility skip.** Godot and Unity ask with a test of their own whether a draw is in view; B replaces both. Unreal keeps the engine's answer, because it knows
  occlusion, which B does not.
- **Shadows.** A draw that casts shadows must be handed over although no camera sees it, since its shadow may be in view. For Unity that means: B never
  takes such a draw off the list; the engine decides. Unreal and Godot do it already with the box.
- **Order in Unity.** The box of a see-through draw is centred on its anchor for each camera (§3 of bounds.md). That one is for sorting; B tests the true box.
- **Post processes, fluids, lights and decals** keep their own ways at first.

So the honest answer to "does Core cull for all": Core knows and tests every box, but a list draws less only in Unity and in Unreal's direct draw.
In Godot and for Unreal's ordinary primitives the engine tests Core's box, which it does with less work than calls from us would take.

## 4. Cells

Not now. In the direct draw everything is one draw either way, so a cell would only be a coarse test before B, and B is a loop over arrays. The test in
Core measures B for 500, 5,000 and 50,000 boxes; cells are worth a look when that time matters. Cells as separate draws change the order of see-through
effects ([draw-batching.md](draw-batching.md)).

## 5. Tests

- **Core, without an engine:** a box that is known holds every particle (scenes with bursts, pauses, a fast owner, late values); B against a simple exact
  test with random boxes and views, where a draw in view may never be missing; order, groups, 0 and 64 views, orthographic, no far plane, numbers that are
  not finite; the same result on one thread and on several.
- **Engines:** their planes arrive rightly (boxes just inside and just outside of each side, perspective and orthographic); two views; the shadow of a
  draw out of view; each picture equal to the one with Never.

## 6. Order of work

1. B with its tests and its time. It needs nothing else, and #394 needs it first.
2. A for GPU particles, after the cost trial of the measuring; the three engines take the box. This is what #571 promises.
3. Unity hands over only what is on the list; Godot's and Unity's visibility skip ask B.
4. The CPU boxes that plugins still measure move into the worker. After Tuesday 29 December: it touches every CPU draw and is only speed. How soon after
   that depends on what #394 measures for it on the game thread.
5. The LOD state moves into Core, and the old code of the three plugins goes with it. Written: `LbLodViews.h`.
