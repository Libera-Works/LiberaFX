# Unreal: one component for an effect

Status: plan, accepted 2027-01-01, nothing built. Counted on 2027-01-01, before foundation 2 in Unreal landed; lines and files move with it.

## What is there
- `ULiberaEffectComponent` (scene component, the game's) makes `ULiberaSpawnableComponent` (actor component) at the first Play, Prewarm, SetCameraView, SetEffectOrigin or SetPointSetPoints, and adds it to the actor's instance components, so it also shows in the actor's Details while it plays.
- 35 UPROPERTYs have the same name in both, 4 of them delegates, plus Instruction Budget under two names, Initial Properties, Game Values, bKeepsPreviewReport and DrawBoxes. 74 public functions have the same name in both; most of the public ones only forward.
- StartPackage copies 20 settings at Play, SyncSettings 12 in every frame (with its own comparison of the slot lists), Prewarm 8 once more.
- Files: inner class 842 + 264 + 429 + 120 + 180 + 227 + 238 + 124 + 294 + 58 + 272 + 182 (.cpp, private header) + 898 (header) = 4,128 lines. Bridge and public class 390 + 241 + 373 + 644 = 1,648, game values 184.
- Named in 24 files of Render, 2 of Procedural, 49 test files (53 NewObject of the inner class in 40 of them).

## What the inner one does for itself
| Matter | Today | With one component |
|---|---|---|
| Change of the package | The same inner object stays. What plays goes on with the package it was started with; the next Restart takes the new one. | The play keeps what Play has fixed: package, asset bindings, real time. Everything else is read from the component. |
| Tick | The public one ticks and calls the inner one; the inner tick is switched off after every frame. | One tick. |
| Tick group | The inner one sets its own group to PostUpdateWork for CPU particles. In a game this does nothing, because it does not tick itself. | The lines go. The order in a game does not change. |
| Ticks on or off | Two functions that answer each other (Follow, SyncPackageState, Mirrors). | One function. |
| Destruction | EndPlay, BeginDestroy and OnComponentDestroyed of both. | The play leaves the stage at the same places, and the object itself is freed with the component, not before: a handler may destroy the component while the play is on the stack. |
| OnUnregister | Only the inner one frees the GPU memory of a world that is torn down, and keeps it when the editor registers again. The public one is registered again at every change in the Details, the inner one is not. | The same rule moves to the public one and now runs at each of those changes. Needs a test. |
| Another renderer in the preview | Inner one listens to OnPreRecreateScene and starts again. | The component listens. |
| Debugger, preview report, box log | In the inner one; flags are copied in. | In the play; flags are read from the component. |
| Shared worlds, stage | The stage knows the player's user as a weak pointer to the inner one. | Weak pointer to the component, same size. |
| BeginPlay, auto play and prewarming at BeginPlay, its own debugger fields | Never used in a game (auto play is off and the package is empty when it is registered). Only tests get them. | Gone. |

## Shape
- `FLiberaEffectPlay` (private header, plain C++), one per component for its whole life, with a reference to the component. Settings are read from the component, `LastResult` and `LastError` are written there, events go to its delegates.
- Engine objects: the component's `AddReferencedObjects` hands on the started package, its bindings, the loaded libraries and the named cameras.
- The shipped masters stay on the class default object, but only it fills the list. Today every play looks up 16 materials.
- Renderers get the play where they read settings or the host, and the component where the engine wants an object.

## Risks, the largest first
1. **A component that keeps itself alive.** Scene primitives and lights hold their owner with a strong pointer (`OwnerObject`, LiberaNativeRenderPrimitives.cpp:164 and .h:190, LiberaEngineLights.h:41). Today that is the inner one, and the BeginDestroy of the public one frees it. With one object BeginDestroy would never come if no other event ends the play. These must become weak first, with a test: drop the last reference, collect, and look whether the component is gone.
2. **Calls that end the component inside themselves** (OnFinished with Destroy, OnSignal). The rule "nothing is read after a handler but the weak pointer" must hold for the play too. The tests for it exist (finish, game API).
3. **Settings that become live by accident**: see "change of the package". A test changes each setting while it plays and says when it counts.
4. 24 render files change their parameter type: many lines, little thought. The compiler finds them.
5. Saved assets: the inner one is transient, so no saved level or Blueprint holds it. IgnoredEffects of a Field Source changes its class (below).

## Lines (estimate)
Bridge and sync about -330, public functions that forward twice about -250, header of the inner class about -280 (about 200 more only move), the inner component's life and its copies of checks about -200. Together **about -1,000 (900 to 1,300)** in the runtime. Tests stay about equal.

## Steps, each green alone
0. Fault and dead code (below). Small.
1. Tests: `NewObject<ULiberaSpawnableComponent>` becomes the public component. 24 members exist only inside (about 160 uses; UpdateOwnerPresentation 30, TimeSeconds 20, bIsPlaying 15, ...). Those with a public twin take it, UpdateOwnerPresentation goes where a tick follows, the rest goes through one C++ accessor to the play. No check changes. The runtime is the same but for the accessor.
2. Strong owner pointers become weak (risk 1).
3. Settings and delegates: the inner one reads the component; SyncSettings, the slot copies and the 35 twins go. The check that slots are copied once (LiberaClipFrameTests.cpp:70-78) then has nothing to check: its place is taken by "a changed slot counts in the next frame".
4. One tick and one state: SyncPackageState, Mirrors and the inner component's life go.
5. Commit with moves only (files get their new names, shared structs go to a header of their own), then the class becomes plain.
6. Functions that forward become one line each; USAGE, skills and comments.

7. `ULiberaGpuEffectRuntime` becomes a plain object as well, with a short plan of its own.

Each step lands alone when it is green. Full Unreal automation after 2, 4, 5 and 6, the chosen tests after 1 and 3, 5.8 and Shipping at the end.

**Step 2 begins with the state of today**: a test that a stopped and destroyed effect, its package and its primitives are really collected, in a game and when a level is closed. It then guards steps 3 to 6.

**Speed**: after step 4 a small benchmark is written (many effects playing, many starts in one frame). It is run on a quiet machine, before against after.

## Remains of old designs
**A fault.** `IgnoredEffects` of a Field Source (LiberaFieldComponents.h:119) takes the inner class. The documentation says it takes effects. In the editor nothing can be chosen, because the inner one exists only after Play. Unity (`LiberaFxEffect`) and Godot (the path of a player) take the effect. The repair has a test that chooses the public component before Play. The same class is in the event (`Source`, LiberaRuntimeTypes.h:270), beside `Effect`. Both become the public component in step 0.

**Dead, to delete in step 0** (nobody calls them, tests included):
- MaximumGpuBytes (LiberaGpuEffect.h:94)
- LiberaIsOrthographic (LiberaCameraProjection.h:45)
- IsModel (LiberaGpuCpuSprites.h:88)
- LiberaSetFluidPoolIdleLimit (LiberaGpuFluidPool.h:26, .cpp:125)
- LiberaEffectMatrixLanes (LiberaSpawnableComponentPrivate.h:133)
- SetNodeParameter, the one for a single value (LiberaSpawnableComponent.h:524, Control.cpp:228)
- LastBand (LiberaLodViews.h:97, .cpp:187)
- DiscardPrepared (LiberaSpawnableRenderState.h:41, .cpp:138)
- LiberaSceneDepthForCpu::IsReading (LiberaSceneDepthForCpu.h:14, LiberaSharedEffectWorld.cpp:576)
- managedCpuDirectPreviousPaths (LiberaSpawnableFactory.h:28)
- GetReadyProjectIdentity (LiberaEditorResourceIdentityAdapter.h:12, .cpp:382)
- the inner tick group (LiberaSpawnableComponent.cpp:314 and 830)

**Only tests call it:** ULiberaGpuEffectRuntime::Pause (LiberaGpuEffectRuntime.h:246, test LiberaGpuRuntimeTests.cpp:243). That class still has the shape of a component (Initialize with an actor, Play, Pause, Stop, bIsPlaying): step 7.

**Not called, but public C++:** SubmitReplace, SubmitFinish, GetSessionId of FLiberaLiveGameSession (LiberaLiveGameSession.h:35, 38, 44). Not to be deleted without a decision.

**Text:** Plugins/Unreal/USAGE.txt has results of runs on UE 5.7, which is not supported any more (lines 31, 60, 151, 183, 288, 351, 382, 438, 525, 543, 604, 694), and line 11 still says that the GPU asset plays alone. They go in step 0.

**A bridge:** LiberaUncookedModule.cpp:114-118 redirects the material expression from the runtime module to LiberaUncooked, for assets saved before the move. No asset that the plugin ships holds the old or the new name (searched), so it goes in step 0 by the rule of no bridges.

Not found: custom versions, deprecated properties, settings that nobody reads. The two PostLoad functions are no bridges. The search was by name, so a function that is called but has no effect can still be there.
