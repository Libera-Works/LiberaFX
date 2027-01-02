# Light Renderer: particles light what is around them (#150)

Status: design, 2026-12-23, revised the same day. The fake light was tried in a throwaway Godot
project (pictures and GPU times, §7.2 and §7.4); no engine plugin draws it yet. The decisions of the user are in §12.

A renderer card that puts light into the scene: the ground under a trail's head brightens, a wall flickers beside a fire. One card, two
kinds of light: a **fake light** that is drawn over the finished picture, and an **engine light**.

**The user's direction** (2026-12-23): for effects a fake is nearly always good enough. The fake light has one shape, the sphere.

**Decided before, and still valid** (user, 2026-12-21, #354): the light of an effect is normally a glow ball, a soft additive sprite.
This card does not change that. It is for the few effects where the surroundings must react. No existing effect gets it by itself.

## 1. What exists already

Searched on `batch/15` (7215ed3f1), all branches and the issues, for light renderers, point lights and omni lights.

| What | Use for this card |
| --- | --- |
| No light code, no other issue about it. Four migration pages say "No light renderer yet (#150)" | They change with the first stage |
| **Decal card** (#171, #175): particles place engine objects from CPU rows; GPU particles through a readback of rows | The nearest relative. Same path, same limits (one place for all cameras, no fade between LOD bands) |
| **`RendererFrame`** (#302 R1, written on `feat/302-r1`, not landed): Core reads the particles, runs the Render Graph, converts to the host's axes and units | The card uses it. It accepts only the kind Project today; the light kind is added |
| **Fluid 3D's box** in Godot: drawn over the scene in a Compositor callback, by rasterizing | The way for the fake light. It works in Mobile too, where a compute shader cannot write the picture |
| **Lit smoke** (#349, `feat/349-lit-smoke`): scene light by its own grid; stage 5 plans at most 4 point lights | Takes its lights from the list of §3 (§8) |
| Renderer rows (#391, designed) | Two new features (§5) |
| Render target slots (#112), which #150 proposes for fake lights | Parts of them carry the sum of the fake lights; a target "Light" for other renderers is a later step (§7.7) |

## 2. The card

`Light Renderer` for CPU Particle, `Direct Light Renderer` for Direct Draw, later the same for GPU Particle. Target: Framebuffer only.

**Render Graph outputs** (can change per particle and over time, like on every card)

| Output | Type | Default | Meaning |
| --- | --- | --- | --- |
| Position | Position | the particle's position | Centre of the light |
| Color | Color | the particle's colour | Alpha multiplies the light, so a particle that fades takes its light with it |
| Brightness | Float | 1 | 1 = a white matte surface that faces the light at 1 m looks as bright as white |
| Radius | Length | 3 m | Nothing beyond it is lit. It is also the cost: the area on the screen |

**Settings on the card**

| Setting | Default | Meaning |
| --- | --- | --- |
| Light type: **Fake light** / **Engine light** | Fake light | Fake: drawn over the picture, many at once, no shadows. Engine: a real light of the engine, few at once |
| Light from: **Each particle** / **The whole group** | The whole group, from stage 5 on; until then the setting does not exist and it is each particle | §2.1 |
| Engine lights at once | 8 | How many particles may be engine lights. Fake lights need no such number |

**Why Fake is the default:** it is cheap with many lights, it looks alike in every engine because it is one shader, and it does not use up
the engine's lights, of which some renderers show 8 per object. Decided by the user with the pictures of the trial.

**Where a renderer cannot draw the fake light, the card makes engine lights instead**, at most the number on the card, by the rules of §3. So
it always does something sensible. The first time this happens, the log says so once. An engine light never becomes a fake one.

Nothing else at first; what was left out, and why, is in §7.3.

- There is no Material pin. A light has no picture.
- **Why these defaults look right untuned:** the colour is the one the particle already has, and the whole group gives one calm light.
- **Known danger: hot spots.** The falloff is 1 / distance², so a spark 5 cm above the floor makes a small, very bright spot. The three
  engines offer no common setting against it. A fake light has a minimum distance (§3), so it is safe. For engine
  lights the first pictures show whether Core has to dim a light close to a surface.

### 2.1 The whole group

It adds everything up: colour × brightness of all living particles is summed, the place is their average weighted by
light, the radius is the largest radius plus the spread of the group. 200 sparks become one light that flickers as the sparks do. From
far away it equals the 200 lights. Near a wide group it is wrong, and then "Each particle" is the right choice.

## 3. Which particles win: decided in Core

One function in Core, used by all engines and by the tests: `liberafx/engine/Renderer/LbLights.h`, C ABI `libera_light_card_*`.

**One card object for every engine** (#574, `LightCard`), for CPU and GPU particles. Once a frame the engine says whether some camera draws
the card and, where it cannot draw fake lights, why. Core answers with one of three: no lights; fake lights; engine lights, because the
card asks for them or because the renderer cannot draw fake ones (then with one line for the log). An engine light comes with its colour
split into a tint and a strength. For the engine lights of GPU particles Core also says when it needs the rows of the Render Graph, by a
ticket; rows that were asked for before the lights went out are left out. The engine only draws the answer.

**Step 1, per card and effect instance**, for engine lights ("Engine lights at once" = N)

1. A particle takes part when all its values are finite and light × radius is above 0.
2. Score = luminance(Color × alpha × Brightness) × Radius². That is roughly how much light it puts on the scene.
3. The N highest scores win. Equal scores: the older particle (lower id) wins.
4. **A chosen light stays** until a challenger is 1.25 times stronger. Without this, flickering sparks would change places all the time.
5. When a light changes to another particle, the old one fades out and the new one in, over 0.1 s of effect time. Birth and death are
   not faded: the particle's own colour does that.
6. A chosen particle keeps its **slot** (0 to N − 1). Engines tie objects and history to the slot, so no light jumps across the scene.

**Fake lights are not chosen**: every living particle is one, up to 4,096 per card. Above that the strongest win, without staying and fading (`LightFrame::update` with `all`). One camera draws up to 65,536 of them, all cards together; when it reaches that number, the log says so once.

**Step 2, for the whole game** (stage 5): all chosen engine lights of all effects compete for a number that the game sets, 64 at first. Score
× (radius / distance to the nearest camera)², at most × 1. The same rule of staying and fading. Without this, 100 hits with 8 lights are
800 lights. `0` switches the card off everywhere.

**The list.** One entry per light: its slot, the place in the world in double, the radius, and linear RGB with brightness, alpha and the
fade already multiplied in. There is one list for all cameras, never one per camera. It is ready before the engines draw and before the smoke's
light grid (§8) is computed in the same frame; stage 1 checks per engine that this order is possible.

**One falloff function**, in Core and in the shared shaders: `light(d, radius, minimum)` = `(1 − (d / radius)⁴)² / max(d, minimum)²`, and 0 beyond
the radius. The minimum belongs to the reader, not to the list: smoke needs about half a cell of its grid, the fake light another one, and an engine's own lights have theirs built in.

**Choosing for a box** is a second call with the same rules of staying, fading and slots: the N lights that bring the most light to the
nearest point of a box. So a strong light 20 m away does not push out a weak one inside. Smoke uses it (§8).

**Input and result.** The same particles and time steps give the same lights in every engine. The rule keeps a state (who was chosen), but
it is drawing only: the simulation, signals and replays never see it. Step 2 depends on the cameras and is not part of that promise.

**No refusal.** N is not limited beyond a guard against broken files (4,096). The card shows the cost in words: "up to 8 lights; Godot
Mobile and Unity URP Forward light one object with at most 8".

## 4. Quality levels

No new setting is needed. The card is a row of the Quality and LOD table: off at Low, or only within 20 m. Two cards with different
numbers and different rows give "8 on High, 2 on Medium". The game-wide number can be set per quality tier by the game.

**Near an engine light, far away a fake one** (a common use): two cards on the same particle, one with the near band and one with the far band. The
rows give the switch today, but **not the fade**: LOD Fade exists only for materials, and a light has none. Stage 5 lets both kinds of light take
the fade as a factor on their brightness, always, without a setting. While they fade, the two add up to about one light.

- A fake light is drawn per camera, so it follows each camera's own band. An engine light is one object for all cameras, like a decal: it is
  on while some camera's band draws it, and takes the strongest fade.
- A Render Graph that reads the camera follows the one camera that decals use. A server without graphics (#390) makes no lights.

## 5. What each engine can do

**S** = read in the engine's source or official documentation (list in §13). **?** = not checked. Nothing was run.

| Renderer | Engine light | How | Limits | Fake light |
| --- | --- | --- | --- | --- |
| Unreal Deferred | yes (S) | `GatherSimpleLights` of a scene proxy: a public call that takes a list of lights, no component per light | No shadows, except through MegaLights. Drawn one by one: clustered shading is off by default in 5.9 | yes (planned), with the engine's normals |
| Unreal Forward | yes, but not with an orthographic camera | the same list goes into the light grid | a grid cell holds a limited number. Orthographic: none, the engine's own point light neither (5.9, measured 2026-12-28: 0.69 brighter in perspective, 0 without). Its base pass looks for the cell with `SvPosition.w` (`BasePassPixelShader.usf`), which is 1 there | yes (planned), normals from the depth |
| Unreal Mobile | Deferred path: yes (S). Forward path: **off by default** (S) | the same | Forward needs `r.Mobile.Forward.EnableParticleLights` in the project; without it the engine ignores the list silently, so our plugin must warn | ? |
| Unity URP | yes (S) | a pool of `Light` components | per camera 256, on phones, WebGPU and OpenGL 32, on the oldest phones 16. Forward: 8 per object | yes (planned); needs the Depth Texture and our renderer feature |
| Unity Built-in | yes, **other falloff** (S) | the same pool | `pixelLightCount` per object in Forward; each light draws the object once more (?) | yes (planned); switches the camera's depth texture on |
| Godot Forward+ | yes (S) | `omni_light_create` on the RenderingServer, no nodes | 512 lights, decals and probes together in view | yes (planned), with the engine's normals |
| Godot Mobile | yes (S) | the same | 8 per mesh, 256 in view | yes (planned), normals from the depth |
| Godot Compatibility | yes (S) | the same | 8 per mesh, 32 a frame; both can be raised | **no**: no Compositor. Engine lights instead |

**Two features for the table of #391:** `engineLights` and `fakeLights`. A card needs the one of its Light type.

- `fakeLights` in Godot Compatibility is `limited`, not `no`: the card is not grey, because it lights the scene with engine lights. The note
  says: "Drawn with engine lights here, at most 8 per card."
- `engineLights` is `yes`, or `limited` with a note for the limit per object, for Built-in's falloff and for the setting of Unreal Mobile.
- Every cell starts as `from: code`, or as `unknown` where the table above says "?". It changes to `run` when an engine test has drawn there.
- An engine of one's own that knows neither: the light is left out, warned about once and counted, and the rest of the effect plays.

**The falloff is one formula in three engines** (S): `(1 − (d / r)⁴)² / d²`. URP uses it as it is, Godot with attenuation 2, Unreal with exponent 0
(with 1 cm² added to d²). So Core gives colour and radius, and the glue only multiplies:

| Engine | Colour value for brightness 1 |
| --- | --- |
| Unreal | π × 10,000 (it divides matte light by π and counts in cm) |
| URP | 1 |
| Godot | energy 1, attenuation 2; with physical light units another factor |
| Unity Built-in | its curve is a texture over d / r, not 1 / d². The factor is fitted to one distance; near and far differ |

These factors are read from formulas. The engine test of each stage measures them: a white wall at 1 m.

- **Exposure:** real lights follow the camera's exposure like every light of the scene. That is right here, unlike for glowing sprites.
- **Baked light:** the lights are real-time only. Godot's bake mode is off. Its fog energy is 0, which its documentation advises for short effects.
- **What is lit:** what the engine lights. LIBERA FX's own sprites are unlit and do not react.
- **Unreal culls by the primitive:** the lights come from a scene proxy, so its box must hold all light spheres. Otherwise the light on
  a wall goes out when the effect leaves the screen.

### 5.1 MegaLights in Unreal: not offered

Decided by the user (2026-12-23): no option, neither on the card nor in the Unreal project settings. Our engine lights leave `bAllowMegaLights` and `bMegaLightsCastShadows` of the light list at the
engine's default, off (the same in 5.8 and 5.9). Nothing is tested or documented for it. A project can still set `r.MegaLights.SimpleLightMode` itself; that is the engine's matter.

## 6. GPU particles

**A fake light needs no way back to the CPU.** The rows that the Render Graph writes on the GPU are the instances of the draw, as for a GPU sprite.
There is no delay, and the count does not matter to the CPU. This is one more reason for the default.

An **engine light** is a CPU object, so the GPU has to report back. The two choices of §2.1 differ strongly:

| | Each particle | The whole group |
| --- | --- | --- |
| On the GPU | the Render Graph writes one row per slot, as for decals | one shared shader (`LightReduce`) adds the rows up |
| Read back per frame | one row per slot: 10,000 slots × 9 floats = 360 KB | **32 bytes**, for any number of particles |
| Then | Core chooses by §3 | done |

- Both arrive **2 to 3 frames late**, with the ring of 3 that never waits (as for #140 and GPU decals). A spark at 10 m/s is then up to
  0.5 m ahead of its light at 60 frames a second. A group's average hardly shows it.
- The rows (decals and engine lights) already hold the movement of the owner at the time they were made: the Render Graph applies the Draw Matrix on the GPU.
  The plugin only adds the coordinate basis and the instance origin, which never change while the effect plays, so there is no place to keep beside a request.
- Stop and Restart throw the GPU runtime away with its ring in all three engines. Rows on their way never appear at the place of the next play.
- A flash of 0.1 s comes noticeably late. The page will say: use a fake light, or a Direct
  Draw, which runs on the CPU. Both have no delay.
- When the readback is busy, engine lights keep last frame's values. When the effect ends, they go out at once.

## 7. The fake light

**One sphere volume per light**, all of a camera's lights in one instanced draw, from one shared shader (`ScreenLight`, Shader SDK). For every pixel that a sphere covers, the shader
reads the scene's depth, finds the surface behind the pixel, and adds `light(d, radius, minimum) × (N · L with wrap) × colour`.
Where the sum goes, straight onto the picture or first into a target of its own, is §7.4.

### 7.1 Two ways compared

n = lights, P = pixels of the screen, a = share of the screen that one light covers. Nothing was measured.

| | **Sphere per light** (chosen) | Tiles of 16 × 16 in a compute shader |
| --- | --- | --- |
| Hundreds of small lights (a = 0.1 %) | n × a × P: 300 lights shade 0.3 screens | the same shading, plus sorting n lights into about 8,000 tiles, plus writing every pixel once |
| Few large lights (a = 60 %) | 5 lights shade 3 screens, and blend 3 times | 3 screens, but the picture is read and written once. **Better here** |
| No light in view | no pixel | the pass still runs, unless the CPU knows |
| Needs | drawing over the picture. All renderers with a screen pass | a picture that a compute shader can write. Not Godot Mobile |
| Parts to maintain | one vertex and one pixel program | a light list, a tile pass, a shading pass, a limit per tile |
| GPU particles | the rows are the instances | a buffer of rows and a count for the tile pass |

**Chosen: a sphere per light.** Effects have many small lights that live shortly, and that is its strong side. It costs nothing when nothing is seen, it is far
simpler, and it runs in Godot Mobile. Its weak side, several lights that fill the screen, is visible on the card as Radius, and the group light makes one of many.

Details: the **back** of each sphere is drawn without a depth test, so it works with the camera inside. A pixel whose surface is outside the sphere is dropped
early. A sphere whose back is behind the far plane is clamped to it.

### 7.2 The colour of the surface: decided with the trial

Light has to be multiplied by the colour of the surface, and only deferred renderers keep it. The trial (Godot 4.8, Forward+ and Mobile, before Core and
the plugin) showed five ways to guess it beside an engine light: a dark and a bright room, a black floor beside a white one, a coloured floor, a light
at and in a wall, 200 small lights, and a camera that moves into the sphere.

**Decided (user, 2026-12-23): way 5.** The hue comes from the picture as it is before the light, the brightness is a fixed grey that gets weaker where the picture is
almost black. With `c` the linear picture and `t` its largest channel:

`surface = 0.4 × (c + 0.004) / (t + 0.004) × (0.2 + 0.8 × t / (t + 0.006))`

- It needs a **copy of the picture**, because a picture cannot be read while it is drawn on.
- **Known weak points:** a black floor still glows (red 71 of 255, an engine light gives 27; the plain hue gives 151). "Almost black" is a fixed number, so a
  very dark room and a black floor look the same to it. A light whose centre is inside a wall shows a bright spot.
- **Normals:** the engine's where it has them (Forward+), else from neighbouring depths. The second shows the flat faces of low-poly models.

**Order in the frame:** before translucent objects, so glowing sprites are not taken for a surface colour. With MSAA in Godot the picture can only be changed
after them, or by writing the multisampled picture itself (§7.6).

### 7.3 Values such lights often have

| Value | Taken? | Why |
| --- | --- | --- |
| Wrap: light goes around the object a little | **Yes, fixed, no setting** | Soft light suits effects, and it hides coarse normals. The amount is found in the trial, about 0.25 at first |
| Falloff strength | No | It must stay equal to the engine light, or the change from near to far shows |
| Glow in the air inside the sphere | No | The glow ball of #354 does it, with a look the author controls |
| Fade with distance | No setting | The LOD rows do it, and a small sphere far away costs little |
| Shine (specular) | Left out | Needs roughness, which most renderers do not hand out |
| Flicker, colour temperature | No | Curves, noise and colours in the graph do it |
| Other shapes (cone, box, tube) | No | Decided: sphere only |

### 7.4 Each light onto the picture, or a sum first: the second trial

An idea of the user (2026-12-23): draw all fake lights into a target of their own and put the sum onto the picture once. Tried in Godot 4.8 at 1920 × 1080 with way 5.

- **Each:** every light is blended onto the picture (§7 as first written).
- **Sum:** the lights go into a target (half floats); one pass over the screen multiplies the sum by the surface colour.
- **Half:** the same with a target of half the width and height. A small pass first writes one distance and one normal per small pixel. At the end each
  pixel mixes its four neighbours, weighted by how close their distance is to its own.

GPU milliseconds of these passes with the copy of the picture, by the engine's timestamps. Median of 60 rounds in changing order, in brackets the middle half; RX 6700 XT, while the PC
did other work:

| Lights | Forward+ each | sum | half | Mobile each | sum | half |
| --- | --- | --- | --- | --- | --- | --- |
| 1 small | 0.05 (0.04–0.07) | 0.07 (0.06–0.10) | 0.11 (0.09–0.15) | 0.05 (0.04–0.14) | 0.11 (0.07–0.20) | 0.13 (0.10–0.19) |
| 8 small | 0.06 (0.05–0.08) | 0.11 (0.09–0.16) | 0.12 (0.10–0.15) | 0.09 (0.07–0.13) | 0.16 (0.12–0.20) | 0.18 (0.14–0.23) |
| 30 small | 0.12 (0.10–0.15) | 0.15 (0.12–0.19) | 0.14 (0.12–0.16) | 0.17 (0.14–0.22) | 0.20 (0.16–0.25) | 0.21 (0.15–0.28) |
| 200 small | 0.51 (0.51–0.53) | 0.38 (0.38–0.39) | 0.18 (0.18–0.21) | 0.52 (0.51–0.53) | 0.44 (0.44–0.53) | 0.19 (0.18–0.20) |
| 1,000 smaller | 0.64 (0.63–0.66) | 0.49 (0.49–0.50) | 0.22 (0.22–0.25) | 0.62 (0.61–0.62) | 0.52 (0.52–0.52) | 0.23 (0.22–0.23) |
| 8 large | 0.44 (0.44–0.46) | 0.33 (0.32–0.36) | 0.16 (0.16–0.21) | 0.50 (0.48–0.53) | 0.44 (0.43–0.50) | 0.17 (0.16–0.26) |

- **Half costs about 0.06 to 0.1 ms more for a few small lights and a third for many or large ones.** Around 30 small lights they are level; there the spread
  hides the difference. A part of that gain is that distance and normal are found once per small pixel and not once per light.
- **The pictures look the same.** Times 8, the difference to "each" is a thin line along edges, at most one or two pixels wide.
- In **Mobile** the sum looks better: its picture has 10 bits per channel, and eight blended lights add up their rounding to coloured bands. The sum is rounded once.
- Only a sum can be **cut into steps** for a toon look.
- **No light in view: no pass, no copy, 0.00 ms** in all three. The targets are made at the first light and can be freed when none was seen for a while.
- Memory at 1920 × 1080: two half-size targets, 4 + 4 MB (the trial used 4 + 8), beside the copy that way 5 needs anyway.

**Decided (user, 2026-12-23): the sum is the one way, and the game chooses its size at runtime** (§7.6, "Size of the sum"); in Full HD it is half by default. It replaces "each"; there is no second path to maintain. It takes away the one weak side of §7.1, large lights, and its fixed price is small.

**Not tried:** a real phone, where one more target can cost more than here; several cameras; Unreal and Unity.

### 7.5 What the docs must say plainly

- **No shadows. The light goes through walls and floors**: a light in one room also lights the next one, within its radius. Keep the radius small
  near thin walls. This holds for the fake light and, at first, for engine lights.
- It lights only what the camera sees. Reflections, light probes and mirrors do not know it.
- Translucent objects are not lit.

### 7.6 Plan for stage 2: one sum per camera

**One owner.** Each engine has one light pass for the whole game. All effects register their fake lights with it, and GPU particles later draw their rows into the
same target. On the main thread, before the frame is drawn, the owner makes one list per camera. The render side only draws lists; it decides nothing.

| Case | What happens |
| --- | --- |
| Several cameras, split screen | Each camera has its own list, targets and pass. The targets have the size of that camera's picture and are kept with it |
| Another world or scene | A light is only in the lists of cameras that see its world |
| Render Views | A light is in the list of a camera that draws its Render View, by the same test as sprites |
| LOD bands, quality tiers | Asked per camera, so two players at different distances each get their own band. The fade of stage 5 multiplies the brightness in that camera's list |
| Render Graph that reads the camera | At first one camera for all, as in stage 1. One list per camera would allow one evaluation per camera later |
| Preview in the engine's editor | It must appear there too. Godot hangs its passes on a camera's Compositor, and the editor's camera is not ours: to be tried first |
| A camera that draws only render targets (distortion slots, §2) | No list, no pass |
| A light behind the camera | In the list while its ball reaches in front of the camera's plane, for a perspective and an orthographic camera alike (`LbFakeLight.h`) |
| No light in a camera's list | No pass, no copy for that camera. Its targets are freed after a while (about 2 s) |

Hooks: Godot, a Compositor effect of its own for each camera, because one Compositor may be shared by two cameras and then the list must be found by the camera that is drawn; Unreal, a scene view
extension, which knows the view; URP, our renderer feature; Built-in, a command buffer per camera. Only Godot's hook was run.

**Size of the sum.** One ratio for the whole game, for example from its graphics options. The user's reasons: it can be lowered as far as nothing looks wrong; and at 4K light may well be smaller, while the same project goes out in 4K and in Full HD. So one fixed
number per project is wrong by itself, and the default is **automatic**. It has the same name and meaning in all engines, and the author of
an effect does not see it.

| Point | Rule |
| --- | --- |
| Name (proposal) | `FakeLightResolution`: width and height of the sum against the picture. **0 = automatic, the default**; any other value is a fixed ratio |
| Start value | the project setting of the plugin. It is only read at the start |
| At runtime | set at any time from the game's thread; it holds for all cameras from the next frame on. The game can call it when it changes its quality tier |
| Steps | **whole steps only: 1, 1/2, 1/3, 1/4.** A value between them goes to the nearest step, and of two equally near ones to the larger. Below the smallest step it is the smallest, above 1 it is 1; a negative or a not finite value is refused and changes nothing |
| Read back | the step that is really used, asked for a camera or view, because automatic can differ between them |
| One rounding | in Core, with a C ABI, so three plugins and an engine of one's own agree |

**Automatic** follows the number of pixels that a view really renders, after the engine's own scaling. What counts for the look and the cost is the size of the sum in pixels: 4K at 1/4 and Full HD at 1/2 are both 960 × 540.
The numbers are a first proposal; the pictures of stage 2 fix them.

- `lines` = √(width × height × 9 / 16), so 1080 for Full HD. It uses the area and not the height, so an upright phone and a wide half of a split screen are judged fairly.
- Up to 360 lines the step is 1. Above that it is 1/n with n = `lines` / 540 rounded, at least 2 and at most 4.

| View | lines | Step | Sum |
| --- | --- | --- | --- |
| Small capture 256 × 256 | 192 | 1 | 256 × 256 |
| Quarter of a Full HD split screen, 960 × 540 | 540 | 1/2 | 480 × 270 |
| 1280 × 720 | 720 | 1/2 | 640 × 360 |
| Half of a Full HD split screen, 1920 × 540 | 764 | 1/2 | 960 × 270 |
| 1920 × 1080 | 1080 | 1/2 | 960 × 540 |
| 2560 × 1440 | 1440 | 1/3 | 853 × 480 |
| 3840 × 2160 | 2160 | 1/4 | 960 × 540 |

- **Each view follows its own size**: two halves of a split screen, or a small capture beside the main picture, have steps of their own.
- **While the engine changes its render size**, a view keeps its step until `lines` / 540 is 0.1 past the limit. Between 1/2 and 1/3 that means: smaller above 1404 lines, larger again below 1296. So it cannot jump to and fro.
- **Can the switch be seen?** Expected: the light itself keeps its brightness, and only the pixels at edges and very small lights change, in the same moment in which the engine changes its own picture. Not tried. If it shows, the
  automatic step follows the largest size of the last seconds instead.

- **Why whole steps:** with 1/n every small pixel stands for exactly n × n pixels and takes its distance and normal from one of them. With a ratio such as 0.4 the small pixels stand for 2 or 3 pixels in turn, so the
  errors at edges form a pattern that moves with the camera. This is reasoned, not tried.
- **1 is no second path:** the same passes run with n = 1.
- **A change makes the targets anew, once per camera.** It is not meant for every frame.
- **The engine's own render size** (dynamic resolution, upscaling) is what the ratio refers to, not the window. The size is read for each camera and frame. So that a size that changes all the time makes nothing anew, the targets are
  kept for the largest size seen, and only a part of them is used.
- The memory falls with the square: at 1920 × 1080 about 33 MB at 1, 8 MB at 1/2, 4 MB at 1/3 and 2 MB at 1/4 (planned formats, without the copy of the picture).

**Before the smallest step is fixed**, stage 2 extends the trial: 1, 1/2, 1/3, 1/4, and 1/8 to see it break. Each with few and with many lights, small lights, toon steps, thin things in front, a near zoom and in motion, because
small ratios flicker there first; and the GPU time of each. All of it at **1920 × 1080 and at 3840 × 2160**. 4K at 1/4 and Full HD at 1/2 are compared side by side at the same size on the screen, because their sums have the same
pixels; 2560 × 1440 at 1/2 and 1/3; and one series in which the render size falls and rises over a limit, to see the switch. The smallest value that is offered comes from these pictures. Lights smaller than a few small pixels are the case to watch.

**Drawn with the real card** (Godot 4.8, Forward+, no MSAA, the effect paused; 40 thin bars, boxes and balls; one effect and 25 effects; the usual view, far and near). Share of pixels that differ from the full size by more than 32 of 255:

| View | 1080: 1/2 (automatic) | 1080: 1/3 | 1080: 1/4 | 2160: 1/2 | 2160: 1/3 | 2160: 1/4 (automatic) |
|---|---|---|---|---|---|---|
| Usual, one effect | 0.023% | 0.106% | 0.104% | 0.013% | 0.026% | 0.031% |
| Near, 25 effects | 0.029% | 0.097% | 0.116% | 0.016% | 0.046% | 0.051% |
| Far, 25 effects | 0.002% | 0.008% | 0.009% | 0.001% | 0.006% | 0.007% |

- **1/4 stays the smallest value.** The differences are at edges. In 1920 × 1080 thin bars look broken into pieces at 1/3 and 1/4, so the automatic step does not go there.
- **Camera creeping sideways, 24 pictures:** pixels that jump there and back by more than 0.2, with 25 effects. 1080: 1.27% at full size, 1.24% at 1/2, 1.51% at 1/3 and 1/4. 2160: 1.26% at full size, 1.24% at 1/4. So the automatic steps do not flicker more than the full size.
- **Not drawn yet:** 1/8, toon steps, 2560 × 1440, a render size that moves over a limit, and Mobile. **Not measured:** the GPU time.

**MSAA** (tried in Godot 4.8, 4×, thin bars before a lit wall):

- With the engine's resolved depth, single lights and the sum both draw **dark outlines** around every bar. The likely cause: at an edge that depth fits neither surface.
- **What works in Forward+:** the small pixels read the first sample of the multisampled depth, and the end pass runs **once per sample** and writes the multisampled picture. Each sample then takes the light of its own
  surface, and the bars look like under the engine's light. Only the sum can do this at a small price; its time was not measured.
- **Limit: edges at 1/2 with MSAA 4× are less exact than without** (#558, one box between lights, Forward+). 154 pixels differ from the full size with MSAA and 1 without; before the last pass weighed the normals it was 211 and 64.
  The likely cause, read from the code and not measured: the small pixels hold the light of the first sample only, while the last pass runs for each sample. At an edge a sample can lie on a surface that none of its four small
  pixels has seen, and then it takes the light of the other surface. That the normals come from the depth with MSAA is not enough to explain it: Mobile without MSAA does that too, and 8 pixels differ there.
- **Mobile with MSAA is open:** before translucent objects nothing appeared, neither single lights nor the sum, and the engine warns that it cannot resolve the depth there. To try: the pass after translucent
  objects. If that fails too, the card makes engine lights there, as in Compatibility.

**Thin things in motion** (tried: 60 bars of 3 to 6 mm, the camera creeps sideways, 24 pictures). Counted were pixels whose brightness jumps there and back by more than 0.2:

| | Engine light | Each | Half |
| --- | --- | --- | --- |
| Forward+ | 5.3 % | 5.3 % | 5.1 % |
| Mobile | 5.3 % | 5.0 % | 5.0 % |
| Forward+, MSAA 4×, per sample | 2.2 % | – (outlines) | 2.3 % |

So half size adds no flicker here; what flickers is the missing antialiasing. Single pixels do get the wrong light more often than with single lights (largest 0.1 % of errors: 0.44 against 0.17 in Forward+).
Leaves with holes and temporal antialiasing were not tried. The engine test of stage 2 keeps this scene.

**Toon steps** cut the sum of all lights, so they belong to the whole picture, not to a card. Place: LIBERA FX's project settings in each engine, "Fake light steps" (0 = smooth, the default), and one
call for the game that changes it while playing. In the shader it is a line; the price is a setting, a call, a page and a test in three engines. **Left out of the first version**, added when somebody needs it.

**Closing the program.** The trial crashes while Godot closes, after all pictures were written. The cause is not known. Before stage 2 is handed in: find out whether it comes from freeing the targets
or from the script, and test closing the game and reloading the plugin while lights are on.

**Built in Godot (stage 2).** `Core/Shared/Shaders/FakeLight` has four passes: a copy of the picture, one normal per small pixel, the sum, and the sum onto the picture. `LiberaFxGodotFakeLights.cpp` gives
every camera its list on the main thread, `LiberaFxGodotFakeLightPass.cpp` draws. What differs from the plan above:

- Only the far side of a light's ball is drawn, so the light stays when the camera is inside it or its near plane cuts it (#558).
- Only the normal is stored per small pixel (10 bits per channel). The distance is read from the engine's depth again, because half floats are too coarse for it far away. At 1920 × 1080 and 1/2 the two targets take 2 + 4 MB.
- The last pass weighs the four small pixels by distance and, at a crease (their normals differ), also by the pixel's own normal: the two sides of a box's edge are equally far away but not equally lit (#558).
- When the render size changes, the targets are made anew. Godot makes all its own buffers anew in that moment too, so keeping larger ones would save nothing there.
- The game's call is `LiberaFxQuality.set_fake_light_resolution`, the start value `libera_fx/quality/fake_light_resolution`; the rule for the step is Core's `fakeLightStep`, C ABI `libera_fake_light_next`.
- The engine's normals and, with MSAA, its resolved picture are asked for only while a camera has lights.
- Mobile with MSAA makes engine lights, as Compatibility does.
- The camera of Godot's own editor is not served yet (the open point on previews above).

**Built in Unity, URP (stage 4, first part).** `LiberaFxFakeLights.cs` has the lists and records the four shared passes, `LiberaFxFakeLightPass.cs` puts them into URP before transparent objects.
`LiberaFakeLightsVerification.RunUrp` compares the floor of Godot's smoke with the formula.

- No renderer feature is needed: the pass adds itself to a camera that sees a light and asks for the depth texture. A camera without a light records no pass; the test counts them.
- The copy of the picture has the picture's own format. A linear copy of an 8-bit picture (HDR off) lost the hue of dark places, and the light made that strong: green and red patches.
- The normals always come from the depth, also where URP has normals. XR in one pass for both eyes is not handled and not tried.

**Engine lights in Unity** (`LiberaFxEngineLights.cs`): one point light per slot under the effect, no shadows, no bounce. URP lights a matte floor as the formula says
(measured: 1.02 to 1.04 of it, the rest is the shine of a rough surface). Built-in keeps its own curve: measured it is `1 / (1 + 25 (d / range)²)` with an end from 0.8 of the range on. Strength 32 / radius² and
0.88 of the radius as the range make it equal to Core's falloff at half the radius (0.8 of it at a third, 1.6 at 0.7).
Where a graphics card cannot read a buffer in the vertex shader, a fake light becomes an engine light, with one line in the log.

**Built in Unity, Built-in pipeline.** `LiberaFxFakeLightBuiltin.cs` puts the same passes into a command buffer at `BeforeForwardAlpha`, only at a camera that sees a light. `LiberaFakeLightsVerification.RunBuiltin` runs the same checks, and the deferred path.

- The light reads the picture and changes it, so the camera draws into a texture meanwhile (`forceIntoRenderTexture`), and its depth texture is asked for. In the deferred path the depth has another name (`ResolvedDepth`).
- Cameras that share a target texture draw into parts of it: the copy takes the camera's part, and the last pass counts its pixels from there. Two cameras side by side in one target (split screen) are tested in both pipelines, with and without MSAA. Not tried: such a camera with an image effect, and split screen drawn to the screen itself instead of a target texture.

**Unreal and MSAA: read in the engine sources on 2026-12-26 (5.8, 5.9, URP 17), not run.** This holds until a test has shown it.

| Question | Read |
| --- | --- |
| A public place in Unreal | `IRendererModule::RegisterPostOpaqueRenderDelegate`, one hook for every renderer. Deferred, Forward, and Mobile Deferred in several passes: before translucent objects |
| Unreal Mobile Forward, and Mobile Deferred in one pass | The same hook comes **after** translucent objects, so the light also brightens glowing sprites. Drawn there anyway and called `limited`; the picture of the portal decides |
| Unreal Forward with MSAA | **Run on 2026-12-28 (5.9, D3D, 4×): open.** At the hook the engine's resolved depth reads 0 in every pixel, and so does each of the four samples; with one sample both are right. The picture is right too. The cause is not known. So a fake light is an engine light there, with one line in the log |
| Unreal Mobile with MSAA | **Only read in the engine's source, never run.** A fake light is an engine light there too, except in Mobile Deferred, which by the source has no MSAA |
| Unity with MSAA, URP and Built-in | **Run** (6000.3, D3D, 4×, a bar 6 to 14 pixels wide before a wall, lit bar and lit wall): see below |

**MSAA in Unity without reading the depth per sample.** The depth texture has one depth a pixel, so one light a pixel left the steps of an edge in a picture that is smooth without the light. The last pass is now two. Four neighbours in the depth show where two surfaces meet; the first pass writes the light of the nearer one, the second that of the farther one, each with a depth halfway between, and the depth test, which looks at each sample, picks. The second discards every pixel that is not at an edge. Bar test: no pixel brighter or darker than both neighbours, and as many pixels between the two colours as without the light (526 of 486, 492 of 492; before 399 and 347). The cost on the card is not measured yet. Only where the camera has several samples; the test counts the passes.

### 7.7 A "Light" target for every renderer?

Asked by the user (2026-12-23): is the fake light a card, or could anything hang below a target "Light", as below "Distortion", and become light? The sum of §7.4 is such a target.
Thought through on paper only; the code of the slots (#112) was read, nothing was run.

| | **A. Only the card** | **B. Only the target**: the sphere light is a renderer below "Light" | **C. The card, and later the target too** |
| --- | --- | --- | --- |
| Fake ↔ engine light | a drop-down | an engine light has no target: a second card, and changing the kind means moving it | a drop-down |
| A renderer without the fake light | the same card makes engine lights | everything below the target is lost, spheres too | spheres become engine lights; other renderers below "Light" are left out with a warning |
| Light of a sprite's shape | no | yes | yes, when it is added |
| To learn | one card | a target, and that the light must be put there | one card; the target is for the few who want more |

**What an ordinary renderer means there.** A sphere light *asks* each surface: how far, facing which way. A sprite, ribbon, model or metaball only *covers* pixels. Its colour × alpha would be the light that arrives,
in the card's unit, on **whatever the camera sees behind it**. So:

- It has no falloff and does not know the direction of the surface.
- **It does not light the floor in its shape.** A beam above a floor lights the pixels exactly behind the beam, and these are mostly hidden by the beam itself. If the camera moves, the light slides over the scene.
- It is right where the renderer lies **close to the surface**: rune light, caustics or a glowing crack as a flat sprite just above the floor. Against a decal it has two gains: it takes the colour of the surface, and
  it joins the sum. "Only near its depth" is therefore the useful meaning. The material can do that already (Depth Fade); without it, a new user would light the far wall by mistake.
- **A beam that lights the floor** is done with the card: particles along the beam, each a sphere light. This needs nothing new and keeps the decision "sphere only".

**Recommended: C, in this order.** The card stays as it is. Stage 2 builds the sum as an internal target of its own, with a name that no project slot may take ("Light"), but offers it nowhere. Opening it to other renderers is
**a later step of its own, once somebody needs light in the shape of a texture**. Then "+ Add Target" offers "Light" for Sprite, Ribbon, Model and Metaball. The Light Renderer itself is never offered there: it stands under the Framebuffer,
because its kind can change to an engine light. The size of the sum, way 5 and later the toon steps happen at the end and hold for everything in the sum.

**Is it simpler to build on the slots of #112?** Partly. They already have a texture per view, a list of draws, clearing, a scale, and "nobody draws, nothing runs". Stage 2 should use these parts instead of a second set. Four things differ:

- Slots are drawn and composited **after** translucent objects in all three engines. The light needs the picture before them.
- Only Unity's slots follow the Render View today.
- Enlarging with the depth, and the end pass once per MSAA sample, are new.
- The game may own, resize or leave out a slot's texture. "Light" must work without the game doing anything.

**Cost of the later step:** the target in the editor and the compiler, a reserved name, and the early drawing of ordinary renderers in three engines. In Godot, models, ribbons and metaballs reach a slot through an
extra view of the scene per camera, which is the expensive part; sprites are cheap. So sprites could come first. Unlit materials only: a lit one would be lit twice.

**Preview in the engine's editor:** the same open point as in §7.6, whichever form is chosen.

**Stage 1 does not change:** the card, its settings, the package and the C ABI are the same in A and C.

## 8. Lit smoke (#349)

An engine's real lights do not reach our smoke, because we draw it ourselves. Its stage 5 gives the smoke up to 4 of our lights. Written on
2027-01-02 as agreed on 2026-12-23 (`LbWorldLights.h`, `fluid-3d-light.md` section 9), not yet run in an engine:

- It takes the result of step 2, and of step 1 until step 2 exists: a light that is switched off on the floor is off in the smoke too.
- It is the same for both kinds: smoke does not ask whether a light is fake or not.
- Per fluid, the call for a box chooses 4 of them, with slots 0 to 3. Without the fade, a change of place would make the whole smoke jump.
- The unit is the same, "what a white matte surface returns". Floor and smoke match beyond the minimum distance, which is about half
  the diagonal of a grid cell there, because a light can sit exactly on a cell's centre.
- If an engine cannot have the list ready in the same frame, one frame late is acceptable for smoke.
- Point lights throw no shadows in the smoke, and it glows evenly around them: the grid stores no direction.
- Burning fluid already lights its own smoke. With a light card at the same place the smoke is lit twice. The author decides, with the
  setting `effectLights` of the fluid.
- Fake lights of GPU particles are read back for the smoke, a few frames late, and only while a lit fluid in the world takes its lights.

## 9. Cost

Estimates from the design, not measured.

| Part | Cost |
| --- | --- |
| An effect without the card | nothing: no field in the package, no work per frame |
| Card, CPU | the Render Graph for all living particles, as for a decal, plus one pass to find the N best |
| Engine lights | N lights. The price is the screen area they cover, so Radius matters more than N |
| Fake lights | one draw; each covered pixel reads the depth once to five times and is blended. Nothing when none is in view |
| Unity Built-in, Forward | every light draws each object it reaches again (?). The most expensive case |
| GPU, whole group as an engine light | one small compute pass and 32 bytes |

Timings of the plugins come with stages 2 and 3, in a quiet window; those of the trial are in §7.4.

## 10. Tests and sample

- **ctest** `light_selection`: order, ties, staying, fading, slots, not finite values, N above and below the number alive, the sum of the
  group, the game-wide number, the choice for a box, the falloff with a minimum distance. The same input twice gives the same bytes.
- **.NET:** package content, defaults, errors (Render Texture target, Material), unchanged bytes for all samples.
- **Each engine**, one test per renderer it has: a grey wall and one light. Checked are brightness at 1 m against the formula, darkness beyond the
  radius, a second light, off at a quality tier, and no light left after the effect has ended. Pictures are kept.
- **Fake light:** the shader also compiles as C++ (as for Fluid 3D), so a ctest compares its brightness with Core's `light()`. In the engines the same grey
  wall; in Compatibility the engine light takes over.
- **CPU against GPU** (stage 6): the group light of the same particles, within rounding.
- **Sample** `CampfireLight`: a small fire at a wall and some stones, one group light, no tuning beyond Brightness. It shows the use that a glow
  ball cannot replace. For stages 1 and 2 the smaller `TrailHeadLight` (one head, Each particle). The existing
  GlowTrails samples stay as they are.
- Docs EN and JA, node help, MCP text, operator skill: "use a glow ball first; a light only when the
  surroundings must react", and the points of §7.5.

## 11. Stages

Each can land alone. An engine that does not draw the card yet leaves the light out, warns once and counts it.

| | Content | After it |
| --- | --- | --- |
| **1** | Core (step 1 of §3), package, converter, card for CPU Particle and Direct Draw with Light type, **Godot's engine lights** in its three renderers, sample, docs | Godot has lights. A fake light is drawn as an engine light until stage 2 |
| **2** | **The fake light in Godot**, Forward+ first, by §7.2 and §7.4; then Mobile | The fake light in its final look |
| **3** | Unreal: both kinds; measuring | |
| **4** | Unity: both kinds, URP and Built-in | All three engines |
| **5** | The whole group, the game-wide number, the LOD fade | Fires and sparks without tuning; near and far light change softly |
| **6** | GPU particles: the fake light first (no way back), then engine lights: the group, each particle | |
| with #349 | The choice for a box; smoke takes its lights from it | |

**Why this order:** stage 1 holds everything that all engines share, and it gives the picture to which the fake light is compared. Stage 2 comes before the other
engines, because its answer decides the shader they all use. Godot has three renderers in one build and the tightest limits.

3 and 4 are independent of each other. Stage 1 stands on #302 R1. Its rows in the renderer table wait for #391 request 1.

## 12. Decided by the user (2026-12-23)

| Question | Decision |
| --- | --- |
| A new card on a particle: one light for the whole group, or one per particle? | The whole group (once stage 5 exists) |
| Shadows? | None at first |
| A setting for MegaLights in Unreal? | No (§5.1) |
| How many engine lights may all effects together use? | 64, and the game can change it |
| Unity Built-in has another falloff | "Similar, not the same" is enough, with a line on the engine differences page |
| The fake light | Wanted, sphere only, and as important as the engine's lights. Seen in the trial and accepted |
| How the colour of the surface is guessed | Way 5 of §7.2 |
| The card's first setting | Fake light |
| One sum that is put onto the picture at the end (§7.4)? | Yes, as the only way. Its size is a ratio that the game gives at runtime (§7.6). By default it follows the size that is really rendered |

## 13. What was checked, and what was not

| Fact | Where |
| --- | --- |
| Unreal: the light list, its fields, no shadows without MegaLights | UE 5.9 `PrimitiveSceneProxy.h` (`FSimpleLightEntry`, `GatherSimpleLights`), `LightRendering.cpp` |
| Only primitives that were found visible are asked | `SceneVisibility.cpp`, `LightRendering.cpp` |
| Falloff, exponent 0 = inverse square | `DeferredLightingCommon.ush`, `LightData.ush` |
| Forward grid, mobile paths, clustered shading off by default | `LightGridInjection.cpp`, `MobileDeferredShadingPass.cpp`, `MobileShadingRenderer.cpp` (`AllowSimpleLights`), `RenderUtils.h`, `ReadOnlyCVARCache.cpp`, `ClusteredDeferredShadingPass.cpp` |
| URP 17.3: 256 / 32 / 16 lights, 8 per object, falloff, normals pass | `ShaderConfig.cs`, `UniversalRenderPipeline.cs`, `RealtimeLights.hlsl`, `UniversalRenderer.cs` |
| Unity Built-in: falloff from a texture; `pixelLightCount` | `AutoLight.cginc`, `UnityEngine.CoreModule.xml` |
| Godot 4.8: drawing over the picture in a Compositor callback, in Forward+ and Mobile | our `LiberaFxGodotFluid3DVolume.cpp`, which does it |
| Godot 4.8: limits, falloff, light calls, normals only in Forward+, Compositor | Class reference (`ProjectSettings`, `OmniLight3D`, `Light3D`, `CompositorEffect`, `RenderingServer`), "Renderers" and "3D lights and shadows", `scene_forward_lights_inc.glsl`, `light_storage.cpp` |

**Not checked:**

- how the plugins look and what they cost; the factors of §5 in a running engine
- Unreal 5.8 beyond the MegaLights flags (§5.1), and whether lights from the list reach fog, Lumen and translucent objects as wanted
- Unreal Mobile: the number of lights per pixel
- which lights Unity and Godot drop when an object has more than 8
- Unity Built-in: the exact curve in the texture, and the extra draw per light
- Unity 7.0
- the fake light in Godot Mobile with MSAA, in Unreal (Mobile too) and in Unity
