# One plain material for every renderer without one (#647)

**Status:** design, 2027-01-01. Built: steps 1 to 4 of section 8. **Decided by the user (2027-01-01):** a renderer without a material gets one plain LIBERA FX material that the compiler adds, and every renderer then draws in one way, in all three engines, on CPU, GPU and Direct. It may be somewhat slower than today's plain look; that is not measured, and the old way is not kept as a choice.
**[read]**: read in the source, not run. Numbers of lines are counted in the files as they are today; what comes is an estimate.

## In short

- The plain material is a **Procedural Material of the package**, as the compiler adds one already for a CPU ribbon that compensates exposure (#562, `RibbonRendererSchema.Compensation`). The author sees an empty Material pin, as today.
- Four of the five looks can be said as such a material today: sprite, CPU ribbon, GPU ribbon, and the surface of metaballs in Unreal, which is unlit already.
- **Metaballs** get a light of their own from the camera, the same in every engine, in place of two lit looks and an unlit one. **Decals stay out** (section 6).
- **A picture still reaches the built-in shaders in two ways** (section 2). Both become Procedural Materials that read the picture. For the Sprite editor that needs one new thing: a Procedural Material that reads a texture of the engine.

## 1. What draws without a material today

| Renderer | Name in the package | Unreal | Unity | Godot |
| --- | --- | --- | --- | --- |
| Sprite (CPU, GPU, Direct) | `builtin:default-sprite-alpha` | `M_LiberaSprite_Alpha`, `_Additive` | `Libera/Sprite` without a program | `defaultShader` |
| Ribbon, CPU and Direct | `builtin:default-ribbon` | `M_LiberaRibbon` | `LiberaGeneratedTexture.shader` | `builtInRibbonShaderCode` |
| Ribbon, GPU | `builtin:default-ribbon` | the strip's own shader | `LiberaGpuTopologyDraw.shader` | the strip's own shader |
| Metaballs | `builtin:default-metaball` | unlit, on the procedural master | `LiberaMetaball.shader`, lit | a lit shader |
| Decal | `builtin:default-decal` | `M_LiberaDecal` | Shader Graph `Decal` of URP | a texture, no shader |

## 2. Who can still put a picture there [read]

| Way | Who reaches it | Proof |
| --- | --- | --- |
| Sprite: an Engine Material node that names `builtin:default-sprite-alpha` or `-additive`, with a parameter `Texture` | **anybody**: *Apply* of the Sprite editor makes it when nothing is wired; the samples FluidFire, FluidSmoke and FluidShallowWater have one; a fluid can show its picture there | `ParticleSpriteAuthoring.Apply`, `.CreateBuiltinMaterial`; `RenderNodeSchema` lets the names pass |
| Ribbon: a Fluid 2D bound to the card itself (`builtin:generated-texture`) | **anybody**: the fluid's list of targets has every Ribbon card as *main texture*; MCP `fluid-consumer-bind` too | `GpuProgramDelivery.DrawTextureTargets`, `RibbonRendererCompiler` line 347 |
| Ribbon: a texture of the engine as its asset | nobody: the compiler writes one of four `builtin:` names | the same lines; only a fixture written by hand did it |
| Ribbon: `builtin:procedural-texture`, and the field `proceduralTexture` of every draw | nobody: the sprite's is a constant null, and no other writer exists | `CpuParticleCompilation.Draws.cs` line 246 |
| Decal, metaballs, GPU ribbon, text, Live Preview | no picture: they have a colour only, or an Engine Material of their own | `GpuProgramDelivery` lines 1055, 1082 |

The two that nobody reaches are gone since #647: from Core's reader and the three plugins, and with them the field `proceduralTexture` of the package and the C interface.

## 3. What the compiler adds

| Renderer | Operations | Blend |
| --- | --- | --- |
| Sprite | white. The renderer multiplies by the particle's colour, as it does for every Procedural Material. Not in a render target slot, where the material alone says what is written: there it is the particle's colour | alpha, both sides |
| Ribbon | white, with *Exposure Compensation* when the card has one | alpha, both sides |
| Metaballs | the colour × (0.3 + 0.7 × how much the surface faces the camera), from *Surface Angle* | opaque |

- **Same bytes, one material.** The cards without a material share one added node within a scope, and the same operations give the same bytes. Two effects without a material then ask for the same look. The exposure of a ribbon is a constant of the program, so it makes another *material object*, never another *shader*.
- **No built-in name in the package.** A name such as `builtin:plain-sprite` would need a second place that knows what it looks like, in Core or in every plugin. Bytes that are always the same are shared without one.
- **Shaders.** Nothing new is compiled. Unreal draws it with the masters that ship (`M_Procedural_Sprite_Alpha_Double`, `_Ribbon_Alpha_Double`, `_Mesh_Opaque_Single`), so the first use is prepared as for every other Procedural Material. Unity loses two shaders, and one of the kinds of `Libera/Sprite`. Godot loses two and uses what it makes for Procedural Materials.
- **To prove before the switch:** that effects with equal bytes share one material object *and* one batch in each engine. Today's batches of CPU sprites join by the look (`draw-batching.md`); a Procedural Material that reads the time is not joined, and the plain one reads none.

## 4. Soft edges: the material alone (user, 2027-01-01)

*Soft distance*, *Camera fade start* and *Camera fade length* **leave the sprite card altogether**: CPU, GPU and Direct, in the editor, Carina, MCP, package, Core and plugins. Only the material has them, as *Depth Fade* and *Camera Fade*, as only the material blends (#342). No hidden values, and old ones are not read.

- Before, they belonged to the built-in material, and with any material connected a value other than 0 was an error of the compiler (`SpriteSoftParticles.Resolve`).
- No project of the repository loses anything: of 177 Sprite Renderer cards in 238 project files, none has one of the three values (2027-01-01).
- The plain material of a sprite is then the same bytes for every sprite.

## 5. The two pictures

1. **A fluid on a ribbon card: gone** (the coordinator, 2027-01-01). A project that has it gets an error that says what to connect: a Procedural Material whose *Texture Sample* reads the fluid (#488), as the sample FlameInWind does. No project of the repository had it. `builtin:generated-texture`, `showsPicture` and the flag `mainTexture` go.
2. **The Sprite editor's picture.** A Procedural Material with *Sprite Flipbook* over that texture. New: **an Engine Texture node may be wired to a texture pin of a Procedural Material.** The shaders have real texture slots, and fluids fill them already; missing are the path in the package's list of textures, and that each plugin puts the bound asset there. *Apply* then makes such a material in place of the Engine Material. **The old names `builtin:default-sprite-alpha` and `-additive` are not read any more**: a project that has one gets an error that says what to do. The samples and the past projects of `Tests/PastAssets` that still have one are made again, after #564 has landed.
   - Also to carry over: mipmaps. Godot's procedural slots are `filter_linear`, which uses them in Forward+ and Mobile and not in Compatibility (seen with the built-in sprite). `Tests/Engines/sprite_mips.py` asks for it.

## 6. Decided (2027-01-01)

| Question | Answer |
| --- | --- |
| **The light of metaballs.** Unity and Godot light the plain surface, Unreal does not; a Procedural Material has no light | the user, in principle: the colour × (0.3 + 0.7 × how much the surface faces the camera), the same in every engine. It no longer follows the sun. Built; the user has the pictures and may still take it back |
| **Decals.** No engine runs a Procedural Material on a decal, and a Godot decal takes textures only, no shader | the user: they stay out. The plain decal is the engine's own, with a colour only |
| **Soft edges on the card** | the user: they leave the card (section 4) |
| **An Engine Texture on a Procedural Material** (section 5) | the coordinator: yes, and the old built-in names go at once, without reading them |

## 7. What goes, in lines

Counted today; whole files and functions only. What comes is an estimate and stands in the last column.

| | Goes | Comes |
| --- | --- | --- |
| Unity | `LiberaGeneratedTexture.shader` 115 and its material 32, `LiberaMetaball.shader` 128, `LiberaGpuTopologyDraw.shader` 498 (most of it generated), the sprite's default branch and soft values | binding of an engine's texture |
| Godot | `defaultShader` and `builtInRibbonShaderCode` with their uniforms, the two lit metaball shaders, the strip shader of a GPU ribbon without a material | the same |
| Unreal | makers and assets of `M_LiberaSprite_Alpha`, `_Additive` and `M_LiberaRibbon`, `FLiberaRibbonRenderer`'s texture, the strip's own pixel shader | the same |
| Core, C interface | `SoftParticles`, `showsPicture`, four `builtin:` names, `LIBERA_DRAW_MATERIAL_BUILTIN` of the draw list | one path in the list of a material's textures |
| Converter | `SpriteSoftParticles`' payload, `mainTexture` | the three plain materials, in one place |

**A GPU ribbon without a material** is the largest step, and the last. With a material the strip is written into a mesh by compute first (`LiberaGpuTopologySurface`), and that mesh holds 65,536 quads at most (`kLbRibbonSurfaceMaxVertices`, 25 MB), where the strip of today draws every point, up to 1,048,576 with Interpolate. So the one way is the strip, not the mesh (the coordinator, 2027-01-01): its shader makes the vertices, as today, and runs the Procedural Material in its pixels, as GPU sprites do. The mesh stays for an Engine Material. **Until then a GPU ribbon without a material keeps today's strip, and the compiler adds no plain material there.**

**The draw list** (`draw-list.md`) then knows one kind of material less: `LIBERA_DRAW_MATERIAL_BUILTIN` and the three soft numbers go, and the trial of the list needs no `M_LiberaSprite_*`.

## 8. Order, and how it is proved

One commit for each, and each can land alone: it changes one renderer in Core, Unity and Godot; Unreal follows after the one-component stack.

1. **Ribbons of the CPU**; the fluid on a ribbon card goes. Built; the fields `mainTexture` and `proceduralTexture` of the package are gone.
2. **An Engine Texture on a Procedural Material**, and the Sprite editor's picture with it. Built.
3. **Sprites**, CPU, Direct and GPU; the soft edges leave the card, and the built-in sprite shaders go. Built: `Converter/Cpu/PlainMaterials.cs` adds the material to the graph before anything is compiled. Core refuses a sprite with neither a Procedural nor an Engine Material.
4. **Metaballs**, CPU, Direct and GPU. Built: `PlainMaterials.cs` has the formula, the only place of it. In Godot an Engine Material that cannot fetch the surface leaves its colour alone.
5. **Ribbons of the GPU** (section 7), after a page of their own here. In Unreal they then also take part in the draw order; today they are drawn after all other translucency.
6. Fog then stands in the Procedural Material alone ("Receive Fog", decided 2027-01-01): see [Opaque and masked](opaque-masked.md#fog).

- **Pictures before and after**, in the running engines, with the scenes of `Tests/Engines` that have a renderer without a material: the same within one step of a screen (1/255), or named with the reason.
- **Number of materials and draws** of 100 effects without a material, from the statistics: not more than today.
- **Godot's Compatibility:** plain sprites and ribbons play there today. Whether a Procedural Material draws each of them is asked before its step.
- **To say in the release notes:** whatever differs in the pictures.

## 9. Ribbons of the GPU: the Procedural Material in the strip's pixels

**Status:** built in Godot (#341) and Unity (#647); Unreal is open. Decided by the coordinator: the strip's shader makes its vertices as today and runs the Procedural Material in its pixels. The mesh stays for an Engine Material only.

### What is there today [read]

| | Without a material | With a Procedural Material | With an Engine Material |
| --- | --- | --- | --- |
| Godot | the strip | **the strip already** (`LgpkTopology.gdshader.inc` with `LIBERA_RIBBON_PROGRAM`, #341) | the mesh |
| Unity | the strip (`LiberaGpuTopologyDraw.shader`, `DrawProceduralIndirect`) | the mesh (`RenderMeshIndirect`) | the mesh |
| Unreal | the strip, in a pass of its own after all translucency | the mesh, as the effect's primitive | the mesh |

That was the state before #647. Godot is the example that ran, and only Unity and Unreal change. The mathematics of the strip is in Core for all of them (`GpuTopologyStrip.lsl`); its vertex function stands three times, in `GpuTopologyDraw.lsl`, in `GpuTopologySurface.lsl` and in Godot's include. The first two become one function that gives a corner (place, normal, U and V, colour, segment, place along it), and each of them only stores it.

### What the pixel needs

| Value | Where it comes from |
| --- | --- |
| UV; side of a cross ribbon | the corner, as in the mesh: U along, V across with the edge that a tight bend has cut (#412). The second plane is another quad with the same UV |
| U in a repeat (Tile) | `view.z` = -1 of the particle's values; the evaluator takes the slope first (#647) |
| Colour | the point's, mixed along the segment. The engine multiplies the result by it, as for every Procedural Material |
| Age, random, custom values | the segment's first point and the place along it; the pixel reads two rows and mixes them (`RibbonMaterialValues.lsl`). Unity and Godot read the rows of the topology's own buffer or image. Unreal reads the texture `GetTopologyValues`, which a master needs in any case |
| Width | no operation asks for it. It is not added |
| Normal, way to the camera, plane of the triangle | the corner's normal, on the side that the strip's reference looks at; *Surface Angle*, *Surface Normal* and *Double sided* need it. No light: a Procedural Material has none |
| Scene behind, water, fog, exposure, fade of a LOD | the same includes as a sprite's pixel. A scene decal falls on neither: both are unlit and, when they blend, write no depth |

### What can be taken from the sprites of the GPU

- **The pixel, whole.** Unity: `LiberaDrawParticle.hlsl` and the passes of the shared shaders, with blend, sides and depth set by the material as today. Unreal: the masters `M_Procedural_Ribbon_*`, which ship.
- **Not the vertices.** A sprite is a unit quad with one matrix. A quad of a strip has four corners of its own, so a matrix cannot say it, and an instance for each of a million segments would fill the engine's scene.
- **Unity:** a strip shader with the passes of `Libera/Sprite` (forward, depth, depth with normals), whose vertex reads points and segments by the number of the vertex. `DrawProceduralIndirect` stays. An opaque or masked ribbon then writes depth, as the mesh does now.
- **Unreal:** a vertex factory of our own that reads the same three buffers; see [Unreal](#unreal-decided-2027-01-02-not-built).

### Unreal, decided 2027-01-02, not built

Read in the source of UE 5.9 and in the plugin; nothing of it has run.

| Piece | How |
| --- | --- |
| The draw | `FLiberaGpuMetaballSurface` stays the primitive of a ribbon. With a Procedural Material it gets a vertex factory `FLiberaGpuStripVertexFactory` in place of its vertex and index buffers, and the topology's own indirect arguments (`Counters`, from word 4). No pass expands a mesh, and its 25 MB are not made |
| The vertex | `LiberaTopologyCornerAt` of Core (`GpuTopologyStripCorner.lsl`), the function that the strip and the mesh use already. The factory's shader only hands its corner to the engine: place, tangent frame, UV, colour, and segment and place along it for the particle values |
| The mirror of an owner | as the mesh today: the primitive turns the sides |
| Until the strips are built | no draw, as the mesh today |
| Mobile, and materials of a project | the mesh's message and nothing else changes: an Engine Material keeps the mesh, because a project's material would need our factory's shaders |

**Which materials get its shaders.** Unreal asks each factory for each material and has no mark that a plugin can add. So the eight ribbon masters get two marks that no project sets together, *Used with Lidar Point Cloud* and *Used with Virtual Heightfield Mesh*, and the factory compiles only where it finds both. The factories of these two marks are in plugins that are off by default, so as a rule the marks bring no shaders of their own. The engine also needs its default materials with every factory, for the time in which a master compiles; they are part of the number below.

**With the draw list and without it.** A ribbon stays a primitive of its own in both cases: it is one indirect draw with its own buffers, so there is nothing to join. It takes one thing from outside, its place in the order.

- Without the list: the effect's sort priority and the order of its card, by the function that the mesh's primitive uses today.
- With the list: the same two numbers from the ribbon's entry. The list's executor sets them and never sees the strip's buffers.

So the factory, the shader, the masters and the primitive are the same, and the only difference is who calls the setter.

**To measure before it lands**

1. The number of added shaders: those of the eight masters and of the default materials, with the plugin in and out.
2. The first ribbon with a cold cache, today and after, as the time until it is seen and the longest frame. A player sees it as a stall, so it must not be longer than today.
3. The pictures of every sample with a GPU ribbon, before and after; the changed ones go to the user.
4. The time of the card for one long ribbon: the expansion goes, and the vertex shader reads three buffers for each corner.

### Order among what is transparent

Unity and Godot: as today, by the effect's queue and priority. Unreal: the ribbon is an element of the effect's primitive, so it has the effect's sort priority and the order of its card, where today's strip is drawn after all other translucency. That is a difference in pictures, and the release notes say it.
With the draw list (#574) Core names the ribbon as it names a sprite. Unreal's part is designed for both cases and is started when the trial of that list is decided. One thing was seen there that belongs to the list and not here: two systems of GPU sprites with the same order change places in Unity.

### The limit

The mesh holds 65,536 quads (`kLbRibbonSurfaceMaxVertices`); a cross ribbon has two a segment. What is past it is not drawn, and **nobody tells the author** [read]: no counter, no message, no line in the limits page. After this step only an Engine Material has the limit, and Core says it once for each play: the card, how many quads it can have, and that a Procedural Material has no such limit. The number is known when the effect is made, so nothing is read back.

### Steps

1. The message, in Core, for the mesh (`gpu_payload::ribbonMeshNotice`, in the warning that every engine asks a host for; limit `gpu-ribbon-mesh`). Built. A Procedural Material on a GPU ribbon still has the mesh in Unreal until step 4, and the message speaks of it there too: Unreal says so when it asks (`SpawnableHost::rendererWarning(true)`); step 4 takes that word away.
2. One corner function in Core's shaders, with equal pictures: `GpuTopologyStripCorner.lsl`. Built.
3. Unity: Procedural Materials on the strip, `LiberaProcedural.shader` with the keyword `LIBERA_RIBBON_STRIP` (`LiberaDrawVertex.hlsl`). One side or both is the pixel's question, as in Godot. Built.
4. Unreal, as a landing of its own, after the decision about the draw list.
5. The compiler adds the plain material to a GPU ribbon without one. `LiberaGpuTopologyDraw.shader` goes, and Godot loses its branch without a program. This comes after step 4: before it, a plain ribbon in Unreal would get the mesh and its limit.

**Questions, red or green before each:** the pictures of `ribbon_drawn`, `ribbon_material`, `ribbon_repeats`, `gpu_topology` and `topology_ribbon`; a ribbon of 70,000 segments, whose end is seen (red today with a Procedural Material in Unity and Unreal); in Unreal a sprite of a later card in front of the ribbon (red today without a material).
