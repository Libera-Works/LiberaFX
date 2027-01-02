# Target renderers: what cannot be drawn is grey (#391)

Status: design, 2026-12-23. Requests 1 to 5, 7 and 11 of §10 are built. The questions for the user are in §11.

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
| ~~`GpuBackendCapabilities` in the converter~~ | Operations and resources of a GPU packet per engine, written by hand | **Removed** (#392). It had no renderers, and its Unity and Godot lists left out Fields, Point Sets and Scene Depth, which run there. Every engine runs one generated interpreter, so there is nothing to list per engine ([gpu-backends.md](../gpu-backends.md)) |
| `docs/site/engine-differences.md`, EN and JA | Everything that differs | Both tables on it are **generated** by `Tools/Write-RendererTable.py`: the renderer table from the definitions, the other from `docs/site/_data/engine-differences.json`. The notes stay written by hand |
| `EngineParityAuditTests` | ABI and formula checks between editor and Core | Unchanged. The new check follows `EngineCoordinateTests`, which already holds each adapter to its definition |
| Warnings in the plugins (Godot's import check for Compatibility; Unity's decal warning) | Their own sentences | They keep deciding by what the engine really has. Their sentences come from the same text keys, written to a small generated file per plugin; a check fails when it is out of date |

"On the engine's side" therefore means the engine's definition file, not a question to a running plugin: the graph must be right
without a connected engine, and a studio's engine needs no code for it.

## 2. The form

```json
"renderers": [
  { "id": "compatibility", "name": "Compatibility", "engineName": "gl_compatibility", "featureLevel": 1,
    "features": {
      "cpuSprites":     { "is": "yes", "from": "run", "check": "godot:real_graphics_render_smoke" },
      "gpuParticles":   { "is": "no",  "from": "run", "check": "godot:compatibility_smoke", "then": "leftOut" },
      "movingTextures": { "is": "no",  "from": "run", "then": "leftOut" },
      "decals":         { "is": "unknown" }
    } } ]
```

- `is`: `yes`, `limited`, `no`, `unknown`. **A feature that is not listed is `unknown`.** So a new feature, or an engine of one's own
  with a short file, never claims something that nobody looked at.
- `from`: `run` (seen in the engine) or `code` (read in the plugin). `check` names the test, when there is one.
- `then`, for `no`: `leftOut` (the rest plays) or `effectDoesNotStart`. The second is far worse, and the text says so. No engine of ours has it since #645.
- `why` is a text key, or the sentence itself in an engine file of one's own. `yes` can have one too, for a setting that the game must
  switch on. Without it the general sentence is used: "Not drawn in Godot Compatibility."
- `engineName` is the engine's own name of the renderer, for the plugins and the tests.
- `featureLevel` is required: 1 minimal, 2 reduced, 3 full (§12). It groups renderers; it never says what one can draw.
- `usual` (optional, at most one of an engine): a new project starts with this renderer checked. `note` (optional): a sentence or text key
  that the settings show beside it, as Godot's fallback to Compatibility.
- **`renderers` is required, with at least one entry.** Number and names come only from here: no code of the editor, converter or Core
  knows a renderer such as Deferred or Forward (§13).

**The features** are a closed list in one file (`Editor/Assets/Engines/EngineFeatures.json`): id, name key, link to the page. An engine file
with an unknown feature id is refused, and the error names the ids there are.

**Which node needs which feature** is stored in the node definition (`"needs": ["decals"]`), next to `places` (#121). What depends
on wiring or a setting is a rule in code (§4). A test fails for a renderer, fluid, texture or post process node without `needs`.

## 3. The project setting and the judgement

- The checked renderers are saved in `project.lfxsettings` as `targetRenderers`: `[{ "id": "Godot/mobile", "featureLevel": 1 }, { "id": "Unity/urp" }]`.
  The level is there only when the project chose another one than the definition. A game uses
  the same renderers for all its effects, and the file already holds the owner name, the quality tiers and the globals.
- An effect is judged by the checked renderers whose engine is among **its** target engines.
- **A node is grey when at least one of those renderers says `no`.** There is no "lowest renderer": Unity Built-in lacks decals but
  has GPU particles, Godot Compatibility lacks GPU particles. The message names every renderer that says no.
- `unknown` is not grey. The Inspector lists it in words: "Not checked yet: Unreal Mobile". The settings show, for each renderer, how
  many features are not checked, before somebody relies on it.
- `limited` is not grey. The Inspector shows the note.
- An id that no definition knows (an engine file is missing on this PC) stays in the file and is shown as not installed.
- **What counts as a new project:** a Project settings file that is named and does not exist yet. The local default file does not count: a
  user without one simply never saved a project setting, and nothing may turn grey for them after an update.
- No node definition, rule or shared sentence names an engine or a renderer; only the engine definitions do. `--engine-renderers` checks it.

## 4. Checks that need more than the node kind

| Rule | Reads | Feature |
| --- | --- | --- |
| **Moving Procedural Texture** | Any connected input on the texture, even one that never changes in practice; a Time step in its program; Scroll UV with a computed speed or a constant speed other than 0 | `movingTextures` |
| Still Procedural Texture | None of these. Godot's import makes a picture file | `stillTextures` |
| Procedural Material | Nothing: time, wired values and particle values are fine. Its Procedural Textures are judged by themselves | `proceduralMaterials` |
| What shows a fluid's texture | The wire from a fluid's output to a material or renderer | `fluids` |
| Soft particles | Depth Fade in the material | `depthFade` |
| Render Target | The renderer's slot is not the screen; for models, ribbons and metaballs a feature of its own | `renderTargets`, `renderTargetModels` |
| Distortion | The effect uses the Distortion slot | `distortion` |
| Engine Material on a GPU Metaball or a GPU particle ribbon | A material is connected | `gpuSurfaceMaterials` |
| Engine Material on a Decal | A Fluid 2D's texture is connected to it | `decalFluidTextures` |
| Scene Depth | **Collide Scene Depth** on the CPU, the Scene Depth operations inside a GPU Particle's program | `sceneDepth` |

**The rule for textures is Core's, not a second one.** `staticIdentity` (`Procedural/LbProceduralCache.h`) decides in the package, and
it asks `libera_procedural_pixel_uses_time`. The editor compiles each picture in the background already (`PictureProblems`, #357) and
loads the native library for the preview. It asks the same function there and adds "has a connected input". `constant` in the C ABI
must not be used for this without looking at the kind: models and materials have their own conditions.

A still texture has a file only when the import could make one: the project was saved, the import ran with a window, and **Inside the
effect** is off. The graph cannot know this; the import says it. The node is not grey, and its text for Compatibility says "plays from
the file that the import makes".

**Built (request 4):** `RendererNeeds` holds the rules, `TextureMotion` Core's answers, `RendererNeedsScope` what a node needs from outside its
graph (the material on a pin of the particle, the fluids of the effect). What is inside a graph is kept for its object *and* that scope,
because one graph object can stand in two owners. A texture that was edited keeps its last answer until Core has given the new one, so a
card does not flicker. Without the native library a texture without wires counts as still.

GPU particles whose operations live only inside a program, not as graph nodes, are judged as a whole: the GPU Particle node.

## 5. The table

The table is the state of 2026-12-23, before the runs of §16, and shows why they were needed. The engine definitions are ahead of it: every
cell that had a **?** has its answer there, and the page about the engine differences is made from them.

✓ yes, △ limited, ✗ no, ? not known. **r** = run in the engine, **c** = read in the code. Unity HDRP is out of scope (§11, question 4).

| Feature | Unreal Deferred | Unreal Forward | Unreal Mobile | Unity URP | Unity Built-in | Godot Forward+ | Godot Mobile | Godot Compatibility |
| --- | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: |
| `cpuSprites`, `cpuModels`, `cpuRibbons` | ✓ r | ? | ? | ✓ r | ✓ r | ✓ r | ✓ r | ✓ r (1) |
| `cpuMetaballs` | ✓ r | ? | ? | ✓ r | ✓ r | ✓ r | ✓ r | ✓ r |
| `gpuParticles` | ✓ r | ? | ✗ c (2) | ✓ r | ✓ r | ✓ r | ✓ r | ✗ r (3) |
| `gpuSurfaceMaterials` | ✓ r | ? | ✗ c (2) | ? | ✓ r | △ r | △ r | ✗ c (3) |
| `fluids` | △ r (4) | ? | ✗ c (2) | ? | ✓ r | ✓ r | ✓ r | ✗ r (3) |
| `stillTextures` | ✓ r | ? | ? | ✓ c | ✓ r | ✓ r | ✓ r | ✓ r (5) |
| `movingTextures` | ✓ r | ? | ? | ✓ c | ✓ r | ✓ r | ✓ r | ✗ c (6) |
| `proceduralMaterials` | ✓ r | ? | ? | ✓ r | ✓ r | ✓ r | ✓ r | ✓ c (7) |
| `depthFade` | ✓ r | ? | ? | ✓ r (8) | ? | ✓ r | ✓ r | ? |
| `decals` | △ r (9) | ? (13) | ? (13) | △ r (8, 9) | ✗ c | △ r (9) | △ r (9) | ? (10) |
| `decalFluidTextures` | ✓ r | ? | ✗ c (2) | ✓ r | ✗ c | ✗ r (16) | ✗ r (16) | ✗ c (16) |
| `lights` (15) | ✗ c | ✗ c | ✗ c | ✗ c | ✗ c | △ r | △ r | △ r |
| `sceneDepth` | ✓ r | ? | ✗ c (14) | ? | ✓ r | ✓ r | ✓ r | ✗ c |
| `postProcess` | ✓ r | ? | ? | ? | △ r (11) | △ r (11) | ✗ c | ✗ c |
| `renderTargets` | ✓ r | ? | ✗ c (14) | ✓ r | ✓ r | ✓ r | ✓ r | ? |
| `renderTargetModels` | △ r | ? | ✗ c (14) | ✓ r | ✓ r | ✓ r | △ r (12) | ? |
| `distortion` | ✓ r | ? | ✗ c (14) | ✓ r (8) | ✓ r | ✓ r | ✗ r | ✗ c |

1. `real_graphics_render_smoke` draws a CPU sprite, a ribbon and models there. That is not a comparison of every picture.
2. The plugin leaves the part out below Shader Model 5 and the rest plays (§16); before, the whole effect failed. A phone that offers SM5
   is not covered by this cell.
3. The part is left out and the rest plays (`compatibility_smoke`). For a material on a GPU surface this follows from the missing particles.
4. Drawn after tone mapping; the 2D surface is not hidden behind objects.
5. From the file that the import makes (`texture_assets_smoke` plays an effect in a Compatibility project).
6. The whole effect did not start until #645. Now the picture alone is left out (§16).
7. Materials with time or wired values were not run there.
8. Needs a setting of the URP asset or its renderer (§6): Depth Texture for soft particles, the Decal feature for decals, our Post
   Process feature for distortion.
9. Differences in Max angle, colour and material are on the engine differences page.
10. Our plugin creates Godot's own Decal node and has no check for the renderer. No test ran in Compatibility. Godot 4.8's documentation
    contradicts itself: the Decal class says "not Compatibility", the page about renderers says supported, 8 per surface. To be run.
11. Unity Built-in and Godot: the bloom change has no effect.
12. Signed values and the depth test need Forward+.
13. Our decals are the engine's decal component with a material that sets Base Color and Opacity. What Forward and Mobile do with it is
    the engine's matter and depends on the project's DBuffer setting. It was run since: they show in both (§16).
14. Our plugin takes the scene depth in `PostRenderBasePassDeferred_RenderThread` and draws the slots and the distortion in
    `PrePostProcessPass_RenderThread`. Unreal's mobile renderer calls neither; it has hooks of its own (`…Mobile_RenderThread`), which we
    use for the places of the radial blur only (#556). Both are called by the desktop renderer with Forward Shading too, and everything
    works there. Post Process is a material of the engine (#526), so Mobile shows it.
15. Stage 1 of the Light Renderer ([light-renderer.md](light-renderer.md)): Godot makes a Fake Light as an engine light; Unity and
    Unreal leave the card out. Each later stage changes its cells.
16. A Godot decal runs no shader, and Godot copies a decal's textures into an 8-bit atlas when they are set. A texture that a compute
    shader writes is not copied again. The player leaves the fluid's texture out and warns once (#428).

**What the table shows:** Unreal Forward and Mobile were almost entirely unknown: no test ran with them. Each `r` names its test in the
definition file.

**What our own code reads of the scene** (searched in the code, the shaders and the expressions inside the shipped Unreal materials,
2026-12-23): scene depth and scene colour, in all three engines. Nothing reads the GBuffer: no normals, base colour, roughness or custom
depth. Of our materials only the Alpha and Additive ones read the scene, and only its depth. So no feature of the table is missing in
Forward because of a GBuffer. A user's own material can need it (§14).

What a run in Unreal Forward or Mobile needs is in §16.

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

- **Built.** One Core function, `readPackageNeeds` (`libera_package_read_needs`), says what a
  package needs at a renderer's Feature Level; the plugins only compare it with their settings. `--package-needs` holds it against the
  editor's rules for every sample. The words are the editor's (`EngineFeature.*`, `EngineWhy.*`), and `--engine-renderers` compares them
  with the plugin's text, so no file is generated for them.
- Unity says it after the import (`OnPostprocessAllAssets`), not in the importer: at the first import of a project the pipeline assets can
  come later than the effects, and every level would look like Built-in.
- **Godot's Web override** is Compatibility in every new project. It counts only when the project has an export preset for Web.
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

Does a draw that is off at the Low tier still count for a renderer that is used only there? **Yes, it stays grey.** (user, 2026-12-23)

- LIBERA FX does not know which tier goes with which renderer. The game passes the tier, and no engine reads its own quality level
  (#146). Leaving the draw out would be a guess, and a wrong guess hides a real gap.
- "Off" is not always enough. A part that is off with **Hide** is still in the effect, and a moving texture in Compatibility stops
  the whole effect at the start. Whether a draw that is off prevents this has not been checked.
- LOD never counts: the distance has nothing to do with the renderer.

A later step is possible without changing what is saved now: the project says next to a renderer "used at the tiers …", and a draw that
is off at all of them is not grey for it. Until then the drop-down of §15 shows which nodes a quality level leaves out.

## 7. The look

Accepted by the user on 2026-12-23, from pictures of the built cards: the grey card and the grey parent with its number.

How a card could look before:

| State | Look |
| --- | --- |
| Error, or a node that is not usable here (#121) | **Red border**, the text in the tooltip, Inspector and Problems. Owners get it too, with the number |
| Missing node type (#117) | A **framed line in the signal colour (orange)** in the card with the type's name; the border is not changed |
| Selected | Border in the accent colour |
| Muted in the preview | Only the pressed button in the header; the card is not dimmed |
| Cannot be added here (catalog) | The entry at **40 % opacity** |
| A disabled node | No such state was found on the card |

So no node is grey yet, and transparency on an entry of the catalog means "not possible here". On a card it has another meaning since §15:
not drawn at the checked quality levels. The new look:

- **Header and body in a flat neutral grey** (new colour `NodeNotDrawn` in every colour scheme, with enough contrast for the text). No
  transparency: text, pins and wires keep their strength, because the node can still be edited and works in the other renderers.
- **A small mark** at the left of the title: a screen with a line through it. Colour alone is not enough for a colour-blind user, or in
  a colour scheme that is grey itself.
- **Contrast.** The grey is 1.3 to 1.7 : 1 away from a normal card: enough to be seen at once, little enough that coloured text stays
  readable. All text on it, also the small secondary text, has the scheme's text colour, or white or black where that has less than
  4.5 : 1 (Solarized). `--not-drawn` checks both for every scheme.
- **Red wins.** The border belongs to errors and the selection, and grey never touches it. A grey node with an error has both.
- **The tooltip and the Inspector:** "Not drawn in **Godot Compatibility**, **Unity Built-in**", then what happens there: "The other
  parts of the effect play" or "**The whole effect does not start there**", then what to do, if there is something ("Use a texture
  without time or connected inputs").
- **Parents:** the same grey and mark, with the **number** of nodes inside. A click on the mark opens the graph of the first one and
  selects it; the next click goes to the next. An owner that is grey itself shows its own reason first. It counts nothing inside that is
  missing in the same renderers for the same consequence: a GPU particle does not count its own sprites, but it does count a decal that one
  more renderer lacks.
- **Hidden containers** (World and Local layers, a particle's Constraint and Topology graphs) have no card. Their tile in the overview or
  on the particle carries the mark and the number.
- **Effect nodes:** the linked effect is judged too. The jump opens its file; it does not select the node there.
- **Menus and the catalog:** the entry keeps its full strength, has the mark and names the renderers. It can be added: a project may
  use such an effect only on strong devices.
- **Graph problems** has a section of its own, "Not drawn everywhere". It does not count as an error.

## 8. Cost while editing

`RefreshTypeDiagnostics` runs after an edit. It already walks the graphs below the open level for places and for missing assets.

- **Nothing checked: one comparison, no walk.** This is every project after the update.
- Otherwise one walk that gives, per graph, the number and the first path. The result is kept per `GraphSnapshot` object. Snapshots are
  records, so a child graph that was not edited comes back as the same object and costs one lookup. Checked by `--not-drawn` for Graph Groups,
  Spawnable Groups, CPU and GPU particles, Direct Draw, textures, materials and the layers, after an edit elsewhere, undo and redo. A graph
  that was opened and left again is a new object, as are those on the way to it: they are walked once more, their other children are not.
- The needs of a node kind and the answer of the checked renderers are combined once, when the settings change: per node one lookup.
- The texture rule runs in the background with the existing picture check, which keeps its result per picture. Until the answer is
  there the node keeps its last state, so nothing flickers.
- Only cards whose state changed are told.
- Check: the largest bundled sample, and a made graph with 2,000 nodes in 5 levels. Measured is the time of one refresh with and without
  checked renderers. Goal: at most 5 % more, and nothing measurable when nothing is checked. The numbers are taken in a quiet window
  (`--not-drawn-timings`; not measured yet). `--not-drawn` counts the walked graphs instead of the time.

## 9. Everywhere else

- **Export and preview:** never refused. The export writes one line per renderer into its result: "Godot Compatibility: 3 nodes are not
  drawn". The preview in the editor draws everything as before.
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

**Built (request 5):** the command line prints its lines as warnings on the error stream and still ends with 0. The list in the Problems panel
needs the whole effect, so it is made only while the panel is on the screen. The files under Add Node ▸ Effects have no mark: the menu would
have to read each of them.

**The check against drift.** (a) Without an engine: each `check` names a test that exists and that runs with this renderer
(`smokes.json` lists the renderers already; `verifications.json` mentions the pipeline only in comments and gets a field), and the
generated files are up to date. (b) In the engine: one test per renderer plays one small effect per feature and compares: `yes` and
`limited` must draw, `no` must do what `then` says. It fails in both directions, so a gap that somebody closes is noticed.

## 10. Requests

| | Content | Leaves behind |
| --- | --- | --- |
| **1** (built) | `renderers` in the three definitions, the feature list, `needs`, their readers and checks, the generated table on the page | The table as data; nothing changes in the editor |
| **2** (built) | The project setting with the Feature Level, its place in the settings, MCP read and set | The choice is saved, with the number of features not checked |
| **3** (built) | The judgement (kinds first), grey card, mark, tooltip, Inspector, parents with number and jump, colour in every scheme, cost test | The main part |
| **4** (built) | The rules of §4, with Core's answer for textures | Moving and still textures are told apart |
| **5** (built) | Catalog, menus, Problems section, log, export, converter, MCP results | |
| **6** (built) | The plugins: shared sentences; Unity's look at all quality levels at import and build; Godot's overrides and real fallback; Unreal's project settings | The gaps that depend on a setting are named |
| **7** (designed, §16) | One engine run per renderer. First Godot (three renderers in one build), then Unity Built-in and URP, then Unreal Forward and Mobile | The question marks in §5 disappear; #404 can close its point about the renderers |
| **8** (built) | §12: the renderer's Feature Level in Core and in the C ABI, the three plugins report it, conformance checks | A plugin says which renderer is in use; nothing changes in a picture |
| **9** (built) | §12: the columns in the table, compiler, package, Core; MCP | A row can be off for a Feature Level |
| **10** (built, at the import only) | §14: the import check of materials in Unreal, and its project settings for §6 | |
| **11** (built, after 3) | §15: the drop-down with the quality levels in the Outliner, half transparent cards and rows | Only a view; no file changes |

3 touches the same card as other editor work and should be alone in the queue. 7 is where the engines are needed and takes most of the
machine time. 8 and 9 come after 3, as the user decided; 8 can run beside 4 to 6.

## 11. Questions for the user

**All answered by the user on 2026-12-23;** 1, 3, 4, 5 and 6 as recommended.

1. **Which renderers are checked at first?** Answered: none in a project that exists. Then nothing is grey, and nothing looks different
   after the update. The settings and the Target engines card say "No renderers chosen: nothing is checked", with a button. A **new**
   project starts with the usual one of each engine: Unreal Deferred, Unity URP, Godot Forward+.
2. **May an effect have an exception?** Answered (2026-12-23): yes, per row of the Quality and LOD table and Feature Level (§12).
3. **Is something that is not known shown on the card too?** Answered: no, only in the Inspector and as a number in the settings. With
   Unreal Mobile checked nearly every card would have a question mark today, and the grey would no longer stand out.
4. **Unity HDRP in the list?** Answered: no. The docs say that it is not a target. Listed with question marks it would look
   like a promise. Decided further (2027-01-02): no version supports HDRP, because Unity's own pipeline for new projects is URP. No shader and no
   code of ours knows it. With an HDRP asset in use nothing of an effect is drawn and nothing runs on the GPU, also with the user's own materials;
   the effect plays on and sends its Signals, and one sentence says so, once in a session and once for an import or a build
   (`LiberaFxGraphics.DrawsNothing`, the gate of a server without graphics). Another pipeline that we do not know still draws, with Core's warning.
5. **Can a grey node still be added from the menu?** Answered: yes, with the mark and the reason. Blocking it would get in the way of
   effects that use it only on strong devices. The mark in the menu comes with request 5.
6. **A draw that is off at a low quality tier: grey or not?** Answered: grey, the quality levels do not count (§6). Since §12 the author switches the row off for the
   Feature Level itself, so the tier need not say it.
7. **Do fluids and Post Process Screens get a row in the table?** Answered: yes, one row each, with the quality tiers too (§12).
8. **Is a changed engine described by a file that states only the differences?** Answered: no (§13).

## 12. A row can be off for a Feature Level

**Decided by the user (2026-12-23):** one column per renderer makes the Quality and LOD table far too wide. It gets at most three more
columns, the **Feature Levels 1 to 3**, next to the quality tiers. A higher number means more, so the columns run in the same direction as
Low to Cinematic. A row draws when both its tier and the Feature Level of the renderer in use are on. Everything is on by default. A row
that is off at a level counts as handled for the renderers of that level. And every plugin, also that of an engine of one's own, states which
renderers it has and which one is in use.

### The Feature Level

| Level | Meaning |
| --- | --- |
| 1 | Minimal, for example a browser game |
| 2 | Reduced |
| 3 | Full |

It is LIBERA FX's own scale. Direct3D and Unreal use the same words for something else (ES3_1, SM5, SM6), so the settings and the docs say so
at the first mention, and in code the name is `LiberaFeatureLevel`, never just `FeatureLevel`.

**The level does not decide what is grey.** Renderers are not ordered: Unity Built-in has GPU particles and no decals, Godot Mobile decals
and no post process. Grey goes by features (§3); the level only says in which column an author switches a row off.

Each engine definition gives the default, and the project can move a renderer to another level next to its check. A level outside 1 to 3
is refused in both files, with the three meanings in the message.

**The default levels are a proposal** (each is one number in a definition):

| Renderer | Level | Why |
| --- | :-: | --- |
| Unreal Deferred | 3 | Draws everything that we have |
| Unreal Forward | 3 | The same shader model, compute included, and nothing of ours reads the GBuffer. Every test that its definition names passes there (§16) |
| Unreal Mobile | 1 | GPU particles, fluids, Render Targets and moving textures are not drawn there. It moves to 2 if that is closed |
| Unity URP | 3 | Draws everything that was tried |
| Unity Built-in | 2 | GPU particles and fluids, but no decals |
| Godot Forward+ | 3 | Draws everything that we have |
| Godot Mobile | 2 | GPU particles and fluids, but no post process and no distortion |
| Godot Compatibility | 1 | No GPU particles, no fluids, no moving textures; it is also the renderer of the web |

### The table

- One column per Feature Level that a checked renderer uses and whose engine is among the effect's target engines; the heading's tooltip
  names those renderers. With one level there are no columns, unless a row of this effect is already off at it: a setting that has an
  effect is never invisible.
- **Fluids and Post Process Screens get a row each** (user, 2026-12-23), with the quality tiers too. They had none, so nothing could switch
  them off but a Spawnable Group around them. The row of a Post Process Screen went with the node (#526): the game turns a module off or
  down in the Controller, also by its own quality setting.
- **A fluid's row** is on or off, for tiers and Feature Levels. No LOD bands, because all cameras share the simulation, and no "When off": off
  always stops it. The compiler writes the item `"gpu"` of `simulationStops` that a GPU Particle has, so an engine asks one question for
  both, and a budget's Stop stops fluids too. A stopped fluid is not simulated and not drawn, stands still for a Field, and begins anew when it
  is on again. Its grid stays allocated, so a change of tier makes nothing. **What shows it is off with it:** the compiler takes the
  fluid's tiers and levels away from every draw that has its texture, directly or through the Engine Material on the draw's pin. The
  Material may be shared, so it is never the Material that is switched off. A GPU Particle that reads the fluid's velocity in its simulation
  goes on and finds an empty texture.
- The parent rule stays: a row above that is off greys out the checks below it.
- **When off** (Hide or Stop) is one setting for the row and holds for tiers and Feature Levels alike.
- **The judgement of §3** leaves out a row for the renderers of the levels it is off at, and everything inside it. A shared node beside the
  rows, such as a Procedural Texture, is judged by its users: it is handled for a renderer when every row that uses it is off there. The
  Inspector of such a node says which row still uses it.

### What is saved

| | Form |
| --- | --- |
| In the effect | On the row, next to `drawLevels`: the Feature Levels it is **off** at: `"offAtFeatureLevels": [1]`. Nothing saved means on. **Never a renderer id** |
| In the package | Each entry of `drawLevels.entries` and `simulationStops` gets the same three bits. The root gets the level of each renderer of the package's engine, by id, with the project's changes applied. Both only when a row is off at a level |

- **A new renderer or engine needs nothing in the effects:** its definition says its level, and the rows follow.
- **The project moves a renderer to another level:** the effects stay as they are. The packages know the level from their export, so they
  are exported again; the settings say so.
- **A level that no checked renderer uses:** the value stays in the effect and works, because a level means the same everywhere.

### What the plugin says

One call: `libera_spawnable_host_set_renderer(host, id)`, before the effect's first step and again when the renderer changes. The id is
the `id` of the definition ("compatibility"), not the engine's own name; Core turns it into the Feature Level with the package's list, so no plugin
knows a level. Each plugin has one function that finds the id:

| | Source | Can it change while playing? |
| --- | --- | --- |
| Unreal | Feature level and shading path of the world's scene, `r.ForwardShading` | No |
| Unity | `GraphicsSettings.currentRenderPipeline`: none is `builtin`, the URP asset `urp`; any other pipeline reports its type name, which no definition knows | Yes: a quality level or a script |
| Godot | `RenderingServer.get_current_rendering_method()`, which also shows a fallback | No |

**Nothing reported, or an id that is not in the package's list of the definition's renderers:** every row draws as today, and one warning
per effect names the reported id and the ids there are. Never a silent hide. A package without renderer data does not ask and does not warn.
It costs nothing per frame either: the id is compared once, when it is set, and gives one bit per entry; the test at each draw is the one
that the tiers make already.

**In the package** (read by Core since request 8, written by the compiler with request 9): the root render configuration has
`"featureLevels": { "<renderer id>": 1 .. 3 }`, and an item of `simulationStops` has `"offAt"`, bit l - 1 for Feature Level l. Core gives a
row that is off at the level in use the stop of every tier, once, when the renderer is set. So a frame costs nothing more. A
run without graphics reports no renderer and does not warn.

**Conformance.** (b) comes with request 9, because it needs a package of the compiler. (a) Without an engine: the ids in the three plugins' functions are the ids of their definitions, read from the source as
`EngineCoordinateTests` does with the axes. (b) In each engine: a package with one row that is off at the Feature Level of the renderer in use,
and one that is off at another level. (c) For an engine of one's own: the minimal adapter makes the call, its log has a line `renderer <id>`, and the
page's list of required calls names it. (d) Live preview sends the id in its hello; the editor says when the definition does not list it.

### What "off" means when the effect starts

What a row needs is made before anything is drawn, and what cannot be made is told in the log. So it is not enough to hide the row. **Core
leaves the draws of such rows out of the description** that the engines prepare from (`libera_render_describe` gets the Feature Level). An
engine then never sees them, and materials, textures and meshes that only they use are not made. For the procedural resources the compiler
writes the levels at which nothing uses one (`"offAt"` on the resource); one that nothing names stays.

A GPU Particle keeps its renderer, because every program has exactly one: Core gives a plain sprite without any resource, whose entry no
tier draws. Its ribbons are left out. Where a renderer cannot run GPU particles and fluids, the plugin leaves all of them out, and
the draws that show a fluid's texture. The rest plays. It warns once per effect, but not for what is off there.

- **Hide:** the CPU simulation goes on, as at a tier, because Signals, Fields and events may depend on it.
- **Stop:** the simulation stops too, and a Spawnable Group does not spawn.
- **A GPU Particle or fluid** that the renderer cannot run at all is left out with either setting: there is nothing that could go
  on. The page says so; the column "When off" stays one setting for the row.

### Groups, Effect nodes, a change while playing

- **Spawnable Groups:** the compiler hands the row's Feature Levels down to every draw inside, as it does with tiers. With Stop the group is a
  `simulationStops` entry, and spawn requests are dropped.
- **Effect nodes:** the settings inside the linked effect hold there and are shown read-only; the row of the copy adds its own. Both are
  the same three levels, so they are simply joined. Bands had to be treated differently because they are counted per effect.
- **Unity changes the pipeline while playing:** the plugin sets the renderer again, and that is all. In Unity every draw is prepared, also
  one that is off, and the test at each draw asks the level in use too (`LiberaFxLodLevels.Off`). To leave the draws out and make them at a
  change would lose the particles on the GPU and the history of the trails, and no renderer of Unity fails to start an effect. The price is
  the memory of what is off. Particles, Signals and time go on; a stopped row that comes back starts empty, as after a change of tier.
- The same sequence of tiers and Feature Levels gives the same particles, so nothing changes for determinism. Two players with different
  renderers and a Stop row do not have the same particles; a game that needs that uses Hide.

## 13. Engines of one's own, and changed engines

Names and number of the renderers come only from the definition. The example on the page about an engine of one's own shows two, Deferred
and Forward, and says that Forward+ counts as Forward (user, 2026-12-23). A file may name others or only one: the readers take any list, and
the test `--engine-renderers` reads a made engine with one renderer of its own name. The bundled engines keep their own entries, because
Godot's Mobile and Compatibility differ too much from Forward to be put together, and Unity's URP stays one entry (§6).

**A changed Unreal, Unity or Godot uses the bundled definition** (user, 2026-12-23). A studio that took a renderer out leaves it unchecked
in the project settings. A file that repeats an engine's id is refused, as before. A file that states only the differences to a bundled
engine was considered and dropped: changed engines are nearly always Unreal, and hardly anybody adds a renderer to it.

**An effect that has a value for a renderer that is gone** (the engine file was changed or is missing on this PC) keeps it. No column, no
message, nothing in the package (§12). The same goes for the project's list of checked renderers, except that the settings show the id as
not installed (§3), so that it can be removed.

## 14. A user's own material that reads the GBuffer (Unreal)

A material with a **Scene Texture** node for Base Color, World Normal, Roughness and the like does not compile with Forward Shading: Unreal
reports "GBuffer scene textures not available with forward shading" and draws its default material instead. Mobile does the same unless the
project uses the mobile deferred path. With Deferred on the author's PC nobody notices.

- **When:** at import, if the project checks a renderer that has no GBuffer. The levels of §12 are those of every renderer, so an export of
  a project that checks some also has these, `"checkedRenderers"` in its root render configuration (`checksRenderer` in Core).
  The project's own Forward Shading counts too.
- **How:** the plugin goes through the material's expressions, those of its functions included, and looks for Scene Texture nodes with a
  GBuffer id, by the list with which Unreal itself refuses them (`FMaterialCompilationOutput::GetGBufferMask`). It asks no compiler, because the shaders for the other renderer do not exist on that PC.
- **What it says:** "Fire: the material M_Shield reads the scene's World Normal (Scene Texture). Unreal Forward has none; Unreal draws its
  default material there."
- It is no feature in the definitions: no node of ours needs it, and every feature there is needed by a node. Custom expressions with
  shader code cannot be looked into; the page says so.
- Unity and Godot are not checked: materials there are shader files, and their use of normals or the GBuffer depends on passes that a
  search in the text cannot judge.

## 15. The quality levels as a view

**Decided by the user (2026-12-23):** more information on the nodes would get cluttered. So the quality levels are not written on the cards.
One drop-down with a check per level stands in the Outliner's row of buttons, and a node that is drawn at **none** of the checked levels is
**half transparent**. All levels are checked at first. A node that is drawn at even one checked level looks normal. With nothing checked the
view is as with all, so the whole graph never fades. A node that is off at **every** level is drawn at none of the checked ones, so it is half
transparent with all and with nothing checked too: it is never drawn, and that is seen at once.

**Two meanings, two looks.** A node can be both.

| Look | Meaning | Who decides |
| --- | --- | --- |
| Grey (§7) | A checked renderer cannot draw it | The engine's definition |
| Half transparent | The author switched it off at the checked levels | The Quality and LOD table |

- **The drop-down.** Closed it says "Quality: All", "Quality: Low" or "Quality: Low, Medium", cut off when it is long, with the whole text in the
  tooltip. While a level is left out it looks like a pressed button, so nobody wonders why nodes are pale. Open it has "All" at the top and one
  row per level that the project uses, each with a check and "Only this". It stays open while levels are checked. The row of buttons wraps in a
  narrow panel. A project with one level has no drop-down.
- **What fades** follows the table. A row that is off takes everything inside with it: the stages of a particle, all nodes of a Spawnable Group.
  An owner whose own row is on is drawn while one draw inside it is; when all of them are off, it fades, but its stages do not, because they
  still run. A Graph Group has no row and follows the draws inside it. A LOD that is off changes nothing as long as the row is drawn at some
  distance.
- **What does not fade:** nodes that draw nothing and are not inside such an owner. A group that holds one of these is drawn.
- **Off at every level:** the tooltip of the card and the Inspector say so in words. Nothing is written on the card.
- **Where:** the cards of the graph, the pages of CPU and GPU particles, the layers, the Local Fields, the draw order and the rows of the
  Outliner. The root page stays as it is.
- **How strong:** half. Text must stay readable, so a colour scheme with weak text gets as much more as a contrast of 3 : 1 needs on normal and on
  grey cards, at most 80 % (`--quality-view` checks every scheme). Secondary text has the normal text colour on such a card.
- **Only a view.** It belongs to the window and the session, as Solo and Mute do: no file, no export, no undo step, and the preview draws
  everything as before.
- **Cost:** after an edit, and when a file is opened, one look through the effect for rows that are off, when the editor is idle. Only an effect
  with such a row builds the table for it. For the largest bundled effect (984 nodes) that takes 0.04 ms, and 0.3 to 0.5 ms with a row that is off
  (measured 2026-12-23 beside other programs; `--quality-view <directory>` prints it).
- **Dragging a card** makes it weaker than it is and gives it its own strength back at the end.
- The Feature Levels of §12 can join the list when they are built.

## 16. One engine run per renderer (request 7)

**Built 2026-12-26.** #404 waited for the Unreal part. A cell of a definition may say `run` only when a test ran with that
renderer. The page then changes by itself, because `Tools/Write-RendererTable.py` makes it from the definitions.

### What was open

| Renderer | No answer yet | Answer from the code only, can be run |
| --- | --- | --- |
| Godot Compatibility | `depthFade`, `decals`, `renderTargets`, `renderTargetModels` | `movingTextures`, `proceduralMaterials` |
| Unity URP | `fluids`, `gpuSurfaceMaterials` | `stillTextures`, `movingTextures` |
| Unity Built-in | `depthFade` | none |
| Unreal Forward | everything but `lights` | none |
| Unreal Mobile | `cpuSprites`, `cpuModels`, `cpuRibbons`, `cpuMetaballs`, `vertexAnimations`, `stillTextures`, `movingTextures`, `proceduralMaterials`, `depthFade`, `decals`, `postProcess` | that GPU particles, fluids, scene depth and Render Targets are left out and the rest plays |

Godot Forward+, Godot Mobile and Unreal Deferred have a test for every feature.

### Godot and Unity: more renderers for tests that exist

- **Godot:** `gl_compatibility` joins the list of `render_target_smoke` in
  `smokes.json`. A smoke that checks what Compatibility does not draw expects the part to be left out and the rest to play; it does not skip.
- **Unity:** `LiberaGpuRibbonMaterialVerification` gets a `RunUrp`
  as `LiberaPostProcessVerification` has one, on the URP asset of `LiberaVisualScene`. The shared tests (`Tests/Engines`) run in both pipelines. There is no copy of a test: the scene and the numbers stay the same, only the pipeline differs.

### Unreal: the same project, another start

**No project of its own is needed.** Forward is a setting that the command line can set for one start. For Mobile the design was wrong:
`-featureleveles31` does not start the editor of 5.9 ("A Feature Level 5 video card is required to run the editor"). It starts a game. So
Mobile has two runs:

| Run | How it starts | What it shows |
| --- | --- | --- |
| Forward | `-ini:Engine:[/Script/Engine.RendererSettings]:r.ForwardShading=1` | The command line is the last layer of the settings files. The Windows target platform takes Forward Shading from that same variable |
| Mobile, pictures | `--renderer mobile`: the tests switch the editor's preview to ES3_1 (`LiberaTestRendererStart.cpp`) and give every new world that level | The mobile renderer with all tests, also those of the editor module. The device below it can do more, so a compute shader that should not run would run |
| Mobile, device | `--renderer mobile --game`: `-game -featureleveles31` | A device limited to ES3_1: a shader that is not made for it stops the game. Only tests with `ClientContext`, and none of the editor module |

Mobile runs with the engine's default, the mobile forward path. The mobile deferred path (`r.Mobile.ShadingPath=1`) is not a renderer of
its own in the definition (§6), so it gets a run only when something is found that depends on it.

- **One option in the runner:** `run-ue-tests.py --renderer forward|mobile`. It adds the arguments above and `-LiberaRenderer=<id>`.
- **A named test that did not run fails the run.** Unreal says nothing about it when it finds others: a game does not have the tests
  without `ClientContext`, and a run with the renderer check alone was green.
- **Never a green run in the wrong renderer.** A small test, `Libera.Runtime.RendererInUse`, compares `-LiberaRenderer` with what the
  plugin reports, and the runner always adds it to the list. If a setting did not arrive, that test is red; without it the run would play in
  Deferred and pass.
- **The list of tests is the definition.** The runner reads the `check` of every cell of that renderer that says `run` in
  `Editor/Assets/Engines/unreal.json`. So no second list has to follow it, and a cell cannot say `run` for a test that does not run there.
  `EngineRendererTests` accepts the three renderers for Unreal.
- **What a test expects in Mobile** comes from `-LiberaRenderer`, not from the plugin's own answer, or a wrong answer would excuse
  itself. `ScopeDraws` has GPU and CPU cells side by side: in Mobile the GPU cells must be black, the CPU cells lit, and the effect must play.
  The tests that end with "a real SM5 GPU is required" are not in Mobile's list.
- **Shaders of the preview** are compiled when something is drawn first, so a picture in Mobile is taken twice.
- **Colours:** the first run prints the numbers. A limit is changed only for a difference that is explained, and never for Deferred.
- **MSAA** is a reason to choose Forward, and the scene depth has several samples then. `SceneDepth` and `RenderTargets` run once more with
  `r.AntiAliasingMethod=3`. If something fails there, the cell is `limited` with that reason.

**When it runs.** Two suites, `unreal-forward` and `unreal-mobile`, use the same build and the same project as `unreal`. They run when they are
named, before a release, and when a change touches `unreal.json` or the files that decide about the renderer. They do not run in every batch: each is a
start of the editor, and Unreal has one slot on the machine. `unreal-mobile` makes both Mobile runs. The first start of each compiles the
engine's shaders for that renderer, which is long; the shader cache keeps them.

### What the runs found

- **Forward** shows everything that Deferred does. `ScopeDraws`, `SceneDepth` and `RenderTargets` pass with MSAA too; the edges of the picture show that it was on.
- **A CPU sprite stopped a game on an ES3_1 device.** Its Render Graph runs as a compute shader that is made for SM5 only. The CPU runs it
  now below SM5, as in Godot's Compatibility. Only the run on the device showed it; the preview drew the sprite.
- **A Procedural Texture that is made while the game runs** has the same limit. The file that the import makes plays, so a
  texture that stays the same works. One without a file stopped the whole effect until #645. Now the effect plays without the picture, in every
  engine that cannot make it: Core says the line for the log (`draw::pictureLeftOut`, once for each card), and the material reads black, fully transparent, as it does of a
  fluid without a picture. White would show a full square. The draw itself stays, because the rest of its material can be worth seeing; an author who does not want it switches the row off.
- **GPU particles and fluids** failed the whole effect. They are left out now, with one warning for each effect (§12).
- **The plugin asks the world, not the device**, so the editor's mobile preview shows what the game shows.
- **A solid material of ours was never drawn in the editor's mobile preview** since #518, which waits until all its shaders are there. In the
  preview Unreal makes a shader only when something is drawn with it. The wait is only for the device's own level now.
  A decal without an Engine Material waits by the same rule. Unreal does not ask us before it draws a decal, so `FLiberaDecalPool` hides it and shows
  it from a ticker of its own, also when the effect is paused.
- **The Post Process materials did not compile for Mobile.** Unreal then draws its default material over the whole screen, so an effect that asked
  for a flash or a blur hid the game. The mobile renderer has a lookup of its own for the picture, which our code calls there now.
- **Decals, soft particles and Post Process** work in Mobile. Only the distortion does not: its buffer stays empty, so the picture stays as it is.
- **Not run:** a phone, and Vulkan or Metal.

### What happens with what the runs find

- A feature that works: the cell says `run` with its test.
- A small mistake of ours: repaired in the same request.
- Anything bigger: the cell says `no` or `limited` with the reason, and the repair is an issue. Drawing Render Targets, distortion and scene
  depth in Mobile would need its own hooks (`...Mobile_RenderThread`), so that is not part of this request.
- The default Feature Levels of §12 are looked at again when the Unreal cells are known.

**Order:** Godot, Unity, the Unreal runner with Forward, then Mobile. Each step is of use alone.
