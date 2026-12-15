---
title: Quality and LOD
---

[Home](index.md) · [Draw order](draw-order.md) · [Quality and platform limits](scalability.md)

# Quality and LOD

> **Audience:** Effect Artists & Designers — choose which renderers of an effect draw at each quality tier and camera distance. Programmers: the game passes the quality tier (see [Quality and platform limits](scalability.md#provide-the-quality-tier)).

Two things decide whether a renderer card draws:

- **Quality tier.** The game passes it (0 Low, 1 Medium, 2 High, 3 Ultra, 4 Cinematic; the project can rename the five slots and mark which it uses). LIBERA FX never reads the engine's own quality setting.
- **LOD band.** Each camera measures its distance to the effect (the owner of the effect, or of each Spawnable instance) and picks a band. Two cameras at different distances can draw the same effect differently in the same frame: the simulation is shared and never changes, only what each camera draws.

At the same tier and band, the result is identical every time.

## Edit it

On the document's cards, open **Draw Order › Quality and LOD** (or the **Quality and LOD →** button on the Draw Order screen). The page has one block per scope: the effect, then each Spawnable Group.

1. **Hysteresis** — how far past a border (percent of the border distance, 0 to 50) a camera must move before it changes band, so draws do not flicker at the border. Default 10 %.
2. **Bands per tier** — for each tier the project uses, pick a project **LOD preset** or **Custom** and type the borders in metres, for example `20, 60`. Band 1 is nearer than 20 m, band 2 nearer than 60 m. Farther than the last border, only cards checked **All** draw. Choosing Custom on a preset tier keeps its distances so you can change them.
3. **Cards** — one row per renderer card (Draw Stack order), one cell per tier. **All** = every distance. Check bands to draw only in them. Nothing checked = the card does not draw at that tier.

Every change is one undo step. A new card draws at every tier and distance.

Changing the bands keeps each card on the same distances: adding a nearer band shifts the others, removing a band removes it from the cards that used it.

## Project presets {#project-presets}

Edit them in **Settings ▸ Quality and LOD**. The project settings (project.lfxsettings, see [project settings](editor-reference.md)) hold the tier names, which tiers are used, the default tier (used while the game passes no tier and its profile names none; it is saved into each effect when it compiles) and the **LOD presets** (a name and its distances). An effect stores the preset's id and a copy of its distances; it picks up a changed preset the next time it compiles. If the project no longer has the preset, the copy is used and the compile says so. Memberships in a band that no longer exists are dropped, also with a note.

There is no fixed number of bands; 64 per tier is only a check against broken files.

## Preview a distance

Next to the timeline's **Quality** selector, **LOD distance** previews the bands at a fixed camera distance in metres in every connected engine (Unreal, Unity and Godot). **Auto** uses each camera's own distance to the effect. The engine goes back to Auto when the editor disconnects.

## In the engines

| Engine | How each view draws its own band |
|---|---|
| Unreal | Every scene view (split screen, scene captures) hides the cards its band does not draw. |
| Unity | Every rendering camera checks its band before it submits a limited card. |
| Godot | A range of visual layers is reserved: project settings `libera_fx/lod/first_view_layer` (default 13) and `libera_fx/lod/view_layer_count` (default 8), so layers 13 to 20. The current camera of the root viewport and of each SubViewport keeps one of them in its cull mask; a limited card, ribbon or decal is on the layers of the cameras that draw it. One camera per reserved layer; the range must stay within layers 1 to 20, because LIBERA uses layers 21 to 32 for render targets and Render Views. |

In every engine, a card under a Render Texture target draws into the slot while any camera's band draws it: a slot is one texture for the whole scene, not one per camera.

Where an engine differs: [Engine differences](engine-differences.md).

## For AI clients

`libera_quality_lod` reads and edits a scope's hysteresis, bands, presets and each card's membership. `libera_quality_settings` reads and edits the project's tier names, default tier and LOD presets.
