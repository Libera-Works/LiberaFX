# Visibility skip: no render data for draws the engine did not draw (#135)

Status: decided and implemented, 2026-12-11. Follows `sort-order.md` §4: Libera does not cull; the engines do, with
true bounds (#133), occlusion and per-view culling. Libera reads back whether a renderer card was drawn and skips the
per-frame render data of cards that were not. The simulation never stops; whether to slow it is Scalability's call
(#109). No package shape changes.

## 1. Decisions

- **Unit:** one renderer card (CPU Particle Sprite / Model / Metaball, Direct Draw Sprite / Model, GPU Particle
  Sprite / Model / Metaball) per effect or Spawnable instance.
- **Grace before skipping:** a card is skipped after **2** consecutive frames the engine reports as not drawn. One
  unseen frame (a camera cut, a card created this frame) never skips.
- **Resume:** a card reported as drawn builds again in the same frame. Godot tests the frustum of the camera as it is now, and Unity
  builds a card when the first camera that sees it is about to draw (#485), so there it is never old. In Unreal the report is about the
  previous frame: a card that comes back into view shows its last built data for one frame (data up to 8 frames old, see thinning) and is
  current from the next frame. The engine object and its bounds stay registered while skipping, so the engine can find
  the card visible again.
- **Thinning:** while skipping, one frame in **8** still builds (a refresh build). Bounds measured from the particles
  therefore follow them with at most 8 frames delay, and a card whose particles move into view is found again.
- **New cards** (never reported) build. **Render Texture slot draws** (#131, #132) always build: Libera's own pass
  draws them.
- **What is skipped:** CPU cards: the Render Graph evaluation for drawing, instance and channel writes, material value
  textures and the upload (Unreal render commands, Godot MultiMesh buffers and mesh surfaces, Unity buffers and meshes).
  GPU cards: the Render Graph kernel and the sprite / model instance kernels and the metaball surface build. Never the
  simulation, topologies, Field writes, readbacks or the published particle state other consumers read.
- **CPU ribbons** (#487): the Trail history and the topology go on every frame, since other frames and other cards need them. The
  Render Graph, the strip and its upload are skipped. The last strip stays with its box. A ribbon that has no strip has no box to be
  seen by, so it counts as seen and is built again as soon as it has points. `Geometry::setBuildMesh(false)` leaves the second half
  of an update pending; `Geometry::buildPending` (C ABI `libera_ribbon_adapter_build_pending`) makes it later in the same frame, bit for bit
  the strip of a whole update. Unity uses that for the first camera that sees the ribbon (as #485 for the other cards).
- **Not covered (always built):** GPU Ribbon Renderers (topologies), Fluid surfaces, Debug draws, procedural model draws.
- **Debug switch:** each effect component has a switch (default on) that turns the skip off (always build). It is the
  per-card on/off path's runtime side: a skipped card is handled exactly like a card whose build is turned off for the
  frame (the editor's Mute / Solo removes the card at compile time instead).
- **Debugger display:** every engine lists each renderer card with its state: `drawn`, `unseen` (built within the grace
  frames) or `skipped (not visible)`, plus built and skipped frame counts.

## 2. Core

`liberafx/engine/Renderer/LbDrawVisibility.h` (`DrawVisibilityTracker`, `Core/Source/Renderer/LbDrawVisibility.cpp`): `update(drawKey, seenLastFrame)`
returns whether to build, and counts built and skipped frames per card and in total. `beginFrame(frame, enabled)` comes before the cards of
a frame. **An answer counts for the next round of asking only:** a card that was not asked about in the round before starts again as a new one,
so an old answer never skips it. A round is a frame in which the effect is updated, and not every frame is one: a component of Unreal can tick
less often (Tick Interval), and such effects are mostly the far ones, which should skip. After a break more than twice as long as the one
before (the effect was paused or not updated), every card starts as a new one. The tracker sees this from the numbers alone, for the three engines. A card that is gone (an instance of a Spawnable Group that ended) is
forgotten by the same rule; the totals keep its frames. Until 2027-01-02 nothing was ever forgotten: an effect that played for long grew, and
Unreal went over all cards of the past in each frame. Unreal, and the CPU cards of Unity and Godot, give the engine's frame number. Their GPU
cards are asked about once a simulation step and give the number of the step; they test the view of now, or every view since the last step. C ABI
`liberafx/Renderer.h`: `libera_draw_visibility_create / release / update / begin_frame / counters /
totals`. Tests: ctest `liberafx_draw_visibility_tests`, .NET `--visibility-skip` (C ABI).

## 3. What "drawn" means per engine

| Engine | Seen last frame | Where the gate is |
| --- | --- | --- |
| Unreal | The renderer stamps a primitive it draws in a view with the view's world time (`FPrimitiveSceneInfo::LastRenderTime` after frustum and occlusion culling; the component data's on-screen time where occlusion was definite). A card is seen when any of its primitives carries the world time of the last frame that the render thread has finished (§3.1). Paused worlds (time unchanged) never skip. | `StageUpdate` per CPU system (`LiberaSpawnableRenderVisibility.cpp`), `WriteGpuModels` per GPU card. Switch `bSkipUnseenDraws`; `GetDrawVisibility`, and `Visibility` / `BuiltFrames` / `SkippedFrames` in `GetNativePrimitiveSortInfo`. |
| Godot | Draws are RenderingServer instances and Godot reports no drawn flag: the card's culling box (the AABB Godot culls with, kept by the adapter) against the frustum of the camera current in the player's viewport; only when that one does not see it, against those of the other drawing viewports of the same world (#386, `LiberaFxGodotViewports.h`: one list per process frame, shared with the LOD and per-camera cameras of #146 / #285; with one viewport nothing is added). | `updateCpuParticles` per draw, `PackageGpuRenderer::advance` per emitter (`LiberaFxGodotDrawVisibility.cpp`, `LiberaFxGodotGpuVisibility.cpp`). Property `skip_unseen_draws`; `get_draw_visibility()`; `draw_builds` / `draw_skips` / `draws_skipping` and `gpu_draw_*` in `get_render_stats()`. |
| Unity | `Graphics.*` draws have no drawn flag: the per-camera submission hook tests each submission's culling box (`CullBounds`, what Unity culls with) against the camera frustum and marks it seen. | `LiberaFxRenderScope.Apply` per CPU card; `LiberaGpuParticleRuntime` per step (a camera that sees a skipped GPU card still evaluates it for itself, since Unity evaluates GPU cards per camera). A skipped CPU card is kept with what it is built from; `LiberaFxRenderSubmission.DrawForCamera` builds it before the first camera that sees it draws (#485), also while the effect is paused. Until the next update, a view of the same frame that it was not built for builds it again when it reads the camera: the same camera moved between two `Render()` calls, or a second one rendered by hand. Switch `SkipUnseenDraws`; `InspectDrawVisibility()` and `GetDrawVisibility` on the component and the GPU runtime. |

### 3.1 Unreal: a render thread that is behind the game (#570)

The renderer stamps a primitive when the render thread gets to it. In a game that the graphics card holds back, that is one to three
frames after the game thread asks. Until 2026-12-26 the game asked for the stamp of its own last frame. It was not there yet, so **every
effect in view counted as unseen, and only one frame in eight was built**: the effects stuttered.

- **Now** the game asks about the last frame that the render thread has finished (`FLiberaRenderedFrames`, one for each world, told by the view
  extension). When a view of a new world time begins, all views of the time before have been drawn.
- **A new primitive** (an effect starts, a batch of effects grows and gets a larger one) counts as seen until the frame that made it is
  finished. Before that nobody can know whether a view sees it. Without this rule, effects in view skipped one frame or a few right after
  such a change.
- **A frame without any view** (a minimized window) is not waited for: nothing was drawn in it, so the skip sets in as before.
- **Cost:** a card that leaves the view is skipped one frame later than before, or as many frames later as the render thread is behind.
- **Unity and Godot** cannot have this fault: they test the card's box against the cameras on the main thread and ask the renderer nothing.
- **Open:** an effect out of view whose shadow is in view. What the renderer stamps then is as before, and no test covers it.
- **Measuring:** a run in which visible draws were skipped is worth nothing. Look at the skip count first (`GetDrawVisibility`).

GPU cards without a Fixed box (older packages) cover the world and are never culled, so they are never skipped.

## 4. Tests

- Native: `liberafx_draw_visibility_tests` (grace, resume, thinning, switch, totals, a card that comes back after a pause, a long play).
- .NET: `CommentImageSmokeTests --visibility-skip` (the same through the C ABI).
- Unreal: `Libera.Runtime.VisibilitySkip` (`-LiberaDrawOrderFixtures`): a scene capture looks at, away from and back at
  two CPU sprite cards; real RHI. `Libera.Runtime.VisibilityLateRender` holds the render thread back by 0 to 3 frames: in view every frame is
  built, out of view one in eight; also new primitives in view, no view at all, two views, slow motion, a pause and a wall in front.
- Godot: `visibility_skip_smoke` (headless): camera turned away and back. `second_view_smoke`: two viewports of one world, the player's camera looks away and the other one sees it.
  A CPU model on an ordinary and on a mirrored owner (#605): Godot keeps mirrored models in a second MultiMesh, and the box is around both.
- Ribbons (#487): each of the three has a part with `per-view-chain-ribbon.lfxp`. In Godot and Unity the first frame back equals the one of an effect
  that never skips. Native: `liberafx_interop_adapters_tests` (a strip built late is the strip built at once).
- Unity: `LiberaVisibilitySkipVerification.Run` (built-in pipeline): camera turned away and back; the first frame back shows the particles of now; two views in one frame each show the card as built for them.
