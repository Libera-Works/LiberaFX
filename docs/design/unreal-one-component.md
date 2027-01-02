# Unreal: one component for an effect

Status: accepted 2027-01-01; steps 0 to 7 are written. The text below describes what there was before. Counted on 2027-01-01, before foundation 2 in Unreal landed; lines and files move with it.

## What is there
- `ULiberaEffectComponent` (scene component, the game's) makes `ULiberaSpawnableComponent` (actor component) at the first Play, Prewarm, SetCameraView, SetEffectOrigin or SetPointSetPoints, and adds it to the actor's instance components, so it also shows in the actor's Details while it plays.
- 35 UPROPERTYs have the same name in both, 4 of them delegates, plus Instruction Budget under two names, Initial Properties, Game Values, bKeepsPreviewReport and DrawBoxes. 74 public functions have the same name in both; most of the public ones only forward.
- StartPackage copies 20 settings at Play, SyncSettings 12 in every frame (with its own comparison of the slot lists), Prewarm 8 once more.
- Files: inner class 842 + 264 + 429 + 120 + 180 + 227 + 238 + 124 + 294 + 58 + 272 + 182 (.cpp, private header) + 898 (header) = 4,128 lines. Bridge and public class 390 + 241 + 373 + 644 = 1,648, game values 184.
- Named in 24 files of Render, 2 of Procedural, 49 test files (53 NewObject of the inner class in 40 of them).

## What the inner one does for itself
| Matter | Today | With one component |
|---|---|---|
| Change of the package | The same inner object stays. What plays goes on with the package it was started with; the next Restart takes the new one. | The play keeps what Play has fixed: package, asset bindings, real time. Only a mesh or texture that a Point Set still lacks is taken from the component's bindings while it plays (#581). Everything else is read from the component. |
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
   **A second chain, found in step 2:** an object keeps its outer. An effect holds the materials that it makes for itself strongly, and six places made them with the component as outer. They are in the transient package now, as the shared ones. A `ULiberaGpuEffectRuntime` has the actor as outer and is held strongly too, so a playing GPU effect keeps its actor; that is as today, and ends with step 7. The collection test has a row for it: nobody holds the component any more, and nothing but the garbage collector ends the play.
2. **Calls that end the component inside themselves** (OnFinished with Destroy, OnSignal). The rule "nothing is read after a handler but the weak pointer" must hold for the play too. The tests for it exist (finish, game API).
3. **Settings that become live by accident**: see "change of the package". A test changes each setting while it plays and says when it counts.
4. 24 render files change their parameter type: many lines, little thought. The compiler finds them.
5. Saved assets: the inner one is transient, so no saved level or Blueprint holds it. Ignored Effects of a Field Source changes its type (below).

## Lines (estimate)
Bridge and sync about -330, public functions that forward twice about -250, header of the inner class about -280 (about 200 more only move), the inner component's life and its copies of checks about -200. Together **about -1,000 (900 to 1,300)** in the runtime. Tests stay about equal.

## Steps, each green alone
0. The fault of Ignored Effects, and dead code (below).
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

## Step 0: remains of old designs
**Ignored Effects.** The list of a Field Source took the inner class, which exists only after Play, so nothing could be chosen in the editor. It now holds component references (`FComponentReference` with the engine's component picker): for a plain pointer to a component the Details panel offers only assets. An effect of the same Blueprint can be chosen too. `SetEffectIgnored` is the call for a running game. A reference to an actor that is gone ignores nothing; the engine alone would look for the same name in the own actor.

**The event.** `Source` is the public component, still weak: `Effect` is a strong pointer that the garbage collector sees only where the event is a property, and a C++ handler may keep an event longer than the effect lives.

**Gone:** members that nobody called, the inner tick group, results of runs on UE 5.7, and the redirect of the material expression to LiberaUncooked (no asset that the plugin ships holds either name). Version guards for older engines stay, as the rule for dropped versions says.

**Only tests call it:** ULiberaGpuEffectRuntime::Pause (LiberaGpuEffectRuntime.h:246, test LiberaGpuRuntimeTests.cpp:243). That class still has the shape of a component (Initialize with an actor, Play, Pause, Stop, bIsPlaying): step 7.

**Not called, but public C++:** SubmitReplace, SubmitFinish, GetSessionId of FLiberaLiveGameSession (LiberaLiveGameSession.h:35, 38, 44). Not to be deleted without a decision.

Not found: custom versions, deprecated properties, settings that nobody reads. The two PostLoad functions are no bridges. The search was by name, so a function that is called but has no effect can still be there.

## Step 7: the plan for `ULiberaGpuEffectRuntime`

It is made for each GPU system and each fluid of an instance, with the actor as outer, and held strongly by the render state. Nothing of the engine asks for it as an object. Lane F5 changes nothing in it (asked 2027-01-01).

1. **The class** becomes `FLiberaGpuEffectRuntime`, plain C++, in a `TUniquePtr` of the render state. What `BeginDestroy` does goes to the destructor, so the graphics memory goes with the picture and never waits for a garbage collection.
2. **Its textures** (the output of a fluid, the values of a topology) are held by `TStrongObjectPtr` and made in the transient package. Today their outer is the runtime, and its outer is the actor: with a strong pointer that chain would keep the actor (risk 1, second chain). `Libera.Runtime.EffectIsCollected` gets an effect with a Fluid 2D first, while the class is still an object.
3. **The name for the profiler** is `GetPathName()` today. It becomes the path of the actor, with the node of the system.
4. **Tests**: 11 files look for runtimes among the objects of an actor. One helper in the test support asks the play of each effect component of the actor; the two tests that count every runtime of a world walk over the components. The helper lands first, alone, and must give the same runtimes as the search does.
5. **The old shape of a component** goes: `Pause` (only one test calls it), and `Initialize`, `SetEffect` and `Play` stay as they are, because their order has a meaning.

Order: 2's test and 4's helper, then the class. Chosen tests after each (GPU particles, fluids, ribbons, metaballs, feature level, pool scope, collection), and the full run with Shipping at the end. It saves few lines, about 60; the gain is one owner for the graphics memory.
