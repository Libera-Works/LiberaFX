# CPU particles

## Births

- Emission convention (as in the samples): continuous = Emitter Rate > 0, Initial Burst Count 0 (CpuFountain); one
  shot at the particle's start = Emission Start → Then → Initial Burst Count N, rate 0 (CpuRadial); on an event = a
  Group Input (Signal) + Burst in the Emission graph, the parent's Signal wired to the new particle pin
  (CameraSnowFollow).
- Times of births are numbers on the cards, not nodes: Burst `delay`, `repeats` (1 to 1000 bursts for one Signal) and
  `interval`; Emitter Rate `duration` (seconds from the start of the effect or its Spawnable Group; 0 = no end). None of
  them is a pin. The effect can still end by itself after them.
- Do not wire the Effect Graph's On Start to a Burst pin for a start burst; root On Start → Then starts and orders
  Spawnable Groups. A custom Emission graph (e.g. a Burst pin) counts as able to emit again, so its root does not end
  by itself.
- **Spread births** (#437, #624, node parameter `spreadBirths` of a CPU or GPU Particle, on by default): the
  births of an Emitter Rate are spread along the way that the Emitter Matrix took in the step, so a fast blade or
  projectile leaves an even trail. An emitter that stands still gives two or more births of one step different ages, so a
  long frame has no clump that appears and dies at once. Bursts stay together. Turn it off when a graph makes the Emitter Matrix jump by
  itself (a curve that starts over); a jump that the game reports is never spread.

## Standard modules

- `libera_graph_list_modules` and `libera_graph_insert_module`: standard group modules, such as **World CPU Particle**
  / **World GPU Particle** (a particle whose Emitter Matrix is an input of the module: wire **Owner Matrix** to it).
  Modules are linked instances; inserting one never changes the standard asset.
- For swirling CPU particle motion insert **Noise Force** in Update (Velocity in and out, before Integrate Motion):
  flowing curl noise with Strength, Frequency, Flow Speed, Octaves and Seed. The **Noise** node group (Gradient Noise,
  Fbm, Turbulence, Curl Noise) gives the same values as the GPU program's noise; Curl Noise has a typical length of
  about 0.5.
- To bounce particles without a Field (#167) add **Collide Plane**, **Collide Sphere** or **Collide Box** in CPU
  Update after Integrate Motion (Position and Velocity in and out; Radius, Bounce, Friction; Inside 1 keeps particles
  in a sphere or box); **Hit** (0/1) can kill (Life × (1 − Hit)), be counted, or fire Compare → Emit Event for Event
  Points. GPU programs use `collideShape("plane|sphere|box[ inside]:position|velocity|hit", p, v, float3(radius,
  bounce, friction), center, size)`, the same results.
- **Collide Scene Depth** (#175, CPU Update, wired like Collide Plane plus Thickness) bounces CPU particles off what
  the camera sees; the engine hands a small depth copy one or two frames late (sample `CpuCollideSparks`). GPU
  programs read the Scene Depth field with `collide(...)` instead.
- The everyday modules of other engines are standard modules too (#170): Spawn **Initialize Particle** (Life, Size,
  Color, Rotation, Inverse Mass), **Add Velocity** (cone), **Add Velocity from Point**, **Inherit Velocity**; Update
  **Size / Color / Alpha / Velocity / Rotation over Life**, **Rotation Rate**, **Size / Color by Speed**, **Limit
  Velocity**, **Point Attraction Force**, **Kill in Sphere / Box**; Emission **Spawn per Unit Distance** (add its
  Emitted Total into Spawn requests); Render Graph **Camera Offset**.
- Settings of a module are Group instance values: `libera_graph_describe_group` lists them in `settings` with ID and
  present value, `libera_graph_set_group_instance_value` sets one. Do not wire constants to them. A setting that is a
  pin too takes a wire when it must change; particle values (Position, Velocity, Life, Delta) are pins. The Reference*
  samples are built from them.

## Attributes and rotation

- **Custom attributes** are named and typed. A CPU Particle holds its list in the parameter `attributes`, a JSON text:
  `[{"name":"Heat","type":"Float"}]` (types Float, FloatX2, FloatX3, FloatX4, Color, Bool). Set it on the particle:
  every card in it follows. The pins of Particle Stage Input / Output and Read Particle By ID are `attribute:<name>`.
  The cards `CpuParticleReadAttribute` and `CpuParticleSetAttribute` and **Render Particle Custom** (CPU and GPU) take
  `attribute` = the name and `type`; the Value pin has that type (in a Render Graph Bool = 1 or 0, no Int or UInt).
  Numbers are refused.

## Goals: fly to a place or back home

- To send particles to a goal or back home (CPU particles): in Spawn, wire any Float3 (Owner Matrix position,
  Transform, Game I/O, a Point Set read) into the advanced **Target** / **Target Color** pins of Particle Stage
  Output. **Home** is recorded from the Spawn Position automatically when something reads it.
- In Update, **Spring** (`CpuParticleSpring`; `goal` Target|Home, `stiffness`, `dampingRatio` 1 = no overshoot)
  outputs an Acceleration to add to the other forces (World Field, Local Field) or a ready Velocity; **Arrive**
  (`CpuParticleArrive`; `arrivalTime`, `ease` = EasingType, `timeMode` Age|NormalizedAge) outputs the Position that
  lands exactly at the arrival time, a Progress (0..1), and a Color = lerp(Source Color, Target Color,
  saturate(Progress)) per channel (advanced `startColor` / `targetColor` inputs override the stored ones).
- **Source Color** is recorded from the Spawn Color automatically when something reads it (white when Spawn writes no
  Color). Writing Arrive's Position overrides forces. Read the stored values with Particle Stage Input's Target /
  Target Color / Home / Source Color pins. GPU: declare `SourceColor` (Float4) next to `TargetColor`; the
  `arriveColor(@SourceColor, @TargetColor, @Age, time, ease)` op gives the colour.
- Attraction alone needs no goal: use a World Field Attractor.
- Moving Home (#197): Update may write Particle Stage Output's Home (GPU: `@Home += ...` in the Update kernel); Spring
  reads the new value next frame. Move Home only by the flow (e.g. the same Curl Noise drift the particle follows),
  not by Fields, and Spring toward it: scattered particles rejoin the path they would have followed (sample
  `CpuDriftHome`).

## See also

- What draws a particle and how it turns: [renderers-and-render-graphs](renderers-and-render-graphs.md). A life that
  stays: [time-and-signals](time-and-signals.md#end-an-effect).
