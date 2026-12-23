# Target renderers: what cannot be drawn is grey (#391)

Status: design, 2026-12-23. Nothing is built. The questions for the user are in §11.

A project checks the renderers its game uses: Unreal Deferred, Forward or Mobile, Unity URP or Built-in, Godot Forward+, Mobile or
Compatibility. A node that one of them cannot draw is grey in the graph, and so is every node that contains it. The reason is on the
node, in the Inspector and in the menu that adds nodes.

**Decided by the user (#391, 2026-12-23):** renderers are checked one by one below their engine; the list and what each can do
come from the definition on the engine's side, and an engine of one's own uses the same form; what all checked renderers can draw is
the measure; grey, not hidden; the parents are grey too, so that one can follow them down from the Effect Graph; the log also says it,
but the graph is the main place. An author whose game changes the renderer with a quality level checks every renderer that may occur;
the editor has no special case for quality (§6).

## 1. One source: the engine definition

| What exists | What it knows | Its part from now on |
| --- | --- | --- |
| `Editor/Assets/Engines/<engine>.json` (#97, #204), read by `EngineTargets`; an own engine adds a file in `<data root>/LiberaFx/Engines` | Id, bindings, axes, preview. It works with no engine connected | **The one source.** It gets `renderers` (§2) |
| `GraphSnapshot.TargetEngines` | Which engines an effect is made for | Stays. It narrows the project's checked renderers (§3) |
| `GpuBackendCapabilities` in the converter | Operations and resources of a GPU packet per backend; a compile gate | **Not a source.** It has no renderers. Its Unity and Godot lists leave out Fields, Point Sets and Scene Depth, although engine tests of these run there; `GpuProgramDelivery` therefore checks such programs against Unreal only. To be cleaned up in a request of its own |
| `docs/site/engine-differences.md`, EN and JA | Everything that differs, written by hand | The renderer table on it is **generated** from the definitions. Notes, and differences that do not depend on the renderer, stay written by hand |
| `EngineParityAuditTests` | ABI and formula checks between editor and Core | Unchanged. The new check follows `EngineCoordinateTests`, which already holds each adapter to its definition |
| Warnings in the plugins (Godot's import check for Compatibility, not landed; Unity's decal warning) | Their own sentences | They keep deciding by what the engine really has. Their sentences come from the same text keys, written to a small generated file per plugin; a check fails when it is out of date |

"On the engine's side" therefore means the engine's definition file, not a question to a running plugin: the graph must be right
without a connected engine, and a studio's engine needs no code for it.

## 2. The form

```json
"renderers": [
  { "id": "compatibility", "name": "Compatibility", "engineName": "gl_compatibility",
    "features": {
      "cpuSprites":     { "is": "yes", "from": "run", "check": "godot:real_graphics_render_smoke" },
      "gpuParticles":   { "is": "no",  "from": "run", "check": "godot:compatibility_smoke", "then": "leftOut" },
      "movingTextures": { "is": "no",  "from": "run", "then": "effectDoesNotStart" },
      "decals":         { "is": "unknown" }
    } } ]
```

- `is`: `yes`, `limited`, `no`, `unknown`. **A feature that is not listed is `unknown`.** So a new feature, or an engine of one's own
  with a short file, never claims something that nobody looked at.
- `from`: `run` (seen in the engine) or `code` (read in the plugin). `check` names the test, when there is one.
- `then`, for `no`: `leftOut` (the rest plays) or `effectDoesNotStart`. The second is far worse, and the text says so.
- `limited` and `no` can carry `why`, a text key; without it the general sentence is used: "Not drawn in Godot Compatibility."
- `engineName` is the engine's own name of the renderer, for the plugins and the tests.

**The features** are a closed list in one file (`Editor/Assets/EngineFeatures.json`): id, name key, link to the page. An engine file
with an unknown feature id is refused, and the error names the ids there are.

**Which node needs which feature** is stored in the node definition (`"needs": ["decals"]`), next to `places` (#121). What depends
on wiring or a setting is a rule in code (§4). A test fails for a renderer, fluid, texture or post process node without `needs`.

## 3. The project setting and the judgement

- The checked renderers are saved in `project.lfxsettings` as `targetRenderers`: `["Godot/forwardPlus", "Unity/urp"]`. A game uses
  the same renderers for all its effects, and the file already holds the owner name, the quality tiers and the globals.
- An effect is judged by the checked renderers whose engine is among **its** target engines.
- **A node is grey when at least one of those renderers says `no`.** There is no "lowest renderer": Unity Built-in lacks decals but
  has GPU particles, Godot Compatibility lacks GPU particles. The message names every renderer that says no.
- `unknown` is not grey. The Inspector lists it in words: "Not checked yet: Unreal Mobile". The settings show, for each renderer, how
  many features are not checked, before somebody relies on it.
- `limited` is not grey. The Inspector shows the note.
- An id that no definition knows (an engine file is missing on this PC) stays in the file and is shown as not installed.

## 4. Checks that need more than the node kind

| Rule | Reads | Feature |
| --- | --- | --- |
| **Moving Procedural Texture** | Any connected input on the texture, even one that never changes in practice; a Time step in its program; Scroll UV with a computed speed or a constant speed other than 0 | `movingTextures` |
| Still Procedural Texture | None of these. Godot's import makes a picture file | `stillTextures` |
| Procedural Material | Nothing: time, wired values and particle values are fine. Its Procedural Textures are judged by themselves | `proceduralMaterials` |
| What shows a fluid's texture | The wire from a fluid's output to a material or renderer | `fluids` |
| Soft particles | Depth Fade in the material, or **Soft distance** above 0 on a sprite without a material | `depthFade` |
| Render Target | The renderer's slot is not the screen; for models, ribbons and metaballs a feature of its own | `renderTargets`, `renderTargetModels` |
| Distortion | The effect uses the Distortion slot | `distortion` |
| Engine Material on a GPU Metaball or a GPU particle ribbon | A material is connected | `gpuSurfaceMaterials` |
| Scene Depth | **Collide Scene Depth** on the CPU, the Scene Depth operations inside a GPU Particle's program | `sceneDepth` |

**The rule for textures is Core's, not a second one.** `staticIdentity` (`Procedural/LbProceduralCache.h`) decides in the package, and
it asks `libera_procedural_pixel_uses_time`. The editor compiles each picture in the background already (`PictureProblems`, #357) and
loads the native library for the preview. It asks the same function there and adds "has a connected input". `constant` in the C ABI
must not be used for this without looking at the kind: models and materials have their own conditions.

A still texture has a file only when the import could make one: the project was saved, the import ran with a window, and **Inside the
effect** is off. The graph cannot know this; the import says it. The node is not grey, and its text for Compatibility says "plays from
the file that the import makes".

GPU particles whose operations live only inside a program, not as graph nodes, are judged as a whole: the GPU Particle node.

## 5. The table

✓ yes, △ limited, ✗ no, ? not known. **r** = run in the engine, **c** = read in the code. Unity HDRP is not listed (§11, question 4).

| Feature | Unreal Deferred | Unreal Forward | Unreal Mobile | Unity URP | Unity Built-in | Godot Forward+ | Godot Mobile | Godot Compatibility |
| --- | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: |
| `cpuSprites` | ✓ r | ? | ? | ✓ r | ✓ r | ✓ r | ✓ r | ✓ r |
| `cpuModels`, `cpuRibbons`, `cpuMetaballs` | ✓ r | ? | ? | ✓ r | ✓ r | ✓ r | ✓ r | ✓ r (1) |
| `gpuParticles` | ✓ r | ? | ✗ c (2) | ✓ r | ✓ r | ✓ r | ✓ r | ✗ r (3) |
| `fluids` | △ r (4) | ? | ✗ c (2) | ? | ✓ r | ✓ r | ✓ r | ✗ r (3) |
| `stillTextures` | ✓ r | ? | ? | ✓ c | ✓ r | ✓ r | ✓ r | ✓ r (5) |
| `movingTextures` | ✓ r | ? | ? | ✓ c | ✓ r | ✓ r | ✓ r | ✗ r (6) |
| `proceduralMaterials` | ✓ r | ? | ? | ✓ r | ✓ r | ✓ r | ✓ r | ✓ c (7) |
| `depthFade` | ✓ r | ? | ? | ✓ r (8) | ? | ✓ r | ✓ r | ? |
| `decals` | △ r (9) | ? | ? | △ r (8, 9) | ✗ c | △ r (9) | △ r (9) | ? (10) |
| `sceneDepth` | ✓ r | ? | ? | ? | ✓ r | ✓ r | ✓ r | ✗ c |
| `postProcess` | △ r (11) | ? | ? | ? | △ r | △ r | ✗ c | ✗ c |
| `renderTargets` | ✓ r | ? | ? | ✓ r | ✓ r | ✓ r | ✓ r | ? |
| `renderTargetModels` | △ r | ? | ? | ✓ r | ✓ r | ✓ r | △ r (12) | ? |
| `distortion` | ✓ r | ? | ? | ✓ r | ✓ r | ✓ r | ✗ c | ✗ c |
| `gpuSurfaceMaterials` | ? | ? | ✗ c (2) | ? | ? | △ r | △ r | ✗ r (3) |

1. The 113 samples were started there, and `real_graphics_render_smoke` runs there. That is not a comparison of every picture.
2. The runtime refuses below Shader Model 5 (`LiberaGpuEffectRuntime.cpp`). A phone that offers SM5 is not covered by this cell.
3. Today the whole effect does not start. With `fix/godot-decal-and-compatibility` (f7a87be57, not landed) the part is left out and the
   rest plays. The cell is `no` in both cases; `then` changes with that branch.
4. Drawn after tone mapping; the 2D surface is not hidden behind objects.
5. With `feat/godot-cpu-pictures`, not landed. Before it a still texture has no file in Compatibility, and the cell is `no`. 55 of the 65
   samples that did not start do start with a placeholder file for each still texture.
6. The whole effect does not start. 10 of the 65 samples have a moving texture.
7. Materials with time or wired values were not run there.
8. Needs a setting of the URP asset or its renderer (§6): Depth Texture for soft particles, the Decal feature for decals.
9. Differences in Max angle, colour and material are on the engine differences page.
10. Our plugin creates Godot's own Decal node and has no check for the renderer. No test ran in Compatibility. Godot 4.8's documentation
    contradicts itself: the Decal class says "not Compatibility", the page about renderers says supported, 8 per surface. To be run.
11. Radial blur has not been looked at in a picture.
12. Signed values and the depth test need Forward+.

**What the table shows:** Unreal Forward and Mobile are almost entirely unknown: no test was found that runs with them. Checking them says
little until the tests have run there once. The cells were filled from the page, the test lists and the code. Request 1 goes through
each `r` again and names its test; a cell for which no test can be named becomes `c` or `?`.

## 6. Quality levels, fallbacks and settings the editor cannot see

### Can a quality level change the renderer?

| Engine | Answer | Where it says so |
| --- | --- | --- |
| Unity | **Yes.** Each quality level can have a render pipeline asset of its own; without one the default asset counts, and without that the Built-in pipeline. The assets can have different renderers, features, Depth Texture and HDR | Manual "Activating URP, HDRP, or a custom render pipeline"; `QualitySettings.renderPipeline`, `GraphicsSettings.currentRenderPipeline`; URP source |
| Godot | **No quality levels, but other ways.** The method can be overridden per platform: `rendering_method.mobile` (default `mobile`) and `rendering_method.web` (default `gl_compatibility`). A computer without Vulkan, Direct3D 12 or Metal **falls back to Compatibility**; `fallback_to_opengl3` is on by default. `--rendering-method` changes it too | `ProjectSettings` and "Renderers" in the 4.8 documentation |
| Unreal | **No, confirmed.** `r.ForwardShading` and `r.Mobile.ShadingPath` are read-only console variables, their project settings need a restart, and `BaseScalability.ini` does not set them. The value can differ per target platform | UE 5.9 source: `RenderUtils.cpp`, `ConsoleManager.cpp`, `RendererSettings.h`, `BaseScalability.ini` |

The rule for the author is one sentence in the settings: **check every renderer that may occur**, on every platform and quality level.

- Godot: beside Forward+ and Mobile the settings say that old computers fall back to Compatibility unless the project switches that off.
- Unity: one entry "URP". Forward, Forward+, Deferred and Deferred+ are modes inside it, and our runtime does not ask for them. If the
  engine tests find a difference, the entry is divided. The same holds for Mobile in Unreal, which has a forward and a deferred path.

### What the plugin can find out

| | At import | Only at play |
| --- | --- | --- |
| **Unity** | Every quality level with its name and pipeline asset (`QualitySettings.names`, `GetRenderPipelineAssetAt`), the levels a platform uses (`GetActiveQualityLevelsForPlatform`, editor only); from the URP asset Depth Texture, HDR and the list of renderers; from each renderer its features: Decal, and our Post Process feature | A camera with its own renderer or Depth Texture setting; a script that changes the pipeline; what the device supports |
| **Godot** | The method, its overrides for mobile and web, whether the fallback is on | Whether a computer really fell back, or the command line changed the method (`RenderingServer.get_current_rendering_method`); whether the camera's Compositor has our effects |
| **Unreal** | Forward Shading, the mobile shading path and DBuffer from the project settings; values set per platform must be read from that platform's configuration | The real feature level (`GMaxRHIFeatureLevel`), the values a player's quality level sets |

- **Unity's import looks at all quality levels** and says it once per effect, with the names: "Fire: soft particles do not fade in the
  quality levels *Low* and *Medium*: Depth Texture is off in their URP asset." The first half is the editor's sentence for `depthFade`,
  the second belongs to the plugin, because only it knows the setting. Levels that no build platform uses are left out.
- A camera can switch Depth Texture on by itself. The text therefore ends with "unless the camera switches it on".
- **A changed setting imports nothing again.** The same check therefore also runs when a build starts, once for all effects. Without this
  the warning would be missing exactly when somebody adds a "Low" level later.
- **Godot's fallback is not a warning at import.** It is on in every new project, so every effect with GPU particles would warn. The import
  warns for the method and its two overrides. At play, a real fallback is reported once with what is left out.
- At play each engine warns once per effect and reason, as today.

### LIBERA FX's own quality and LOD settings

Does a draw that is off at the Low tier still count for a renderer that is used only there? **In the first version yes: it stays grey.**

- LIBERA FX does not know which tier goes with which renderer. The game passes the tier, and no engine reads its own quality level
  (#146). Leaving the draw out would be a guess, and a wrong guess hides a real gap.
- "Off" is not always enough. A part that is off with **Hide** is still in the effect, and a moving texture in Compatibility stops
  the whole effect at the start. Whether a draw that is off prevents this has not been checked.
- LOD never counts: the distance has nothing to do with the renderer.

A later step is possible without changing what is saved now: the project says next to a renderer "used at the tiers …", and a draw that
is off at all of them is not grey for it. The text on the card can help before that: "Off at Low" is shown next to the reason.

## 7. The look

How a card can look today:

| State | Look today |
| --- | --- |
| Error, or a node that is not usable here (#121) | **Red border**, the text in the tooltip, Inspector and Problems. Owners get it too, with the number |
| Missing node type (#117) | A **framed line in the signal colour (orange)** in the card with the type's name; the border is not changed |
| Selected | Border in the accent colour |
| Muted in the preview | Only the pressed button in the header; the card is not dimmed |
| Cannot be added here (catalog) | The entry at **40 % opacity** |
| A disabled node | No such state was found on the card |

So transparency already means "not possible here", and no node is grey yet. The new look:

- **Header and body in a flat neutral grey** (new colour `NodeNotDrawn` in every colour scheme, with enough contrast for the text). No
  transparency: text, pins and wires keep their strength, because the node can still be edited and works in the other renderers.
- **A small mark** at the left of the title: a screen with a line through it. Colour alone is not enough for a colour-blind user, or in
  a colour scheme that is grey itself.
- **Red wins.** The border belongs to errors and the selection, and grey never touches it. A grey node with an error has both.
- **The tooltip and the Inspector:** "Not drawn in **Godot Compatibility**, **Unity Built-in**", then what happens there: "The other
  parts of the effect play" or "**The whole effect does not start there**", then what to do, if there is something ("Use a texture
  without time or connected inputs").
- **Parents:** the same grey and mark, with the **number** of nodes inside. A click on the mark opens the graph of the first one and
  selects it; the next click goes to the next. An owner that is grey itself shows its own reason first.
- **Hidden containers** (World and Local layers, a particle's Constraint and Topology graphs) have no card. Their tile in the overview or
  on the particle carries the mark and the number.
- **Effect nodes:** the linked effect is judged too. The jump opens its file.
- **Menus and the catalog:** the entry keeps its full strength, has the mark and names the renderers. It can be added: a project may
  use such an effect only on strong devices.
- The Problems window has a section of its own, "Not drawn everywhere". It does not count as an error.

## 8. Cost while editing

`RefreshTypeDiagnostics` runs after an edit. It already walks the graphs below the open level for places and for missing assets.

- **Nothing checked: one comparison, no walk.** This is every project after the update.
- Otherwise one walk that gives, per graph, the number and the first path. The result is kept per `GraphSnapshot` object. Snapshots are
  records, so a child graph that was not edited should come back as the same object and cost one lookup. Request 3 must first check
  that this holds for every kind of owner.
- The needs of a node kind and the answer of the checked renderers are combined once, when the settings change: per node one lookup.
- The texture rule runs in the background with the existing picture check, which keeps its result per picture. Until the answer is
  there the node keeps its last state, so nothing flickers.
- Only cards whose state changed are told.
- Check: the largest bundled sample, and a made graph with 2,000 nodes in 5 levels. Measured is the time of one refresh with and without
  checked renderers. Goal: at most 5 % more, and nothing measurable when nothing is checked. The numbers are taken in a quiet window.

## 9. Everywhere else

- **Export and preview:** never refused. The export writes one line per renderer into its result: "Godot Compatibility: 3 nodes are not
  drawn, the effect does not start". The preview in the editor draws everything as before.
- **Log:** one line when an effect is opened and one at export, not one per edit.
- **Engine import, build and play:** §6. The plugin has the last word, because only it knows the settings, the device and whether a
  picture file was made.
- **Converter command line:** the same lines; `--target-renderers` for a build machine without a project settings file.
- **MCP:** read and set the project's renderers; the node type list says `notDrawnIn`; a graph query returns the grey nodes with their
  paths and reasons.
- **Docs, EN and JA:** the setting, the generated table, a part on the page about an engine of one's own; the node reference shows what a
  node needs.
- **Format:** optional fields only: `renderers` in the engine definition, `targetRenderers` in the project settings, `needs` in node
  definitions. The package does not change.

**The check against drift.** (a) Without an engine: each `check` names a test that exists and that runs with this renderer
(`smokes.json` lists the renderers already; `verifications.json` mentions the pipeline only in comments and gets a field), and the
generated files are up to date. (b) In the engine: one test per renderer plays one small effect per feature and compares: `yes` and
`limited` must draw, `no` must do what `then` says. It fails in both directions, so a gap that somebody closes is noticed.

## 10. Requests

| | Content | Leaves behind |
| --- | --- | --- |
| **1** | `renderers` in the three definitions, the feature list, `needs`, their readers and checks, the generated table on the page | The table as data; nothing changes in the editor |
| **2** | The project setting, its place in the settings, MCP read and set | The choice is saved, with the number of features not checked |
| **3** | The judgement (kinds first), grey card, mark, tooltip, Inspector, parents with number and jump, colour in every scheme, cost test | The main part |
| **4** | The rules of §4, with Core's answer for textures | Moving and still textures are told apart |
| **5** | Catalog, menus, Problems section, log, export, converter, MCP results | |
| **6** | The plugins: shared sentences; Unity's look at all quality levels at import and build; Godot's overrides and real fallback; Unreal's project settings | The gaps that depend on a setting are named |
| **7** | One engine test per renderer. First Godot (three renderers in one build), then Unity Built-in and URP, then Unreal Forward and Mobile | The question marks in §5 disappear |

1 waits for the two Godot branches (notes 3 and 5), or its cells are changed when they land. 3 touches the same card as other editor
work and should be alone in the queue. 7 is where the engines are needed and takes most of the machine time.

## 11. Questions for the user

1. **Which renderers are checked at first?** Recommended: none in a project that exists. Then nothing is grey, and nothing looks different
   after the update. The settings and the Target engines card say "No renderers chosen: nothing is checked", with a button. A **new**
   project starts with the usual one of each engine: Unreal Deferred, Unity URP, Godot Forward+.
2. **May an effect have an exception?** The setting is for the whole project, as decided, and the effect's target engines narrow it. An
   effect made only for PC is still grey when Mobile is checked. Recommended: no exception at first; add one when it disturbs.
3. **Is something that is not known shown on the card too?** Recommended: no, only in the Inspector and as a number in the settings. With
   Unreal Mobile checked nearly every card would have a question mark today, and the grey would no longer stand out.
4. **Unity HDRP in the list?** Recommended: no. The docs say that it is not a target. Listed with question marks it would look
   like a promise.
5. **Can a grey node still be added from the menu?** Recommended: yes, with the mark and the reason. Blocking it would get in the way of
   effects that use it only on strong devices.
6. **A draw that is off at a low quality tier: grey or not?** Recommended: grey in the first version (§6). Later the project can
   say which tiers a renderer is used at.
