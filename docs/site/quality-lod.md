---
title: Quality and LOD
---

[Home](index.md) · [Draw order](draw-order.md) · [Quality and platform limits](scalability.md)

# Quality and LOD

> **Audience:** Effect Artists & Designers — choose which renderers of an effect draw at each quality tier and camera distance. Programmers: the game passes the quality tier (see [Quality and platform limits](scalability.md#provide-the-quality-tier)).

Two things decide whether a renderer card draws:

- **Quality tier.** The game passes it (0 Low, 1 Medium, 2 High, 3 Ultra, 4 Cinematic; the project can rename the five slots and mark which it uses). LIBERA FX never reads the engine's own quality setting.
- **LOD band.** Each camera measures its distance to the effect (the owner of the effect, or of each Spawnable instance) and picks a band. Two cameras at different distances can draw the same effect differently in the same frame: the simulation is shared and never changes, only what each camera draws (the one exception is a row set to **Stop**, below, and only by quality tier).

At the same tier and band, the result is identical every time.

## Edit it

On the document's cards, open **Draw Order › Quality and LOD** (or the **Quality and LOD →** button on the Draw Order screen). The page is one table for the whole effect, in two parts.

[![The Quality and LOD page of the FieldParentExplosion sample: the draws Blast and Debris with their Glow cards and the Debris group in one table, a check per tier, and one LOD card per tier with High selected](images/editor/quality-lod-en.png)](images/editor/quality-lod-en.png)

### Quality Profiles

One row per **draw** (a CPU Particle, GPU Particle or Direct Draw) with its **renderer cards** below it, and one row per **Spawnable Group** with its own draws and groups below it. One check per quality tier the project uses: checked = it draws at that tier.

A row above is the **parent**. Uncheck a draw or a group at a tier and nothing below it draws at that tier; the checks below it are greyed out until you check the parent again. With the parent checked, each card can still be switched on its own. ▼ / ▶ fold a row's children away.

A small **LOD** mark next to a check means the row draws in some LODs only at that tier (see below).

#### When off: Hide or Stop {#when-off}

Spawnable Group, CPU Particle and GPU Particle rows have a **When off** choice at the end of the row:

- **Hide** (default) — where the row is off, it is only not drawn. Its simulation keeps running, so it shows its current state as soon as it is on again.
- **Stop** — at the quality tiers where the row is off (its own check, or a parent's), its simulation stops too: its particles and running Spawnable instances end, its spawns are dropped, and it costs nothing. When the tier turns it on again it starts **empty** at the effect's current age: nothing is replayed and nothing catches up (a group spawned once at the start does not come back; a burst at age 0 does not fire again). LOD distances never stop a simulation: cameras share it.

Use Stop for a heavier version of a system kept for high tiers: make one CPU or GPU Particle per tier, check each at its own tiers, and set both to Stop, so only the one for the current tier runs. Anything that reads a stopped row (signals, fields, topology) sees it empty. Spawns a stopped Spawnable Group drops are counted in the statistics (`qualityStopSpawns`, [Limits and costs](limits-and-costs.md#what-is-counted)).

LIBERA FX has no per-tier spawn amount: the amount would be decided before the cameras are known, and split screen or VR views share one simulation. Use one system per tier as above instead.

### LOD

One card per quality tier. By default a tier has **no LOD**: every row checked above draws at every distance. Add LODs only when a row should stop drawing far away: **+ LOD** on a card adds one (20 m first, then twice the last distance).

Select a card to edit its LODs in the **Inspector**:

[![The Inspector for High: Custom distances 0 – 20 m and 20 – 60 m, hysteresis 10 %, and per LOD the rows with a check](images/editor/quality-lod-inspector-en.png)](images/editor/quality-lod-inspector-en.png)

1. **Distances** — a project **LOD preset** or **Custom**. Each LOD runs from the previous distance to its own, for example LOD 0 `0 – 20 m`, LOD 1 `20 – 60 m`. Type a distance to move it, **×** removes an LOD, **+ LOD** adds one. Choosing Custom on a preset tier keeps its distances so you can change them.
2. **Hysteresis** — how far past a border (percent of the border distance, 0 to 50) a camera must move before it changes LOD, so draws do not flicker at the border. Default 10 %, the same for every tier.
   **Transition (s)** — how long a draw that turns off or on at a border keeps drawing, so it can fade instead of popping (see [Fade at a LOD border](#lod-fade)). 0 to 10; 0 switches at once. Leave it empty to use the project's value (Settings ▸ Quality and LOD ▸ LOD transition, 0.5 s unless the project changes it); a value here overrides it for this effect.
3. **Per LOD** — the rows checked at this tier in Quality Profiles, each with a check: on = it draws in that LOD. The parent rule holds here too. **Beyond the last LOD** a row draws only while it is on in every LOD. A row stays on in at least one LOD; to stop it entirely, uncheck it in Quality Profiles.

The distances are the same for the whole effect. A Spawnable Group instance measures its distance from its own position: the **Instance Matrix** wired into its group ([Where an instance is](emit-without-new-effects.md#limits)). An unconnected pin is the effect's world origin, never the owner, so wire Owner Matrix, a hit position or a captured value into it. An **Effect node** plays its own effect's LOD: its row is only on or off per tier, and the rows inside it are shown but edited in its effect file.

Every change is one undo step. A new draw or card draws at every tier and distance.

Changing the distances keeps each row on the same distances: adding a nearer LOD shifts the others, removing an LOD removes it from the rows that used it, and a tier left with no LOD draws its checked rows at every distance again.

### Fade at a LOD border {#lod-fade}

When a camera crosses a LOD border, a draw that turns off or on there can fade instead of popping. Add a **LOD Fade** node to the draw's Render Graph and multiply your opacity (or size) by its **Fade**:

- **Fade** is 1 when the draw is fully shown. Coming in it rises from 0 to 1 over the Transition time; going out it falls from 1 to 0, and the draw keeps drawing (and building) until it reaches 0.
- **Progress** goes from 0 to 1 through the window, and is 1 outside one. **Direction** is +1 coming in, −1 going out, 0 when not switching.
- Only draws that change at that border take part; draws on at both sides are untouched. Going back across the border inside the window reverses from where the fade is.
- A **Procedural Material** can read it instead, with its [LOD Fade operation](procedural-resources.md#lod-fade): cheaper with several views, because the particles are evaluated once for all of them.
- An **Engine Material** can read it too: see [Read LOD Fade in your own material](#lod-fade-material).
- A draw that reads LOD Fade in neither place switches at once, as before. A quality tier change always switches at once.
- Only drawing changes: the simulation is the same, so a draw coming in already has its particles.
- One value per draw and frame: with several cameras (split screen), the draw uses the camera that shows it most.

The engines differ in how far this is done today: see [In the engines](#in-the-engines).

#### Read LOD Fade in your own material {#lod-fade-material}

LIBERA FX ships a helper per engine. It gives **fade** (1 = fully shown), **progress** and **direction** of the draw being rendered, in the view it is rendered in. A draw whose material uses the helper keeps drawing through the transition; other materials cost nothing.

- **Unreal:** the material function **MF_LiberaLodFade** (plugin content, *Materials*). It reads Custom Primitive Data lanes 33 to 35, so do not use those lanes for your own data in the same material.
- **Unity:** give the shader a hidden Vector property `_LiberaLodFade` with default (0, 0, 0, 0), include `Runtime/LiberaParams/LodFade.hlsl` and call `LiberaLodFade(_LiberaLodFade)`. In Shader Graph, add a Vector4 property whose reference name is `_LiberaLodFade` and connect it to the sub graph **LodFade** (*Create Node › LIBERA FX*).
- **Godot:** `#include "res://addons/liberafx/shaders/params/lodfade.gdshaderinc"` and call `LiberaLodFade()` in `fragment()` (`.x` is the fade). Every instance drawn with such a shader takes a place in Godot's buffer for instance uniforms.

Under a render target and on decals the helper returns fully shown.

## Budget (optional) {#budget}

By default there is **no budget**: every effect runs and draws, as in any other VFX tool. A project that wants LIBERA FX to keep effects within limits sets numbers in its platform profile (see [Scalability](scalability.md#budget)); without numbers nothing is ranked, hidden or stopped and nothing costs anything.

The **Budget** section of this page holds the effect's side:

- **Budget group**: one of the project's groups (**Settings ▸ Quality and LOD ▸ Budget groups**, for example `Ambient`, `Combat`), or none (only the game-wide limits apply).
- **Priority** (-1000000 to 1000000, default 0): higher is kept longer. The game can override it per instance.
- **When over budget**: **Hide** (keeps simulating, draws nothing), **Stop** (stops like a [Stop](#when-off) row: particles and spawns end, it comes back empty) or **Never** (always kept, still counted).

While a limit is exceeded, the shared effect world reduces the least significant instances: lower priority first, then farther from the nearest camera, then the younger ones. The same situation always gives the same choice. A reduced instance comes back after at least 0.5 seconds, once it fits again (under 90 % of a particle limit). When the game removes the budget, every reduced instance runs again at once.

A hidden instance builds no render data at all, as a card no camera draws (it is listed as `off (quality/LOD)`); it only keeps simulating. The distance is measured from the game cameras (Unreal player cameras, Unity game cameras, Godot the viewport camera); editor viewports are not views, so in the editor every instance counts as distance 0 and only priority and age decide.

To see why an effect disappeared, open the Preview panel's **Statistics** card, enter a runtime profile (`.lfxprofile`) in **Budget profile** and press **Measure**: it plays the effect under that budget and lists how many frames it ran, was hidden or stopped, from when, and the limit it is over (for example `group Ambient cpuParticles (812 of 500)`), with the world's and its group's use against their limits. Without a profile the card only lists the effect's settings and costs (every limit is unlimited). In a game, `libera_spawnable_host_budget`, `libera_effect_world_budget_usage` and `libera_effect_world_budget_group_usage` give the same answers.

## Project presets {#project-presets}

Edit them in **Settings ▸ Quality and LOD**. The project settings (project.lfxsettings, see [project settings](editor-reference.md)) hold the tier names, which tiers are used, the default tier (used while the game passes no tier and its profile names none; it is saved into each effect when it compiles) and the **LOD presets** (a name and its distances). An effect stores the preset's id and a copy of its distances; it picks up a changed preset the next time it compiles. If the project no longer has the preset, the copy is used and the compile says so. A row in an LOD that no longer exists drops it, also with a note.

There is no fixed number of bands; 64 per tier is only a check against broken files.

## Preview a distance

Next to the timeline's **Quality** selector, **LOD distance** previews the bands at a fixed camera distance in metres in every connected engine (Unreal, Unity and Godot). **Auto** uses each camera's own distance to the effect. The engine goes back to Auto when the editor disconnects.

## In the engines {#in-the-engines}

| Engine | How each view draws its own band |
|---|---|
| Unreal | Every scene view (split screen, scene captures) hides the cards its band does not draw. |
| Unity | Every rendering camera checks its band before it submits a limited card. |
| Godot | A range of visual layers is reserved: project settings `libera_fx/lod/first_view_layer` (default 13) and `libera_fx/lod/view_layer_count` (default 8), so layers 13 to 20. The current camera of the root viewport and of each SubViewport keeps one of them in its cull mask; a limited card, ribbon or decal is on the layers of the cameras that draw it. One camera per reserved layer; the range must stay within layers 1 to 20, because LIBERA uses layers 21 to 32 for render targets and Render Views. |

A sprite, model or metaball card (CPU or GPU) that is off at the current tier, or that no camera's band draws, is not built at all that frame; the engines list it as `off (quality/LOD)` (see [Draws the engine did not draw](engine-integration.md#unseen-draws)). Decals are skipped the same way (Unreal CPU and GPU decals, Godot CPU decals, Unity decals), and so are GPU ribbons drawn with an Engine Material in Unreal. A ribbon (CPU or GPU) that no camera draws builds no strip, but its Trail history and topology keep running, so it comes back with its trail intact; a GPU ribbon still runs its Render Graph while physics links read its points. Unreal's built-in GPU strip is drawn per view, so a view that does not draw it costs nothing. Render Texture slot draws are built as before.

<a id="lod-fade-views"></a>
**LOD Fade with several views (split screen).** Each view reads its own LOD Fade: a draw fading out in one view while fully shown in another fades in the first and stays solid in the second.

- While every view that draws a card sees the same value (the normal case: no window running, or one view), the card is built once and shared, as before.
- While views disagree, the card is built once more for each other group of views that see the same value (at most 4 groups), and each copy is shown only to its group. This costs one more Render Graph evaluation and instance upload per extra group, only while a window runs (at most Transition seconds per border crossing).
- Unreal: CPU and GPU sprites, models, metaballs, CPU ribbons and GPU ribbons drawn with an Engine Material are built per group; the built-in GPU strip already runs its Render Graph per view. Unreal tells views apart by their view state; a Scene Capture that renders on demand has none, so turn on its **Always Persist Rendering State** to give it its own LOD Fade.
- Godot: CPU sprites, models, metaballs, ribbons and decals and GPU sprites, models, metaballs, ribbons and decals are built per group of cameras (one copy per group of camera layers; a GPU decal set is read back once more per group).
- Unity: GPU Render Graphs already run per camera and read that camera's value; CPU sprites, models, metaballs and ribbons and GPU ribbons are built per group of cameras.
- Decals in Unreal and Unity do not fade: engine decals cannot differ per view, so their Render Graph reads LOD Fade as 1 and they switch at once at the border. Godot decals fade per camera.
- A ribbon's extra copies reuse its points: the Trail history and topology run once, and only the strip (a GPU ribbon: its Render Graph on a copy of the built points) is made again with the other group's value.

In every engine, a card under a Render Texture target draws into the slot while any camera's band draws it: a slot is one texture for the whole scene, not one per camera.

Where an engine differs: [Engine differences](engine-differences.md).

## For AI clients

`libera_quality_lod` reads and edits the effect's hysteresis, transition (seconds), LOD distances and presets, and each row's membership (draws, cards and Spawnable Groups) and When off (`whenOff`: `hide` or `stop`), and its budget (action `budget`). `libera_quality_settings` reads and edits the project's tier names, default tier, LOD presets, LOD transition and budget groups. `libera_statistics` with `profilePath` (and `tier`) measures the effect under a profile's budget and says why it would be hidden or stopped.
