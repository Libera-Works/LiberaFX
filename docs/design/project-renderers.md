# Renderers of a project (#302)

Status: **2027-01-02: R1 to R5 of §8 are written (R3 to R5 not run in an engine yet), of R6 the C example and the guide are there, the sample card is not; the choices of §9 are made.** A project adds a renderer *card* with a JSON file.
This note takes such a card through the converter and Core to the project's own drawing code.

## 1. Decided by the user (2026-12-23)

| Question | Decision |
|---|---|
| Name in the package | `<owner>.renderers.<area>/<name>`, the rule of node packs. The `typeId` stays beside it as a check |
| What the drawing code gets | once a frame, all living particles as arrays |
| GPU particles | not now: CPU Particle and Direct Draw first, a GPU card is a clear conversion error |
| Where one registers | in the engine's language (Unreal C++, Unity C#, Godot GDScript or C++), and a C ABI for own engines |

## 2. Where the kinds are fixed today

Read in the code at `411a9e0b0`, not run.

| # | Place | An unknown kind today |
|---|---|---|
| 1 | Converter, CPU and Direct Draw: `CpuParticleCompilation.CollectDraws` compares four type ids | error, names the node |
| 1b | Converter, GPU: `GpuRenderGraph.RendererKind` and `CreateDelivery` | **becomes a Sprite, silently**: `Synchronize` retargets the card. The editor does not offer such a card, but a project file can hold one |
| 2 | Core, CPU: `describeRender` (`LbDrawDescription.cpp`) | error, the scope does not load |
| 3 | Core, GPU: `LbGpuPayloadProgram.cpp` | error, the program does not load |
| 4 | Unreal, CPU: `ReadDraws`, last branch | **read as a Sprite** |
| 4 | Unreal, GPU: `LiberaSpawnableRenderGpu.cpp` `default:` | **slots of a Sprite, then drawn as a Model** |
| 4 | Godot, CPU: `readDraws` | left out without a word |
| 4 | Godot, GPU: `LiberaFxGodotGpuPayload.cpp`, three flags | **drawn as a Sprite** |
| 4 | Unity, CPU: `ReadRender` `default:` | **becomes a debug model** |
| 4 | Unity, GPU: `LiberaGpuMetadata.cs`, three flags | **drawn as a Sprite** |

Core refuses unknown kinds before an engine sees them, so none of the engine branches can happen with today's Core. They
matter on the day Core learns a kind and one engine does not. Request R0 (§8) makes each of them an error with the kind's number.

## 3. The card (JSON)

A renderer's definition file gets one new field:

```json
{ "schemaVersion": 1, "typeId": "…", "namespace": "Studio", "kind": "Shockwave", "name": "Shockwave",
  "renderer": "studio.renderers.fx/Shockwave",
  "rendererTarget": "Cpu",
  "rendererCards": { "cpuParticle": { "name": "Shockwave" }, "directDraw": { "name": "Direct Shockwave" } },
  "inputPorts": [{ "id": "material", "name": "Material", "portType": "Material", "category": "Parameter" }],
  "parameters": [{ "id": "rings", "name": "Rings", "type": "int", "defaultValue": 3 }],
  "renderGraph": { "outputs": [
    { "id": "position", "name": "Position", "portType": "FloatX3", "space": "Position", "default": { "particle": "position" } },
    { "id": "radius", "name": "Radius", "portType": "Float", "space": "Length", "default": { "value": [1] } } ] } }
```

A word that the loader does not know is an error, and the message names the file, the word and the nearest known one (#648).

- `renderer` starts with the project's `owner`; `libera` is reserved. Two definitions with one name are both refused. While a
  card uses the owner, the owner stays (`ProjectOwner.RequireUnchanged`).
- A card without `renderer` still shows in the editor. Converting it is an error that says which field is missing.
- The owner is checked when an effect is converted, not when the file is read: the same card file then works before the owner is set, and
  the error says what to do. The converter on the command line needs `--project <project.lfxsettings>`, as for node packs.
- What makes every conversion fail also stands on the card in the editor (red, with the reason) and in the MCP list of node types
  (`conversionProblem`). All three ask `ProjectRenderers.Problem`.
- The output `position` (FloatX3, space Position) is required: sorting and Auto bounds need it (P2).
- The first version takes only the `material` pin. A value that changes per particle is a Render Graph output, a constant is a
  parameter. Any other input port is a conversion error.

These are conversion errors with the card's name, never silent: a GPU card; a Render Texture target; a Procedural Material
(P4); particle links on the material; a Render Graph for the points of a ribbon (`strip`); a parameter whose type is not float, int,
bool, string, vector, color or enum.

## 4. The package

One more kind in `cpuParticles[]` of the render configuration:

```json
{ "nodeId": "…", "systemNodeId": "…", "kind": "project", "renderer": "studio.renderers.fx/Shockwave", "typeId": "…",
  "renderGraph": "<LFRG, base64>", "drawMatrixRowNodeIds": ["…"], "target": {}, "bounds": {},
  "sortMode": "viewDepth", "viewDependent": 4,
  "materials": [], "textures": [], "inputs": [],
  "values": [{ "id": "rings", "type": "int", "value": [3] }, { "id": "label", "type": "string", "text": "A" }] }
```

- Everything except `renderer`, `typeId` and `values` has the form and the rules it has for the other renderers.
- The outputs' names, widths and spaces are in the LFRG bytes already.
- `values`: the card's own parameters, without those every renderer has (target, order, bounds, sort). At most 64; ids up to
  64 bytes, text up to 1024. Numbers are 1 to 4 lanes, `bool` is 0 or 1.
- Format versions stay 1. A package without such a card keeps its bytes. A runtime from before refuses the scope with
  "unknown renderer kind".

## 5. Core and the C ABI

**One frame builder in Core**, used by all engines, so no engine repeats the reading, evaluating, converting and sorting that each
decal renderer has today: `draw::RendererFrame` (`LbRendererFrame.h`). Per draw and scope instance it reads the living particles,
runs the Render Graph with Draw Matrix, camera, quality and Finish State, sorts, converts to the host's axes and units, and measures the box.

| Part of a frame | Form |
|---|---|
| `count`, `origin` | particles; the instance's origin in the host's world, in double |
| one column per output | `count × width` floats, tightly packed, found by name. Position is relative to `origin`; Length and Vector are in host units |
| `ids`, `ages`, `lives` | to follow a particle from frame to frame |
| `drawMatrix`, `camera` | in the host's world; the camera only if the draw depends on it |
| `boundsMin`, `boundsMax` | Fixed: the card's box. Auto: the box of the positions grown by the padding; it does not know the size of what is drawn |

Arrays are in drawing order when the card has a Sort Mode, else in the order of the simulation.

- **They are valid during the call only.** The header comments of Core, Unreal and Godot say so. Unity's views carry a safety handle
  that is released after the call, so later use throws in the Editor instead of reading freed memory.
- **Limits before memory**: the reader checks `count x width`, the number of values and every length before it reserves anything, as the
  other readers do.
- **Cost**: an effect without such a card does nothing new per frame.

Additions to the C ABI (`Draw.h`, `Sprite.h`):

| Addition | What |
|---|---|
| `LIBERA_DRAW_PROJECT = 7` | the draw kind |
| `LiberaDrawInfo.rendererType[16]` | the `typeId`, appended to the record (`structSize` covers it) |
| `LIBERA_DRAW_STRING_RENDERER = 7` | the full name |
| `LIBERA_DRAW_LIST_RENDERER_VALUES = 13` | `LiberaRendererValue { type, width, value[4] }`; `draw_list_string` part 0 the id, part 1 the text |
| `libera_renderer_frame_create / _update / _column / _destroy` | the frame above |
| `libera_renderers_register / _find` | name, `typeId`, callback and context for an own engine (P1) |

## 6. Registration in the engines

**What a project writes** is one class with three methods, and one line that registers it. The shape is the same in the three engines.

```csharp
sealed class Rings : ILiberaRenderer                                        // Unity
{
    Transform[] items;
    public void Begin(LiberaRendererSetup setup) => items = Make(setup.Parent, setup.Material, setup.Int("rings", 3));
    public void Draw(LiberaRendererFrame frame)
    {
        var places = frame.Count > 0 ? frame.Column<Vector3>("position") : default;
        for (var index = 0; index < items.Length; ++index)
        {
            items[index].gameObject.SetActive(index < frame.Count);
            if (index < frame.Count) items[index].localPosition = places[index];
        }
    }
    public void End() { }                                                   // what is under setup.Parent goes by itself
    [RuntimeInitializeOnLoadMethod] static void Register() =>
        LiberaRenderers.Register("studio.renderers.fx/Rings", "30200000-…", () => new Rings());
}
```

```gdscript
extends LiberaRenderer                                                      # Godot
func _begin(setup): items = make(setup.get_parent(), setup.get_material(), setup.get_value("rings", 3))
func _draw(frame): show(items, frame.get_column("position"))
func _end(): pass
# once, in an autoload:  LiberaRenderers.register("studio.renderers.fx/Rings", "30200000-…", Rings.new)
```

```cpp
class FRings final : public ILiberaRenderer { void Begin(const FLiberaRendererSetup&) override; void Draw(const FLiberaRendererFrame&) override; }; // Unreal
FLiberaRenderers::Register(TEXT("studio.renderers.fx/Rings"), TypeId, [] { return MakeUnique<FRings>(); });   // StartupModule
```

| Who | What |
|---|---|
| **Core** (`RendererFrame`) | reads the living particles, runs the Render Graph, sorts, converts axes and units, measures the box. The same numbers in every engine |
| **The plugin** | the list of names; one object for each draw of each scope instance; the card's values, its Engine Material with its textures and inputs set, a parent that stands at the instance's origin, the Global Order; hides (`Count` 0), ends, and keeps an error of the code from the effect |
| **The project must not have to** | find its effect, convert places, units or the owner's scale, sort, follow LOD and hiding, free what is under the parent, or know of packages, scopes and worlds |

The code of the guide (docs/site/project-renderers.md) stands in a test of each engine, which compiles it and draws with it;
`Tools/Test-DocumentationLinks.py` compares the two.

Rules for all engines:

- **When the code is called.** On the main thread, after the effects of a frame have read their particles and not while one of them is at it. So the code may
  stop, restart or destroy any effect, also its own, and register or unregister. What it uses lives until the call has returned. `End` comes
  at once when the instance ends, in Godot before the frame is over; it only frees what the object made.
- **Unregistering in Unreal** ends the running draws at once, as the module with their code may be unloaded next.
- **`Draw`** comes once a frame. `Count` is 0 when nothing may be seen: no particles, hidden, or the LOD band is off.
- **The arrays** are good until `Draw` returns. In the Unity Editor later use throws; Godot's packed arrays are copies, made for the columns that are asked for.
- **The camera.** The frame is made once, for the scope's camera, as for decals (camera-views.md): the project's code creates engine
  objects that every camera draws. The card shows the decals' note when its graph reads the camera.
- **Visibility.** LIBERA FX does not know what the code draws, so it never skips the frame because nothing was seen (as for decals).
- **An error in the code.** A C# exception is logged once with the renderer's name. Its draws stop until the renderer is registered
  again; the effect plays on. `End` follows an error in `Draw`, but not one in `Begin`. An error of a Godot script is in Godot's log
  already, and the calls go on.
- **Registering later, again or not any more.** Draws look again when the list has changed: one comparison a frame for those draws, nothing for others.
  The last registration of a name wins: running draws end their object and begin one of the new kind. So a reload of the code is
  a second registration. Unity's domain reload forgets the list and the effects together; without it the list stays when Play mode starts.
  For the preview outside Play mode a Unity project registers in `[InitializeOnLoadMethod]`, and a Godot one in a `@tool` script.

## 7. Without a registration

The effect loads and plays, and that draw draws nothing. One warning per name and run:

> Effect 'Hit': no renderer 'studio.renderers.fx/Shockwave' is registered, so its draw is left out.

- A name registered with another `typeId` counts as missing, and the warning gives both ids.
- **Statistics**: a new counter `rendererMissing` ("Draws without a registered renderer", source engine, number 12 of 16), counted once
  when a scope instance starts, not per frame. Beside it each engine's statistics list the missing names.

## 8. Requests

Each leaves all three engines working.

| | Content | Tests |
|---|---|---|
| **R0** | Every row of §2 marked bold, and Godot's silent one, becomes an error that names the kind. No format change; can go at once | .NET: a project's GPU card is refused by name. Engines: see below |
| **R1** (built) | Core reads `project`; `RendererFrame`; C ABI. All three engines know the kind, leave the draw out, warn and count | ctest: read, broken packages, frame against the decal's numbers; one engine test each with a written package |
| **R2** (built) | JSON field, converter for CPU and Direct Draw, errors of §3, editor note, MCP | .NET: package content, every error, unchanged bytes for all samples |
| **R3** (written) | Unreal registration; its example is the guide's, compiled by the tests | automation: calls, columns, late registration, end, unregistering and destroying inside `draw` |
| **R4** (written) | Unity registration | the same, plus no garbage per frame |
| **R5** (written) | Godot registration | the same from GDScript |
| **R6** | C example (`MinimalAdapter`), sample card, docs EN and JA, parity matrix | `liberafx_minimal_adapter`, fixtures |

R3 to R5 are independent of each other. After R2 an effect with such a card already plays everywhere, without that draw.

An engine's branch of R0 cannot be reached with a real package. The reading of a kind is therefore a small function that a test
calls with a number no kind has; where that is not possible without rebuilding the reader, the request says "not tested".

## 9. Choices

As recommended (project coordination, 2026-12-23; P6 with #390).

| | Question | Choice |
|---|---|---|
| **P1** | Does the C ABI hold a list of renderers, or does an own engine keep its own and only read name and frame? | Hold it, as `libera_custom_nodes_register` does: the decision says one registers there. The three plugins keep their own lists, because their objects are not C functions |
| **P2** | Is the output `position` required? | Yes. Without it neither sorting nor Auto bounds mean anything, and asking later would break cards |
| **P3** | Host coordinates or effect space in the arrays? | Host. Otherwise every project writes the axis and unit conversion again |
| **P4** | Procedural Material on such a card? | Not in the first version: it needs LIBERA FX's own drawing. An Engine Material works. It can be allowed later |
| **P6** | A server without graphics (#390): is the project's drawing code called? | No. #390 leaves drawing out at one place per engine, where the draw definitions are prepared. The project's objects are made from those definitions only |
| **P5** | Is a renderer an entry of a node pack? | No: an ordinary definition file. A pack holds operators, and its choice on the settings page would hide a card that effects use |
