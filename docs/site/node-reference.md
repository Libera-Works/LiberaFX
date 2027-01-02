---
title: Built-in Node Reference
---

[Home](index.md) · [Editor reference](editor-reference.md) · [Graph authoring](authoring.md)

# Built-in Node Reference

See the [graph glossary](glossary.md#graphs) for pins, types, and defaults.

**The signal node in a new project is [On Start](#node-onstart).** If deleted, add it again from the node list. It is listed under Spawnable Group but also works in the effect root. It is separate from the ordinary [Signal](#node-signal) node.

See [scalar math recipes](scalar-math-nodes.md) for the ten new operations and examples. These require the updated runtime/SDK.

See [CPU particles](cpu-particles.md) and [Ribbon renderers](ribbon-renderer.md) for their dedicated workflows and support boundaries.

See [quaternions and random values](quaternion-random.md) for rotation conventions and reproducible sampling.

This reference covers 502 built-in authoring definitions. Some typed variants are selected by connections rather than listed separately in search. Pins and defaults come from the base definitions. Inclusion does not guarantee playback on every engine.

- [Flow and lifecycle](#category-control)
  - [Signal nodes (2)](#family-15)
  - [Lifecycle (16)](#family-7)
  - [Spawnable Group (19)](#family-16)
    - [Instance events and age (3)](#family-16-scope)
    - [Spawnable inputs (8)](#family-16-inputs)
    - [Spawnable outputs (8)](#family-16-outputs)
  - [Logic (17)](#family-8)
  - [Emission (6)](#family-group-emission)
- [Values and math](#category-values)
  - [Parameter nodes (7)](#family-13)
  - [Math (48)](#family-9)
    - [Scalar operations (30)](#family-9-scalars)
    - [Angles and trigonometry (11)](#family-9-angles)
    - [Integers and conversions (6)](#family-9-integers)
    - [Time (1)](#family-9-time)
  - [Vectors (59)](#family-18)
    - [Vector arithmetic (29)](#family-18-arithmetic)
    - [Components and conversions (20)](#family-18-components)
    - [Geometry (10)](#family-18-geometry)
  - [Matrices / Transforms (14)](#family-10)
  - [Orientation (2)](#family-12)
  - [Quaternion (13)](#family-group-quaternion)
  - [Random (5)](#family-group-random)
  - [Curve nodes (1)](#family-0)
- [Groups and host I/O](#category-composition)
  - [Graph nodes (2)](#family-4)
  - [Group boundary (18)](#family-5)
  - [Game I/O (5)](#family-3)
  - [Instance Game I/O (4)](#family-6)
  - [Host transforms (2)](#family-11)
- [Rendering and particles](#category-visuals)
  - [Rendering (12)](#family-14)
  - [Ribbon (2)](#family-group-ribbon)
  - [Emitters (11)](#family-group-emitters)
  - [CPU Particles (54)](#family-group-cpu-particles)
  - [GPU (4)](#family-2)
- [Authoring and preview](#category-tools)
  - [Utilities (1)](#family-17)
  - [Debug (Preview Only) (2)](#family-1)
- [Other definitions](#category-other)
  - [Collision (5)](#family-group-collision)
  - [Custom Topology (3)](#family-group-custom-topology)
  - [Field (15)](#family-group-field)
  - [Flow (3)](#family-group-flow)
  - [Noise (4)](#family-group-noise)
  - [Point Attributes (3)](#family-group-point-attributes)
  - [Point Sets (19)](#family-group-point-sets)
  - [Preview (1)](#family-group-preview)
  - [Procedural (98)](#family-group-procedural)
  - [Render Graph (10)](#family-group-render-graph)
  - [Topology (15)](#family-group-topology)
- [Standard Group Modules (57)](#standard-modules)

<span id="category-control"></span>
## Flow and lifecycle

### Signal nodes {#family-15}

<span id="node-sequence"></span>
#### Sequence

`Sequence` — On each received Signal, execute outputs from top to bottom. Each output has one destination. Delay continuations and spawned instances are not awaited.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** 1 `then_0`: `Signal`, 2 `then_1`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Output count `outputs` (`int`): `2`

<span id="node-signal"></span>
#### Signal

`Signal` — Author a signal entry used by the graph and its timeline.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Implicit definition port: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage

### Lifecycle {#family-7}

<span id="node-currentphase"></span>
#### Current Phase

`CurrentPhase` — The phase of this effect or Spawnable instance, and the seconds since it was entered. In the Spawn and Update stages of a CPU particle: the phase of the effect or instance the particle belongs to, the same for every particle in a step. In a Render Graph, a Custom Topology and Point Attributes: always Start and 0. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** None
- **Outputs:** Phase `phase`: `enum:4a94e882-39e8-4efb-92c7-180000000030`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, Custom Topology, Point Attributes

<span id="node-delay"></span>
#### Delay

`Delay` — Delays a signal in its effect or Spawnable's local time. Pending signals and their subsequent work keep the owner alive. Manual Stop cancels them.

- **Inputs:** Signal `signal`: `Signal`, Seconds `seconds`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission
- **Settings and defaults:**
  - Seconds `seconds` (`float`): `1`

<span id="node-deltatime"></span>
#### Delta Time

`DeltaTime` — Read the current evaluation's time step.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes

<span id="node-effectage"></span>
#### Effect Age

`EffectAge` — Read elapsed time for the whole effect, with separate scaled-time and real-time outputs. In an effect that an Effect node plays, it counts from the start of the outermost effect; use Instance Age for what begins with this effect.

- **Inputs:** None
- **Outputs:** Scaled Time `value`: `Float`, Real Time `real`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes

<span id="node-enterend"></span>
#### Enter End

`EnterEnd` — One phase per instance. Entering even the same phase restarts its clock at the request time; selection changes at the next evaluation boundary. State, random streams, children and Life Time are preserved. End does not destroy the instance. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission

<span id="node-enterloop"></span>
#### Enter Loop

`EnterLoop` — One phase per instance. Entering even the same phase restarts its clock at the request time; selection changes at the next evaluation boundary. State, random streams, children and Life Time are preserved. End does not destroy the instance. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission

<span id="node-enterstart"></span>
#### Enter Start

`EnterStart` — One phase per instance. Entering even the same phase restarts its clock at the request time; selection changes at the next evaluation boundary. State, random streams, children and Life Time are preserved. End does not destroy the instance. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission

<span id="node-finishstate"></span>
#### Finish State

`FinishState` — Reads whether the effect is finishing: the game called Finish, or End automatically when idle began. Is Finishing is true from then on. Time Since Finish is effect time in seconds (0 before). Progress runs from 0 to 1 over the time given to Finish, or without one over the longest time the particles at the effect root can still live; it stays 0 when that is not known. The values are the same for every particle and, inside a Spawnable Group, those of the whole effect.

- **Inputs:** None
- **Outputs:** Is Finishing `finishing`: `Bool`, Time Since Finish (s) `time`: `Float`, Progress (0 to 1) `progress`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes

<span id="node-forcecurrent"></span>
#### Force Current

`ForceCurrent` — Interrupt this Spawnable instance, or the whole effect at its root. Discards pending signals and rendering without End or natural Destroy.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage

<span id="node-forceeffect"></span>
#### Force Effect

`ForceEffect` — Interrupt the whole effect and all its generated instances. Does not run End or natural Destroy; the host releases rendering at the completed job boundary.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage

<span id="node-instancenormalizedage"></span>
#### Instance Normalized Age

`InstanceNormalizedAge` — Read the current instance's age relative to its lifetime.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes

<span id="node-instanceremaining"></span>
#### Instance Remaining

`InstanceRemaining` — Read the current instance's remaining lifetime.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission

<span id="node-lifetime"></span>
#### Life Time

`LifeTime` — Place directly at the effect root or inside a Spawnable Group, at most one in each. Seconds are captured once when the effect (or that instance) starts. When they are over it stops emitting, waits for what is left and ends naturally; before that it does not end, even with nothing left to do. Without this node an instance is infinite, and an effect follows End automatically when idle.

- **Inputs:** Seconds `seconds`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - Seconds `seconds` (`float`): `2`

<span id="node-loopclock"></span>
#### Loop Clock

`LoopClock` — Connect Phase Time for a phase-local loop, or leave Time at -1 for the age of the instance; in a particle stage, -1 is the particle's age. Break the Vector4 into interval time, zero-based index, cumulative boundaries and completion. Long jumps emit one boundary signal with the cumulative count. Arm waits for a strictly later boundary; a completed clock cannot arm. Reset captures the interval/count inputs again. No Life Time or destruction is inferred.

- **Inputs:** Time (-1: age of the instance; in a particle stage the particle's age) `time`: `Float`, Interval `length`: `Float`, Count `count`: `Float`, Limit count (0/1) `bounded`: `Float`, Arm next boundary `arm`: `Signal`, Reset `reset`: `Signal`
- **Outputs:** Time / Index / Boundaries / Complete `value`: `FloatX4`, Boundary `boundary`: `Signal`, Complete `complete`: `Signal`, Next boundary after request `armedBoundary`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Interval `length` (`float`): `1`
  - Count `count` (`float`): `0`
  - Limit count (0/1) `bounded` (`float`): `0`

<span id="node-ondestroy"></span>
#### On Destroy

`OnDestroy` — Place directly at the effect root or inside a Spawnable Group. Fires once when the effect (or the instance) has ended naturally and nothing of it is left: no particles, no instances it started, no waiting work. In a Spawnable Group it fires just before Destroy (natural), which waits for what On Destroy starts. Stop and Force do not fire it.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group

<span id="node-phasetime"></span>
#### Phase Time

`PhaseTime` — The phase of this effect or Spawnable instance, and the seconds since it was entered. In the Spawn and Update stages of a CPU particle: the phase of the effect or instance the particle belongs to, the same for every particle in a step. In a Render Graph, a Custom Topology and Point Attributes: always Start and 0. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, Custom Topology, Point Attributes

### Spawnable Group {#family-16}

<span id="family-16-scope"></span>
#### Instance events and age

<span id="node-instanceage"></span>
##### Instance Age

`InstanceAge` — Read elapsed time for the current spawned instance, or for the effect at its root, with separate scaled-time and real-time outputs.

- **Inputs:** None
- **Outputs:** Scaled Time `value`: `Float`, Real Time `real`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes

<span id="node-onstart"></span>
##### On Start

`OnStart` — The On Start node placed in a new project sends Then once when the effect starts. Inside a Spawnable, it runs once when that instance starts. If deleted, undo or search for On Start in the node list and add it again, then reconnect Then. Its identity is not tied to the original node ID. Only one direct On Start is supported per scope.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission

<span id="node-ownerdestroy"></span>
##### Owner Destroy (request)

`OwnerDestroy` — Place directly inside a Spawnable Group. The owner sends this once when it naturally ends or is explicitly ended; it does not force the instance to stop.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Spawnable Group

<span id="family-16-inputs"></span>
#### Spawnable inputs

<span id="node-spawninputbool"></span>
##### Spawn Input (Bool)

`SpawnInputBool` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Bool`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Default `value` (`bool`): `false`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputcolor"></span>
##### Spawn Input (Color)

`SpawnInputColor` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Color`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Default `value` (`color`): `[1, 1, 1, 1]`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputfloat"></span>
##### Spawn Input (Scalar)

`SpawnInputFloat` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Default `value` (`float`): `0`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputmatrix"></span>
##### Spawn Input (Matrix)

`SpawnInputMatrix` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Matrix`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputsignal"></span>
##### Spawn Input (Signal)

`SpawnInputSignal` — Adds a local signal input to this Spawnable. Each signal is broadcast to every currently active child instance. Spawn still creates a new instance, and Destroy remains a per-instance lifecycle event.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Spawnable Group

<span id="node-spawninputvector2"></span>
##### Spawn Input (Vector2)

`SpawnInputVector2` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Default `value` (`vector2`): `[0, 0]`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputvector3"></span>
##### Spawn Input (Vector3)

`SpawnInputVector3` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputvector4"></span>
##### Spawn Input (Vector4)

`SpawnInputVector4` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="family-16-outputs"></span>
#### Spawnable outputs

<span id="node-spawnoutputbool"></span>
##### Group Output (Bool)

`SpawnOutputBool` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `Bool`
- **Outputs:** Implicit definition port: `Bool`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Value `value` (`bool`): `false`

<span id="node-spawnoutputcolor"></span>
##### Group Output (Color)

`SpawnOutputColor` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `Color`
- **Outputs:** Implicit definition port: `Color`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Value `value` (`color`): `[1, 1, 1, 1]`

<span id="node-spawnoutputfloat"></span>
##### Group Output (Scalar)

`SpawnOutputFloat` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Value `value` (`float`): `0`

<span id="node-spawnoutputmatrix"></span>
##### Group Output (Matrix)

`SpawnOutputMatrix` — Hands a matrix to the sibling this group spawns when it ends (Destroy → Spawn). Wire the pin into that group's Instance Matrix to place the next instance where this one finished, or into a Spawn Input (Matrix). The value is taken when the instance ends. Unconnected, it is identity.

- **Inputs:** Value `a`: `Matrix`
- **Outputs:** Implicit definition port: `Matrix`
- **Usable in:** Spawnable Group

<span id="node-spawnoutputsignal"></span>
##### Group Output (Signal)

`SpawnOutputSignal` — Emits a local signal event for the instance that reaches this node. The host routes one event per emitting instance; this is separate from the natural Destroy output.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Usable in:** Spawnable Group

<span id="node-spawnoutputvector2"></span>
##### Group Output (Vector2)

`SpawnOutputVector2` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Value `value` (`vector2`): `[0, 0]`

<span id="node-spawnoutputvector3"></span>
##### Group Output (Vector3)

`SpawnOutputVector3` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Value `value` (`vector3`): `[0, 0, 0]`

<span id="node-spawnoutputvector4"></span>
##### Group Output (Vector4)

`SpawnOutputVector4` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Value `value` (`vector4`): `[0, 0, 0, 0]`

### Logic {#family-8}

<span id="node-and"></span>
#### And

`And` — True when every connected input is True. Add inputs with +. An input without a wire does not count.

- **Inputs:** A, B, … `in0..15`: `Bool` (dynamic 2–16, default 2)
- **Outputs:** Value `value`: `Bool`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `&&`, `all`, `both`, `かつ`, `論理積`, `すべて`, `両方`

<span id="node-branch"></span>
#### Branch

`Branch` — Sends each Signal to True or to False, by the condition at the moment it arrives. Every Signal goes one way, with the values it carries, also when several arrive in one step. To choose by the quality level, wire Quality Tier to a Compare and its Condition to this node.

- **Inputs:** Signal `signal`: `Signal`, Condition `condition`: `Bool`
- **Outputs:** True `whenTrue`: `Signal`, False `whenFalse`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Also found by:** `if`, `condition`, `gate`, `quality branch`, `分岐`, `条件`, `もし`, `品質による分岐`
- **Settings and defaults:**
  - Condition `condition` (`bool`): `true`

<span id="node-compare"></span>
#### Compare

`Compare` — Compares two scalar values exactly. B without a wire is the number on the card. Condition is True or False; Event is a separate Signal emitted according to Mode.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Condition `condition`: `Bool`, Event `event`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage
- **Settings and defaults:**
  - B `b` (`float`): `0.0`
  - Operation `operation` (`CompareOperator`): < (0) — Options: < / <= / == / != / >= / >
  - Mode `mode` (`CompareMode`): False to True (0) — Options: False to True / True Each Update

<span id="node-not"></span>
#### Not

`Not` — True when the input is False, and False when it is True. Without a wire the input is False.

- **Inputs:** A `in0`: `Bool`
- **Outputs:** Value `value`: `Bool`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `!`, `invert`, `false`, `否定`, `反転`, `ではない`

<span id="node-or"></span>
#### Or

`Or` — True when at least one connected input is True. Add inputs with +. An input without a wire does not count.

- **Inputs:** A, B, … `in0..15`: `Bool` (dynamic 2–16, default 2)
- **Outputs:** Value `value`: `Bool`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `||`, `any`, `either`, `または`, `論理和`, `どれか`

<span id="node-qualitybranch"></span>
#### Quality Branch

`QualityBranch` — An older card: use Branch with a Compare of Quality Tier in new effects. When a Signal arrives, sends it to True or False by comparing the game's quality tier. Without a tier from the game, the profile's default, then the project's, else High.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** Last comparison (0/1) `condition`: `Float`, True `whenTrue`: `Signal`, False `whenFalse`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Comparison `comparison` (`HostQualityComparison`): GreaterOrEqual (5) — Options: Equal / NotEqual / Less / LessOrEqual / Greater / GreaterOrEqual
  - Quality tier `tier` (`HostQualityTier`): High (2) — Options: Low / Medium / High / Ultra / Cinematic

<span id="node-qualitytier"></span>
#### Quality Tier

`QualityTier` — The current quality tier as a number: 0 Low, 1 Medium, 2 High, 3 Ultra, 4 Cinematic. High (2) until the game provides a tier.

- **Inputs:** None
- **Outputs:** Tier (0 Low to 4 Cinematic) `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes

<span id="node-readvariable"></span>
#### Read Variable

`ReadVariable` — The value that a variable of this graph had at the start of the step. A Set in the same step shows in the next one.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU Update stage, GPU Update stage
- **Also found by:** `get variable`, `local variable`, `変数を読む`, `変数`, `読む`
- **Settings and defaults:**
  - Variable `name` (`string`): `""`

<span id="node-scalability"></span>
#### Scalability

`Scalability` — Gives one value per quality tier (Low, Medium, High, Ultra, Cinematic). The value follows the game's quality setting live; before the game provides one, High is used. Use it for counts, rates, sizes or detail that may drop on weaker platforms. Buffers keep the largest size, so changing the tier never reallocates.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes
- **Settings and defaults:**
  - Low `low` (`float`): `0.25`
  - Medium `medium` (`float`): `0.5`
  - High `high` (`float`): `1`
  - Ultra `ultra` (`float`): `1`
  - Cinematic `cinematic` (`float`): `1`

<span id="node-select"></span>
#### Select

`Select` — Passes on one of its inputs. A number chooses by the number on the pin (1.9 is 1); a Bool chooses between False and True. Add inputs with +. The first wire on an input decides the type. A wrong number behind an input that is not chosen, such as a division by 0, is ignored.

- **Inputs:** Choose `index`: `Float`, 0–15 `in0..15`: `Float` (dynamic 2–16, default 2)
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `select`, `if`, `switch`, `choose`, `branch`, `ternary`, `選ぶ`, `選択`, `条件`, `分岐`, `切り替え`, `もし`
- **Settings and defaults:**
  - Choose `index` (`float`): `0`
  - Out of range `outOfRange` (`SelectRange`): Stop at the End (0) — Options: Stop at the End / Wrap Around

<span id="node-setvariable"></span>
#### Set Variable

`SetVariable` — Gives a variable of this graph a new value when the signal arrives. A Read Variable gives it from the next step on.

- **Inputs:** Set `signal`: `Signal`, Value `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU Update stage, GPU Update stage
- **Also found by:** `write variable`, `local variable`, `store`, `remember`, `変数に書く`, `変数`, `書く`, `覚える`
- **Settings and defaults:**
  - Variable `name` (`string`): `""`
  - Value `value` (`float`): `0`

<span id="node-signaland"></span>
#### Signal AND

`SignalAnd` — Accepts one event on each input. Same Update requires both during one effect update; Accumulate Until Both keeps the first arrival across updates. Emits at most once per update.

- **Inputs:** A `a`: `Signal`, B `b`: `Signal`, Reset `reset`: `Signal`
- **Outputs:** Pulse `pulse`: `Float`, Signal `signal`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Mode `mode` (`SignalAndMode`): Same Update (0) — Options: Same Update / Accumulate Until Both

<span id="node-signalcapturevector4"></span>
#### Capture Signal Value (Vector4)

`SignalCaptureVector4` — Captures four finite, unitless user-defined numbers on each arrival. Wire its value to downstream inputs and its Signal to their execution path. Per-arrival owned snapshots survive FIFO branches; no engine object or pointer is retained. Use explicit conversions/Break for scalar, normal or color semantics. This is same-instance Signal context, not a cross-instance or asynchronous message.

- **Inputs:** Value `value`: `FloatX4`, Capture `signal`: `Signal`
- **Outputs:** Captured value `value`: `FloatX4`, Signal with value `signal`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage

<span id="node-signalor"></span>
#### Signal OR

`SignalOr` — Emits one Signal when either input arrives, at most once per effect update. Pulse is a numeric 0/1 value for that update only.

- **Inputs:** A `a`: `Signal`, B `b`: `Signal`, Reset `reset`: `Signal`
- **Outputs:** Pulse `pulse`: `Float`, Signal `signal`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage

<span id="node-signaltonumber"></span>
#### Signal To Number

`SignalToNumber` — Converts incoming Signal events to a number as a same-update Pulse, a Latch held until Reset, or an exact event Counter cleared by Reset.

- **Inputs:** Signal `signal`: `Signal`, Reset `reset`: `Signal`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Mode `mode` (`SignalToNumberMode`): Pulse (0) — Options: Pulse / Latch / Counter

<span id="node-variable"></span>
#### Variable

`Variable` — A value that is remembered from step to step: one for each particle in the Update stage, one for each running effect in the Effect Graph, a Spawnable Group or Emission. Only this graph can read and set it: not another stage, not the renderer, not the graph of a group. To pass a value there, use an attribute.

- **Inputs:** None
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU Update stage, GPU Update stage
- **Also found by:** `local variable`, `declare`, `state`, `memory`, `remember`, `変数`, `宣言`, `覚える`, `記憶`
- **Settings and defaults:**
  - Name `name` (`string`): `"Variable"`
  - Type `type` (`string`): `"Float"`
  - Initial value `initial` (`float`): `0`

<span id="node-xor"></span>
#### Xor

`Xor` — True when an odd number of connected inputs are True; with two inputs, when they differ. Add inputs with +. An input without a wire does not count.

- **Inputs:** A, B, … `in0..15`: `Bool` (dynamic 2–16, default 2)
- **Outputs:** Value `value`: `Bool`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `exclusive or`, `different`, `排他的論理和`, `どちらか一方`

### Emission {#family-group-emission}

<span id="node-burstperevent"></span>
#### Burst per Event

`BurstPerEvent` — Gives Particles per event new particles for each event of a Point Set with Event Points, one frame after the event. Add it to Spawn requests. In Spawn, Event of Particle tells a particle which event it belongs to. Particles per event is a whole number from 1 to 1024.

- **Inputs:** None
- **Outputs:** Requested total `value`: `Float`
- **Usable in:** Emission
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`
  - Particles per event `perEvent` (`float`): `20`

<span id="node-emissionburst"></span>
#### Burst

`EmissionBurst` — Each Emit samples Count and adds it to Requested total. Delay waits before the first burst. Repeats is the number of bursts for one Emit, and Interval the time from one to the next. Then is sent with every burst. Add Requested total to the Emission graph output.

- **Inputs:** Emit `signal`: `Signal`, Count `value`: `Float`
- **Outputs:** Requested total `value`: `Float`, Then `signal`: `Signal`
- **Usable in:** Emission
- **Settings and defaults:**
  - Count `value` (`float`): `0`
  - Delay (s) `delay` (`float`): `0`
  - Repeats `repeats` (`float`): `1`
  - Interval (s) `interval` (`float`): `0.1`

<span id="node-emissionstart"></span>
#### Emission Start

`EmissionStart` — Sends Then once when the emitter scope starts, including when the requested particle count is zero.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Emission

<span id="node-emittercontext"></span>
#### Emitter Context

`EmitterContext` — Available inside CPU or GPU Emission. Matrix is the exact snapshot sent to the particle backend. Previous matrix and previous time come from the preceding completed simulation update. First update has zero delta time. Reset clears both histories. Multiple Context nodes in one emitter share history.

- **Inputs:** Reset history `reset`: `Signal`
- **Outputs:** Matrix `matrix`: `Matrix`, Previous matrix `previousMatrix`: `Matrix`, Time `time`: `Float`, Previous time `previousTime`: `Float`, Delta time `deltaTime`: `Float`, Has previous `hasPrevious`: `Bool`
- **Usable in:** Emission

<span id="node-particleemission"></span>
#### Emission

`ParticleEmission` — A host-side graph shared by CPU and GPU particles. Combine cumulative counts into Spawn requests. Group Input nodes expose inputs on the Particle node.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** particle level

<span id="node-previousvalue"></span>
#### Previous Value

`PreviousValue` — Snapshots Value once per simulation time. First update: Previous equals Current and Has previous is false. The next completed update supplies Previous. Reset samples the current input and clears history. State belongs to this graph instance. Feedback cycles are not supported. Host graphs only; this is not per-particle GPU storage.

- **Inputs:** Value `value`: `Float`, Reset `reset`: `Signal`
- **Outputs:** Previous `value`: `Float`, Current snapshot `current`: `Float`, Has previous `hasPrevious`: `Bool`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Value type `valueType` (`PreviousValueType`): Scalar (0) — Options: Scalar / Vector2 / Vector3 / Vector4 / Matrix


<span id="category-values"></span>
## Values and math

### Parameter nodes {#family-13}

<span id="node-bool"></span>
#### Bool

`Bool` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `Bool`
- **Outputs:** Implicit definition port: `Bool`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `value` (`bool`): `false`

<span id="node-color"></span>
#### Color

`Color` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `Color`
- **Outputs:** Implicit definition port: `Color`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `value` (`color`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-float"></span>
#### Scalar

`Float` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `value` (`float`): `0.0`

<span id="node-floatx2"></span>
#### Vector2

`FloatX2` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `value` (`vector2`): `[0.0, 0.0]`

<span id="node-floatx3"></span>
#### Vector3

`FloatX3` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `value` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-floatx4"></span>
#### Vector4

`FloatX4` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `value` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-int32"></span>
#### Int

`Int32` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `value` (`int`): `0`

### Math {#family-9}

<span id="family-9-scalars"></span>
#### Scalar operations

<span id="node-abs"></span>
##### Absolute value

`Abs` — Absolute value.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-add"></span>
##### Add

`Add` — Add A and B.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-booltofloat"></span>
##### Bool to Scalar

`BoolToFloat` — Convert false to 0 and true to 1 for numeric inputs.

- **Inputs:** Value `a`: `Bool`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-ceil"></span>
##### Ceil

`Ceil` — Round toward positive infinity to an integer.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-clamp"></span>
##### Clamp

`Clamp` — Limit a value to the supplied range.

- **Inputs:** Value `a`: `Float`, Min `b`: `Float`, Max `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Min `b` (`float`): `0.0`
  - Max `c` (`float`): `1.0`

<span id="node-divide"></span>
##### Divide

`Divide` — Divide A by B.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`

<span id="node-ease"></span>
##### Ease

`Ease` — Apply an easings.net easing curve to a 0..1 progress value. The type Speeds is a curve of its own: choose how fast it goes at the start and at the end. 0 is at rest, 1 is as fast as Linear. Two movements join without a jerk when the first ends as fast as the second starts.

- **Inputs:** Time (0..1) `t`: `Float`, Speed at the Start `startSpeed`: `Float`, Speed at the End `endSpeed`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Time (0..1) `t` (`float`): `0.0`
  - Type `type` (`EasingType`): Linear (0) — Options: Linear / InSine / OutSine / InOutSine / InQuad / OutQuad / InOutQuad / InCubic / OutCubic / InOutCubic / InQuart / OutQuart / InOutQuart / InQuint / OutQuint / InOutQuint / InExpo / OutExpo / InOutExpo / InCirc / OutCirc / InOutCirc / InBack / OutBack / InOutBack / InElastic / OutElastic / InOutElastic / InBounce / OutBounce / InOutBounce / Speeds
  - Speed at the Start `startSpeed` (`float`): `0.0`
  - Speed at the End `endSpeed` (`float`): `0.0`

<span id="node-exp"></span>
##### Exponential

`Exp` — Calculate e raised to Value. Fast: about 2e-7 off (relative).

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Precision `precision` (`string`): `""`

<span id="node-exp2"></span>
##### Power of Two

`Exp2` — Calculate 2 raised to Value.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-floor"></span>
##### Floor

`Floor` — Round down to a multiple of Multiple.

- **Inputs:** Value `a`: `Float`, Multiple `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Multiple `b` (`float`): `1.0`

<span id="node-fraction"></span>
##### Fraction

`Fraction` — Value minus floor(Value); for example, -1.25 becomes 0.75.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-inverselerp"></span>
##### Inverse Lerp

`InverseLerp` — Return (Value - Start) / (End - Start), without clamping; equal endpoints fail.

- **Inputs:** Value `a`: `Float`, Start `b`: `Float`, End `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Start `b` (`float`): `0.0`
  - End `c` (`float`): `1.0`

<span id="node-lerp"></span>
##### Linear interpolation

`Lerp` — Linearly interpolate from A to B using the weight input.

- **Inputs:** A `a`: `Float`, B `b`: `Float`, T `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`
  - T `c` (`float`): `0.5`

<span id="node-log"></span>
##### Log

`Log` — Natural logarithm of A. Fast: about 1e-7 off (relative).

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `1.0`
  - Precision `precision` (`string`): `""`

<span id="node-log10"></span>
##### Log10

`Log10` — Base-10 logarithm.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `1.0`

<span id="node-mad"></span>
##### Mad

`Mad` — Multiply, then add: A × B + C.

- **Inputs:** A `a`: `Float`, B `b`: `Float`, C `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`
  - C `c` (`float`): `0.0`

<span id="node-max"></span>
##### Maximum

`Max` — Return the larger value.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-min"></span>
##### Minimum

`Min` — Return the smaller value.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-modulo"></span>
##### Modulo

`Modulo` — Remainder after division; the result has the dividend's sign. A zero divisor fails.

- **Inputs:** Value `a`: `Float`, Divisor `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Divisor `b` (`float`): `1.0`

<span id="node-multiply"></span>
##### Multiply

`Multiply` — Multiply A by B.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `1.0`
  - B `b` (`float`): `1.0`

<span id="node-pow"></span>
##### Pow

`Pow` — A to the power B. Fast: about 2e-6 off (relative) for results from 0.0001 to 10,000, and at most 2e-5.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`
  - Precision `precision` (`string`): `""`

<span id="node-remap"></span>
##### Remap

`Remap` — Moves Value from one range to another: From: lower becomes To: lower, From: upper becomes To: upper, and the rest lies in between. Values outside the first range go outside the second; add Clamp to stop them. A vector is moved number by number.

- **Inputs:** Value `a`: `Float`, From: lower `inLower`: `Float`, From: upper `inUpper`: `Float`, To: lower `outLower`: `Float`, To: upper `outUpper`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `Map Range`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - From: lower `inLower` (`float`): `0.0`
  - From: upper `inUpper` (`float`): `1.0`
  - To: lower `outLower` (`float`): `0.0`
  - To: upper `outUpper` (`float`): `1.0`

<span id="node-round"></span>
##### Round

`Round` — Round to the nearest integer value.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-saturate"></span>
##### Saturate

`Saturate` — Clamp Value to the range 0 to 1.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-sign"></span>
##### Sign

`Sign` — Return the sign of a value.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-smoothstep"></span>
##### Smoothstep

`Smoothstep` — Smoothly transition from 0 at Low to 1 at High. With Low above High, the curve falls. Low and High must differ.

- **Inputs:** Value `a`: `Float`, Low `b`: `Float`, High `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Low `b` (`float`): `0.0`
  - High `c` (`float`): `1.0`

<span id="node-sqrt"></span>
##### Sqrt

`Sqrt` — Square root.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-step"></span>
##### Step

`Step` — Return 0 below Edge and 1 at or above Edge.

- **Inputs:** Value `a`: `Float`, Edge `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Edge `b` (`float`): `0.0`

<span id="node-subtract"></span>
##### Subtract

`Subtract` — Subtract B from A.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-truncate"></span>
##### Truncate

`Truncate` — Round toward zero to an integer.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="family-9-angles"></span>
#### Angles and trigonometry

<span id="node-atan"></span>
##### ATan

`ATan` — Inverse tangent in radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-atan2"></span>
##### ATan2

`ATan2` — The angle in radians, from -π to π, of the direction (X, Y). Y is the first input. Fast: about 5e-7 off; on the GPU it is always Fast.

- **Inputs:** Y `a`: `Float`, X `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Y `a` (`float`): `0.0`
  - X `b` (`float`): `0.0`
  - Precision `precision` (`string`): `""`

<span id="node-cos"></span>
##### Cos

`Cos` — Cosine of an angle in radians. Fast: about 3e-7 off, for angles up to 65,536.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - Precision `precision` (`string`): `""`

<span id="node-degtorad"></span>
##### DegToRad

`DegToRad` — Convert degrees to radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-normalizedeg"></span>
##### NormalizeDeg

`NormalizeDeg` — Wrap an angle expressed in degrees.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-normalizerad"></span>
##### NormalizeRad

`NormalizeRad` — Wrap an angle expressed in radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-pi"></span>
##### PI

`PI` — Output π.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-radtodeg"></span>
##### RadToDeg

`RadToDeg` — Convert radians to degrees.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-sin"></span>
##### Sin

`Sin` — Sine of an angle in radians. Fast: about 1e-6 off, for angles up to 65,536.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - Precision `precision` (`string`): `""`

<span id="node-tan"></span>
##### Tan

`Tan` — Tangent of an angle in radians. Fast: about 3e-6 off (relative), for angles up to 65,536.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - Precision `precision` (`string`): `""`

<span id="node-twopi"></span>
##### TwoPI

`TwoPI` — Output 2π.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="family-9-integers"></span>
#### Integers and conversions

<span id="node-floattoint32"></span>
##### Scalar to Int32 (Truncate toward zero)

`FloatToInt32` — Explicitly convert a floating-point value to a signed 32-bit integer.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `Int32`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-int32add"></span>
##### Int32 Add

`Int32Add` — Add A and B.

- **Inputs:** A `a`: `Int32`, B `b`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32divide"></span>
##### Int32 Divide

`Int32Divide` — Divide A by B.

- **Inputs:** A `a`: `Int32`, B `b`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `1`

<span id="node-int32multiply"></span>
##### Int32 Multiply

`Int32Multiply` — Multiply A by B.

- **Inputs:** A `a`: `Int32`, B `b`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32subtract"></span>
##### Int32 Subtract

`Int32Subtract` — Subtract B from A.

- **Inputs:** A `a`: `Int32`, B `b`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32tofloat"></span>
##### Int32 to Scalar

`Int32ToFloat` — Explicitly convert a signed 32-bit integer to a floating-point value.

- **Inputs:** Value `a`: `Int32`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="family-9-time"></span>
#### Time

<span id="node-time"></span>
##### Time

`Time` — Seconds since the effect started; inside a Spawnable Group, since that instance started. It is the same in a particle's Spawn and Update and in a Render Graph: every particle reads the same time. For the age of a particle use Particle Age. In Point Attributes it is 0.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

### Vectors {#family-18}

<span id="family-18-arithmetic"></span>
#### Vector arithmetic

<span id="node-absvector2"></span>
##### AbsVector2

`AbsVector2` — Absolute value. Operates component by component.

- **Inputs:** A `a`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-absvector3"></span>
##### AbsVector3

`AbsVector3` — Absolute value. Operates component by component.

- **Inputs:** A `a`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-absvector4"></span>
##### AbsVector4

`AbsVector4` — Absolute value. Operates component by component.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-addvector2"></span>
##### Add Vector2

`AddVector2` — Add A and B. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-addvector3"></span>
##### Add Vector3

`AddVector3` — Add A and B. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-addvector4"></span>
##### Add Vector4

`AddVector4` — Add A and B. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-colorramp"></span>
##### Color Ramp

`ColorRamp` — The color at Position in a row of colors: First Color at 0, Last Color at 1, and up to 14 keys between them. Before 0 and after 1 the end colors hold. Two keys at one position make a hard edge.

- **Inputs:** Position `position`: `Float`, First Color `start`: `Color`, Last Color `end`: `Color`
- **Outputs:** Color `value`: `Color`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `gradient`, `グラデーション`
- **Settings and defaults:**
  - Position `position` (`float`): `0.0`
  - First Color `start` (`color`): `[0, 0, 0, 1]`
  - Last Color `end` (`color`): `[1, 1, 1, 1]`
  - Keys `keys` (`colorKeys`): `[]`
  - Between keys `between` (`string`): `"linear"`

<span id="node-dividevector2"></span>
##### Divide Vector2

`DivideVector2` — Divide A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[1.0, 1.0]`
  - B `b` (`vector2`): `[1.0, 1.0]`

<span id="node-dividevector3"></span>
##### Divide Vector3

`DivideVector3` — Divide A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[1.0, 1.0, 1.0]`
  - B `b` (`vector3`): `[1.0, 1.0, 1.0]`

<span id="node-dividevector4"></span>
##### Divide Vector4

`DivideVector4` — Divide A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`
  - B `b` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-evendirections"></span>
##### Even Directions

`EvenDirections` — Direction Number of Count, spread evenly over a sphere, its upper half or a level circle, with a length of 1. Number counts from 0, for example Number in its burst of Event of Particle; a Number above Count begins at the top again. Up is +Y.

- **Inputs:** Number `number`: `Float`, Count `count`: `Float`
- **Outputs:** Direction `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `fibonacci`, `golden angle`, `sphere`, `spread`, `黄金角`, `球`, `均等`
- **Settings and defaults:**
  - Number `number` (`float`): `0.0`
  - Count `count` (`float`): `20.0`
  - Shape `shape` (`string`): `"sphere"`

<span id="node-lerpvector2"></span>
##### LerpVector2

`LerpVector2` — Linearly interpolate from A to B using the weight input. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`, T `c`: `Float`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-lerpvector3"></span>
##### LerpVector3

`LerpVector3` — Linearly interpolate from A to B using the weight input. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`, T `c`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-lerpvector4"></span>
##### LerpVector4

`LerpVector4` — Linearly interpolate from A to B using the weight input. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`, T `c`: `Float`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-maxvector2"></span>
##### MaxVector2

`MaxVector2` — Return the larger value. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-maxvector3"></span>
##### MaxVector3

`MaxVector3` — Return the larger value. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-maxvector4"></span>
##### MaxVector4

`MaxVector4` — Return the larger value. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-minvector2"></span>
##### MinVector2

`MinVector2` — Return the smaller value. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-minvector3"></span>
##### MinVector3

`MinVector3` — Return the smaller value. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-minvector4"></span>
##### MinVector4

`MinVector4` — Return the smaller value. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-multiplyvector2"></span>
##### Multiply Vector2

`MultiplyVector2` — Multiply A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[1.0, 1.0]`
  - B `b` (`vector2`): `[1.0, 1.0]`

<span id="node-multiplyvector3"></span>
##### Multiply Vector3

`MultiplyVector3` — Multiply A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[1.0, 1.0, 1.0]`
  - B `b` (`vector3`): `[1.0, 1.0, 1.0]`

<span id="node-multiplyvector4"></span>
##### Multiply Vector4

`MultiplyVector4` — Multiply A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`
  - B `b` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-remapvector2"></span>
##### Remap Vector2

`RemapVector2` — Moves Value from one range to another: From: lower becomes To: lower, From: upper becomes To: upper, and the rest lies in between. Values outside the first range go outside the second; add Clamp to stop them. A vector is moved number by number.

- **Inputs:** Value `a`: `FloatX2`, From: lower `inLower`: `Float`, From: upper `inUpper`: `Float`, To: lower `outLower`: `Float`, To: upper `outUpper`: `Float`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `Map Range`
- **Settings and defaults:**
  - Value `a` (`vector2`): `[0.0, 0.0]`
  - From: lower `inLower` (`float`): `0.0`
  - From: upper `inUpper` (`float`): `1.0`
  - To: lower `outLower` (`float`): `0.0`
  - To: upper `outUpper` (`float`): `1.0`

<span id="node-remapvector3"></span>
##### Remap Vector3

`RemapVector3` — Moves Value from one range to another: From: lower becomes To: lower, From: upper becomes To: upper, and the rest lies in between. Values outside the first range go outside the second; add Clamp to stop them. A vector is moved number by number.

- **Inputs:** Value `a`: `FloatX3`, From: lower `inLower`: `Float`, From: upper `inUpper`: `Float`, To: lower `outLower`: `Float`, To: upper `outUpper`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `Map Range`
- **Settings and defaults:**
  - Value `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - From: lower `inLower` (`float`): `0.0`
  - From: upper `inUpper` (`float`): `1.0`
  - To: lower `outLower` (`float`): `0.0`
  - To: upper `outUpper` (`float`): `1.0`

<span id="node-remapvector4"></span>
##### Remap Vector4

`RemapVector4` — Moves Value from one range to another: From: lower becomes To: lower, From: upper becomes To: upper, and the rest lies in between. Values outside the first range go outside the second; add Clamp to stop them. A vector is moved number by number.

- **Inputs:** Value `a`: `FloatX4`, From: lower `inLower`: `Float`, From: upper `inUpper`: `Float`, To: lower `outLower`: `Float`, To: upper `outUpper`: `Float`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `Map Range`
- **Settings and defaults:**
  - Value `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - From: lower `inLower` (`float`): `0.0`
  - From: upper `inUpper` (`float`): `1.0`
  - To: lower `outLower` (`float`): `0.0`
  - To: upper `outUpper` (`float`): `1.0`

<span id="node-subtractvector2"></span>
##### Subtract Vector2

`SubtractVector2` — Subtract B from A. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-subtractvector3"></span>
##### Subtract Vector3

`SubtractVector3` — Subtract B from A. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-subtractvector4"></span>
##### Subtract Vector4

`SubtractVector4` — Subtract B from A. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="family-18-components"></span>
#### Components and conversions

<span id="node-breakvector2"></span>
##### Break Vector2

`BreakVector2` — Expose the vector components on separate output pins.

- **Inputs:** Value `a`: `FloatX2`
- **Outputs:** X `x`: `Float`, Y `y`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-breakvector3"></span>
##### Break Vector3

`BreakVector3` — Expose the vector components on separate output pins.

- **Inputs:** Value `a`: `FloatX3`
- **Outputs:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-breakvector4"></span>
##### Break Vector4

`BreakVector4` — Expose the vector components on separate output pins.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-colortovector4"></span>
##### Color to Vector4

`ColorToVector4` — Represent the RGBA lanes as a Vector4.

- **Inputs:** Color `a`: `Color`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-composevector2"></span>
##### Compose Vector2

`ComposeVector2` — Makes a Vector2 from two numbers (X, Y). An unconnected input uses its value in the inspector.

- **Inputs:** X `x`: `Float`, Y `y`: `Float`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - X `x` (`float`): `0.0`
  - Y `y` (`float`): `0.0`

<span id="node-composevector3"></span>
##### Compose Vector3

`ComposeVector3` — Makes a Vector3 from three numbers (X, Y, Z), for example a scale or an offset built from separate values. An unconnected input uses its value in the inspector. Break Vector3 does the opposite.

- **Inputs:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - X `x` (`float`): `0.0`
  - Y `y` (`float`): `0.0`
  - Z `z` (`float`): `0.0`

<span id="node-composevector4"></span>
##### Compose Vector4

`ComposeVector4` — Assemble four scalar inputs into a Vector4.

- **Inputs:** R `r`: `Float`, G `g`: `Float`, B `b`: `Float`, A `a`: `Float`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - R `r` (`float`): `0.0`
  - G `g` (`float`): `0.0`
  - B `b` (`float`): `0.0`
  - A `a` (`float`): `1.0`

<span id="node-maskvector2"></span>
##### Mask Vector2

`MaskVector2` — Select components using the node's component settings.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Channels (x, y, z, w) `channels` (`string`): `"xy"`

<span id="node-maskvector3"></span>
##### Mask Vector3

`MaskVector3` — Select components using the node's component settings.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Channels (x, y, z, w) `channels` (`string`): `"xyz"`

<span id="node-maskvector4"></span>
##### Mask Vector4

`MaskVector4` — Select components using the node's component settings.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Channels (x, y, z, w) `channels` (`string`): `"xyzw"`

<span id="node-scalartovector2"></span>
##### Scalar to Vector2

`ScalarToVector2` — Copy a scalar into the vector's components.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-scalartovector3"></span>
##### Scalar to Vector3

`ScalarToVector3` — Copy a scalar into the vector's components.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-scalartovector4"></span>
##### Scalar to Vector4

`ScalarToVector4` — Copy a scalar into the vector's components.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-vector2tovector3"></span>
##### Vector2 to Vector3

`Vector2ToVector3` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Added component fill `fill` (`float`): `0.0`

<span id="node-vector2tovector4"></span>
##### Vector2 to Vector4

`Vector2ToVector4` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Added component fill `fill` (`float`): `0.0`

<span id="node-vector3tovector2"></span>
##### Vector3 to Vector2

`Vector3ToVector2` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-vector3tovector4"></span>
##### Vector3 to Vector4

`Vector3ToVector4` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Added component fill `fill` (`float`): `0.0`

<span id="node-vector4tocolor"></span>
##### Vector4 to Color

`Vector4ToColor` — Represent the four lanes as RGBA.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `Color`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-vector4tovector2"></span>
##### Vector4 to Vector2

`Vector4ToVector2` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-vector4tovector3"></span>
##### Vector4 to Vector3

`Vector4ToVector3` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="family-18-geometry"></span>
#### Geometry

<span id="node-crossvector3"></span>
##### CrossVector3

`CrossVector3` — Return the cross product of two 3D vectors.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-dotvector2"></span>
##### DotVector2

`DotVector2` — Return the dot product as a scalar.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-dotvector3"></span>
##### DotVector3

`DotVector3` — Return the dot product as a scalar.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-dotvector4"></span>
##### DotVector4

`DotVector4` — Return the dot product as a scalar.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-lengthvector2"></span>
##### LengthVector2

`LengthVector2` — Return the Euclidean length as a scalar.

- **Inputs:** A `a`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-lengthvector3"></span>
##### LengthVector3

`LengthVector3` — Return the Euclidean length as a scalar.

- **Inputs:** A `a`: `FloatX3`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-lengthvector4"></span>
##### LengthVector4

`LengthVector4` — Return the Euclidean length as a scalar.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-normalizevector2"></span>
##### NormalizeVector2

`NormalizeVector2` — Normalize the vector's direction.

- **Inputs:** A `a`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-normalizevector3"></span>
##### NormalizeVector3

`NormalizeVector3` — Normalize the vector's direction.

- **Inputs:** A `a`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-normalizevector4"></span>
##### NormalizeVector4

`NormalizeVector4` — Normalize the vector's direction.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

### Matrices / Transforms {#family-10}

<span id="node-decomposetransform"></span>
#### Decompose Transform

`DecomposeTransform` — Read position, rotation and scale from a transform matrix.

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** Position `position`: `FloatX3`, Rotation (degrees) (X roll, Y pitch, Z yaw) `rotation`: `FloatX3`, Scale (reflection sign on X) `scale`: `FloatX3`, Valid (1=TRS, 0=failure; outputs zero) `valid`: `Float`, Rotation (quaternion) (XYZW) `quaternion`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-extracttrmatrix"></span>
#### Extract TR Matrix (No Scale)

`ExtractTRMatrix` — Extract Translation + Rotation from a Matrix with Scale reset to (1, 1, 1).

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** TR Matrix `value`: `Matrix3x4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-matrixaxes"></span>
#### Matrix Axes

`MatrixAxes` — Splits a transform Matrix into its X, Y and Z axis columns and its translation. For a camera: X = Right, Y = Up, Z = Forward.

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** X Axis `xAxis`: `FloatX3`, Y Axis `yAxis`: `FloatX3`, Z Axis `zAxis`: `FloatX3`, Translation `translation`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-matrixbreak"></span>
#### Break Matrix

`MatrixBreak` — Expose matrix rows individually.

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** Row 0 `row0`: `FloatX4`, Row 1 `row1`: `FloatX4`, Row 2 `row2`: `FloatX4`, Row 3 `row3`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Matrix type (when unconnected) `type` (`MatrixType`): 3x4 (1) — Options: 3x3 / 3x4 / 4x4

<span id="node-matrixcompose"></span>
#### Compose Matrix

`MatrixCompose` — Assemble a matrix from its rows.

- **Inputs:** Row 0 `row0`: `FloatX4`, Row 1 `row1`: `FloatX4`, Row 2 `row2`: `FloatX4`, Row 3 `row3`: `FloatX4`
- **Outputs:** Matrix `value`: `Matrix`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Attribute, Local Field, particle's Constraint, Motion graph of the preview
- **Settings and defaults:**
  - Row 0 `row0` (`vector4`): `[1, 0, 0, 0]`
  - Row 1 `row1` (`vector4`): `[0, 1, 0, 0]`
  - Row 2 `row2` (`vector4`): `[0, 0, 1, 0]`
  - Row 3 `row3` (`vector4`): `[0, 0, 0, 1]`
  - Matrix type `type` (`MatrixType`): 3x4 (1) — Options: 3x3 / 3x4 / 4x4

<span id="node-matrixinverse"></span>
#### Inverse Matrix

`MatrixInverse` — Compute a matrix inverse and check whether it is valid.

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** Inverse (zero on failure) `value`: `Matrix`, Valid (1=success, 0=failure) `valid`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-matrixmultiply"></span>
#### Matrix Multiply (Parent x Local)

`MatrixMultiply` — Multiply two matrices in input order.

- **Inputs:** Parent `parent`: `Matrix`, Local `local`: `Matrix`
- **Outputs:** Matrix `value`: `Matrix`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Attribute, Local Field, particle's Constraint, Motion graph of the preview

<span id="node-tomatrix3x3"></span>
#### To Matrix 3x3

`ToMatrix3x3` — Keeps the rotation and scale of a 3x4 matrix and drops its translation.

- **Inputs:** Matrix `matrix`: `Matrix3x4`
- **Outputs:** Matrix 3x3 `value`: `Matrix3x3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-tomatrix3x4"></span>
#### To Matrix 3x4

`ToMatrix3x4` — Converts a 3x3 or 4x4 matrix to 3x4. A 3x3 gets zero translation. A 4x4 keeps its first three rows; Valid is 0 when its last row was not (0, 0, 0, 1).

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** Matrix 3x4 `value`: `Matrix3x4`, Valid (1=affine, 0=dropped a projective row) `valid`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-tomatrix4x4"></span>
#### To Matrix 4x4

`ToMatrix4x4` — Widens a 3x4 affine matrix to 4x4 by adding the row (0, 0, 0, 1). Use it where a 4x4 matrix is expected, such as a Matrix Output Property.

- **Inputs:** Matrix `matrix`: `Matrix3x4`
- **Outputs:** Matrix 4x4 `value`: `Matrix4x4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-transform"></span>
#### Transform

`Transform` — Build a local matrix from position, rotation and scale. Optional Parent produces Parent × Local (rightmost acts first); disconnected leaves Local unchanged.

- **Inputs:** Parent (Optional parent matrix. Output is Parent × Local; disconnected uses Local unchanged.) `parent`: `Matrix3x4`, Position `position`: `FloatX3`, Rotation `rotation`: `FloatX3`, Scale `scale`: `FloatX3`
- **Outputs:** Matrix `value`: `Matrix3x4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Attribute, Local Field, particle's Constraint, Motion graph of the preview
- **Also found by:** `Make Transform`, `TRS`, `SRT`, `Position Rotation Scale`
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Rotation (degrees) (X roll, Y pitch, Z yaw) `rotation` (`vector3`): `[0, 0, 0]`
  - Scale `scale` (`vector3`): `[1, 1, 1]`
  - Product order (rightmost acts first) `order` (`TransformOrder`): TRS (0) — Options: TRS / TSR / RTS / RST / STR / SRT

<span id="node-transformdirection"></span>
#### Transform Direction

`TransformDirection` — Rotate (and scale) a vector by a matrix without its translation (w = 0): the matrix's rotation and scale apply, its translation does not.

- **Inputs:** Matrix `matrix`: `Matrix`, Direction `direction`: `FloatX3`
- **Outputs:** Direction `value`: `FloatX3`, W `w`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Direction `direction` (`vector3`): `[0, 0, 1]`

<span id="node-transformpoint"></span>
#### Transform Point

`TransformPoint` — Transform a point, including translation. With a **Transform** that only has a rotation, it turns the point around the origin. To move a point by an offset, use **Add**.

- **Inputs:** Matrix `matrix`: `Matrix`, Point (W=1) `point`: `FloatX3`
- **Outputs:** Point `value`: `FloatX3`, W `w`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Also found by:** `Rotate Point`, `Translate Point`
- **Settings and defaults:**
  - Point `point` (`vector3`): `[0, 0, 0]`

<span id="node-twopointtransform"></span>
#### Transform Between Points

`TwoPointTransform` — Places a mesh between two points, for beams, lasers and lightning between moving points. The matrix sits at the midpoint (or at Start), turns its Length axis toward End and scales that axis to the distance, so a mesh 1 m long along that axis reaches from Start to End. The other two axes are scaled by Width. Of those, the one after the Length axis (Y for X and Z, Z for Y) points as close to Up as it can; the last one completes a right-handed frame. When Up is parallel to the direction, +Z is used instead (+X when the direction is along Z). When Start and End are the same point, the rotation is none and the length is 0. Also outputs Length (the distance in metres) and Direction (unit vector from Start to End, zero when the points are the same).

- **Inputs:** Start `start`: `FloatX3`, End `end`: `FloatX3`, Up `up`: `FloatX3`, Width `width`: `Float`
- **Outputs:** Matrix `value`: `Matrix3x4`, Length `length`: `Float`, Direction `direction`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Start `start` (`vector3`): `[0, 0, 0]`
  - End `end` (`vector3`): `[0, 0, 1]`
  - Up `up` (`vector3`): `[0, 1, 0]`
  - Width `width` (`float`): `1.0`
  - Length axis (the mesh axis that runs from Start to End) `lengthAxis` (`TwoPointLengthAxis`): Y (1) — Options: X / Y / Z
  - Pivot `pivot` (`TwoPointPivot`): Center (midpoint; for meshes with a centre pivot) (0) — Options: Center (midpoint; for meshes with a centre pivot) / Start (for meshes whose pivot is at one end)

### Orientation {#family-12}

<span id="node-cameraanchor"></span>
#### Camera Anchor

`CameraAnchor` — A matrix that follows a camera for emitters that live around the player (rain, snow). Wire Current Camera's Camera Matrix in and the Anchor Matrix out to a particle's Emitter Matrix. Position follows the camera position only, with world axes; Position and yaw also turns around the world up axis to face where the camera looks (flattened onto the ground), without pitch or roll, so the volume does not tilt when the player looks up or down. Full rotation takes the camera's whole rotation (for volumes locked to the view). Offset moves the anchor in its own axes (for example 8 m ahead). Unconnected Camera Matrix is the world origin.

- **Inputs:** Camera Matrix `camera`: `Matrix`
- **Outputs:** Anchor Matrix `matrix`: `Matrix`
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - Follow `rotation` (`CameraAnchorFollow`): Position (0) — Options: Position / Position and yaw / Full rotation
  - Offset (m) `offset` (`vector3`): `[0, 0, 0]`

<span id="node-currentcamera"></span>
#### Current Camera

`CurrentCamera` — The effect camera supplied by the game for simulation, as a world Matrix in effect space (columns: Right, Up, Forward, Position) and Valid, plus its Projection (x: 0 perspective or 1 orthographic, y: vertical FOV in radians or orthographic height, z: aspect, w: near) and Cut (1 on the frame the camera jumped). View picks which camera: Game (the player's) by default, or any name whose camera the game supplies. Use Matrix Axes or Decompose Transform to read position and axes. Per-view drawing uses Render View in a Render Graph.

- **Inputs:** None
- **Outputs:** Camera Matrix `matrix`: `Matrix`, Valid `valid`: `Float`, Projection (mode, FOV or height, aspect, near) `projection`: `FloatX4`, Cut `cut`: `Float`
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - View `view` (`string`): `"Game"`

### Quaternion {#family-group-quaternion}

<span id="node-quaternionaxisangle"></span>
#### Quaternion Axis Angle

`QuaternionAxisAngle` — Normalize Axis and rotate right-handed by Angle in degrees. An axis of 0 gives no rotation. Euler X/Y use the opposite angle sign.

- **Inputs:** Axis `axis`: `FloatX3`, Angle (degrees) `angle`: `Float`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Axis `axis` (`vector3`): `[0, 0, 1]`
  - Angle (degrees) `angle` (`float`): `0`

<span id="node-quaternioncompose"></span>
#### Quaternion Compose XYZW

`QuaternionCompose` — Construct raw FloatX4 XYZW from four scalars, without normalization. W defaults to 1; zero is not a valid rotation.

- **Inputs:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - X `x` (`float`): `0`
  - Y `y` (`float`): `0`
  - Z `z` (`float`): `0`
  - W `w` (`float`): `1`

<span id="node-quaternionconjugate"></span>
#### Quaternion Conjugate

`QuaternionConjugate` — Return (-X,-Y,-Z,W), without normalization. This equals inverse only for unit quaternions.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionconstant"></span>
#### Quaternion

`QuaternionConstant` — A fixed rotation as XYZW (default (0, 0, 0, 1), no rotation). The value is normalized when the effect compiles; a zero value is a compile error.

- **Inputs:** Implicit definition port: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Quaternion (XYZW) `value` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionfromeuler"></span>
#### Quaternion From Euler

`QuaternionFromEuler` — Degrees, matching LIBERA matrices: Rz(Yaw)*Ry(-Pitch)*Rx(-Roll). Produces XYZW, not Euler vector components.

- **Inputs:** Roll Pitch Yaw (degrees) `euler`: `FloatX3`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Roll X / Pitch Y / Yaw Z (degrees) `euler` (`vector3`): `[0, 0, 0]`

<span id="node-quaternionidentity"></span>
#### Quaternion Identity

`QuaternionIdentity` — No rotation: FloatX4 XYZW = (0,0,0,1). Use Break Vector4 to read individual X/Y/Z/W pins.

- **Inputs:** None
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview

<span id="node-quaternioninverse"></span>
#### Quaternion Inverse

`QuaternionInverse` — Return conjugate(q)/length(q)^2, including non-unit inputs. Zero fails.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionmultiply"></span>
#### Quaternion Multiply

`QuaternionMultiply` — Hamilton product A*B: apply B first, then A. No automatic normalization or vector rotation.

- **Inputs:** A (applied second) `a`: `FloatX4`, B (applied first) `b`: `FloatX4`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - A (applied second) `a` (`vector4`): `[0, 0, 0, 1]`
  - B (applied first) `b` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionnormalize"></span>
#### Quaternion Normalize

`QuaternionNormalize` — Normalize XYZW robustly; a zero quaternion fails instead of becoming identity.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionrotatevector"></span>
#### Quaternion Rotate Vector

`QuaternionRotateVector` — Explicitly rotate a vector by normalized XYZW, without translation or scale. Zero quaternion fails.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`, Vector `vector`: `FloatX3`
- **Outputs:** Rotated Vector `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`
  - Vector `vector` (`vector3`): `[1, 0, 0]`

<span id="node-quaternionslerp"></span>
#### Quaternion Slerp

`QuaternionSlerp` — Normalize both endpoints and use the shortest rotation arc. Clamp T to 0..1; handle q/-q and nearly identical endpoints. Zero endpoints fail.

- **Inputs:** From XYZW `a`: `FloatX4`, To XYZW `b`: `FloatX4`, T (0..1) `t`: `Float`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - From (XYZW) `a` (`vector4`): `[0, 0, 0, 1]`
  - To (XYZW) `b` (`vector4`): `[0, 0, 0, 1]`
  - T (0..1) `t` (`float`): `0.5`

<span id="node-quaterniontoeuler"></span>
#### Quaternion To Euler

`QuaternionToEuler` — Normalize XYZW and return matrix-compatible Roll/Pitch/Yaw degrees. At gimbal lock Roll is zero; zero quaternion fails.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`
- **Outputs:** Roll Pitch Yaw (degrees) `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaterniontomatrix"></span>
#### Quaternion To Matrix

`QuaternionToMatrix` — The rotation matrix (3x3) of a quaternion XYZW, normalized first; a zero quaternion gives the identity. Use To Matrix 3x4 to add a translation, or Transform Direction to rotate a vector by any matrix.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`
- **Outputs:** Matrix 3x3 `value`: `Matrix3x3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

### Random {#family-group-random}

<span id="node-randomfloat"></span>
#### Random Scalar

`RandomFloat` — Stateless Seed/SampleIndex sampling between Min and Max; reversed bounds swap. Both identifiers must be integers 0..4294967295, carried on Scalar pins. Unconnected, Seed is the particle's in a CPU stage or Render Graph, and a Sample Index of 0 is a number from the node's id, so each particle and each node gets its own value. Node Seed (0..65535) picks this node's own sequence: another Node Seed draws other values from the same Seed, and the same Node Seed repeats; it still follows the particle's and the instance's seed. On the GPU, the same draw is random(seed, sample, nodeSeed * 65536u).

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min `min`: `Float`, Max `max`: `Float`, Node Seed (0..65535) `nodeSeed`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`
  - Min `min` (`float`): `0`
  - Max `max` (`float`): `1`
  - Node Seed (integer 0..65535) `nodeSeed` (`float`): `0`
  - Random from `seedFrom` (`RandomSeedSource`): As what it is in (0) — Options: As what it is in / Always the same / Shared (game) / Truly Random

<span id="node-randominsphere"></span>
#### Random In Sphere

`RandomInSphere` — Stateless point in the unit ball with volume-weighted cube-root radius. Seed/SampleIndex are unsigned 32-bit integer-valued Floats. Unconnected, Seed is the particle's in a CPU stage or Render Graph, and a Sample Index of 0 is a number from the node's id, so each particle and each node gets its own value. Node Seed (0..65535) picks this node's own sequence: another Node Seed draws other values from the same Seed, and the same Node Seed repeats; it still follows the particle's and the instance's seed. On the GPU, the same draw is random(seed, sample, nodeSeed * 65536u).

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Node Seed (0..65535) `nodeSeed`: `Float`
- **Outputs:** Point `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`
  - Node Seed (integer 0..65535) `nodeSeed` (`float`): `0`
  - Random from `seedFrom` (`RandomSeedSource`): As what it is in (0) — Options: As what it is in / Always the same / Shared (game) / Truly Random

<span id="node-randomint"></span>
#### Random Integer (Scalar)

`RandomInt` — Integer-valued Scalar in inclusive Min..Max; reversed bounds swap. Bounds must be signed 32-bit integers. Rejection removes modulo mapping bias. Use Scalar To Int32 explicitly. Unconnected, Seed is the particle's in a CPU stage or Render Graph, and a Sample Index of 0 is a number from the node's id, so each particle and each node gets its own value. Node Seed (0..65535) picks this node's own sequence: another Node Seed draws other values from the same Seed, and the same Node Seed repeats; it still follows the particle's and the instance's seed. On the GPU, the same draw is random(seed, sample, nodeSeed * 65536u).

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min (inclusive integer) `min`: `Float`, Max (inclusive integer) `max`: `Float`, Node Seed (0..65535) `nodeSeed`: `Float`
- **Outputs:** Integer (Scalar) `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`
  - Min (inclusive integer) `min` (`float`): `0`
  - Max (inclusive integer) `max` (`float`): `10`
  - Node Seed (integer 0..65535) `nodeSeed` (`float`): `0`
  - Random from `seedFrom` (`RandomSeedSource`): As what it is in (0) — Options: As what it is in / Always the same / Shared (game) / Truly Random

<span id="node-randomunitsphere"></span>
#### Random Unit Sphere

`RandomUnitSphere` — Stateless direction on the unit sphere, using equal-area Z/azimuth sampling. Seed/SampleIndex are unsigned 32-bit integer-valued Floats. Unconnected, Seed is the particle's in a CPU stage or Render Graph, and a Sample Index of 0 is a number from the node's id, so each particle and each node gets its own value. Node Seed (0..65535) picks this node's own sequence: another Node Seed draws other values from the same Seed, and the same Node Seed repeats; it still follows the particle's and the instance's seed. On the GPU, the same draw is random(seed, sample, nodeSeed * 65536u).

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Node Seed (0..65535) `nodeSeed`: `Float`
- **Outputs:** Unit Direction `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`
  - Node Seed (integer 0..65535) `nodeSeed` (`float`): `0`
  - Random from `seedFrom` (`RandomSeedSource`): As what it is in (0) — Options: As what it is in / Always the same / Shared (game) / Truly Random

<span id="node-randomvector3"></span>
#### Random Vector3

`RandomVector3` — Stateless XYZ box sampling with distinct component streams. Reversed Min/Max components swap independently. Seed/SampleIndex are unsigned 32-bit integer-valued Floats. Unconnected, Seed is the particle's in a CPU stage or Render Graph, and a Sample Index of 0 is a number from the node's id, so each particle and each node gets its own value. Node Seed (0..65535) picks this node's own sequence: another Node Seed draws other values from the same Seed, and the same Node Seed repeats; it still follows the particle's and the instance's seed. On the GPU, the same draw is random(seed, sample, nodeSeed * 65536u).

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min XYZ `min`: `FloatX3`, Max XYZ `max`: `FloatX3`, Node Seed (0..65535) `nodeSeed`: `Float`
- **Outputs:** Vector `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`
  - Min XYZ `min` (`vector3`): `[0, 0, 0]`
  - Max XYZ `max` (`vector3`): `[1, 1, 1]`
  - Node Seed (integer 0..65535) `nodeSeed` (`float`): `0`
  - Random from `seedFrom` (`RandomSeedSource`): As what it is in (0) — Options: As what it is in / Always the same / Shared (game) / Truly Random

### Curve nodes {#family-0}

<span id="node-floatfcurve"></span>
#### Scalar F-Curve

`FloatFCurve` — Gives the value of an F-Curve at the time wired into Time. Without a wire it follows the node Time: seconds since the effect or Spawnable instance started. For a curve over a particle's life, wire Particle Age (seconds) or the normalized age (0 to 1) into Time.

- **Inputs:** Time `time`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Table `lut` (`string`): `""`
  - Table samples (0 = effect setting) `lutSamples` (`int`): `0`
  - Table precision `lutBits` (`string`): `""`


<span id="category-composition"></span>
## Groups and host I/O

### Graph nodes {#family-4}

<span id="node-graphgroup"></span>
#### Graph Group

`GraphGroup` — Organize graph contents and expose a group boundary.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** every graph

<span id="node-spawnablegroup"></span>
#### Spawnable Group

`SpawnableGroup` — Double-click to edit the spawned instance. Then fires immediately on Spawn; Destroy fires only on natural expiry, not manual stop. While Paused is on, its instances stand still: their time stops, nothing of them is computed, and they stay drawn as they were.

- **Inputs:** Spawn `spawn`: `Signal`, Instance Matrix `instanceMatrix`: `Matrix`, Paused `paused`: `Bool`
- **Outputs:** Then (immediate) `then`: `Signal`, Destroy (natural) `destroy`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - Instance Matrix binding `instanceMatrixBinding` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live
  - Random from `seedFrom` (`SystemSeedSource`): Effect (0) — Options: Effect / Always the same (its Seed) / Truly Random
  - Seed `seed` (`float`): `0`

### Group boundary {#family-5}

<span id="node-groupinputbool"></span>
#### Group Input (Bool)

`GroupInputBool` — Define a value input at the boundary of the containing Group.

- **Inputs:** Default `value`: `Bool`
- **Outputs:** Implicit definition port: `Bool`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`bool`): `false`

<span id="node-groupinputcolor"></span>
#### Group Input (Color)

`GroupInputColor` — Define a value input at the boundary of the containing Group.

- **Inputs:** Default `value`: `Color`
- **Outputs:** Implicit definition port: `Color`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`color`): `[0, 0, 0, 1]`

<span id="node-groupinputfloat"></span>
#### Group Input (Scalar)

`GroupInputFloat` — Define a value input at the boundary of the containing Group.

- **Inputs:** Default `value`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`float`): `0`

<span id="node-groupinputint32"></span>
#### Group Input (Int32)

`GroupInputInt32` — Define a value input at the boundary of the containing Group.

- **Inputs:** Default `value`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`int`): `0`

<span id="node-groupinputmatrix"></span>
#### Group Input (Matrix)

`GroupInputMatrix` — Define a value input at the boundary of the containing Group.

- **Inputs:** Default `value`: `Matrix`
- **Outputs:** Implicit definition port: `Matrix`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview

<span id="node-groupinputsignal"></span>
#### Group Input (Signal)

`GroupInputSignal` — Define a signal input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Signal`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview

<span id="node-groupinputvector2"></span>
#### Group Input (Vector2)

`GroupInputVector2` — Define a value input at the boundary of the containing Group.

- **Inputs:** Default `value`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`vector2`): `[0, 0]`

<span id="node-groupinputvector3"></span>
#### Group Input (Vector3)

`GroupInputVector3` — Define a value input at the boundary of the containing Group.

- **Inputs:** Default `value`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-groupinputvector4"></span>
#### Group Input (Vector4)

`GroupInputVector4` — Define a value input at the boundary of the containing Group.

- **Inputs:** Default `value`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-groupoutputbool"></span>
#### Group Output (Bool)

`GroupOutputBool` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Bool`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`bool`): `false`

<span id="node-groupoutputcolor"></span>
#### Group Output (Color)

`GroupOutputColor` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Color`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`color`): `[0, 0, 0, 1]`

<span id="node-groupoutputfloat"></span>
#### Group Output (Scalar)

`GroupOutputFloat` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`float`): `0`

<span id="node-groupoutputint32"></span>
#### Group Output (Int32)

`GroupOutputInt32` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Int32`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`int`): `0`

<span id="node-groupoutputmatrix"></span>
#### Group Output (Matrix)

`GroupOutputMatrix` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Matrix`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview

<span id="node-groupoutputsignal"></span>
#### Group Output (Signal)

`GroupOutputSignal` — Define a signal output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview

<span id="node-groupoutputvector2"></span>
#### Group Output (Vector2)

`GroupOutputVector2` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `FloatX2`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`vector2`): `[0, 0]`

<span id="node-groupoutputvector3"></span>
#### Group Output (Vector3)

`GroupOutputVector3` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `FloatX3`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-groupoutputvector4"></span>
#### Group Output (Vector4)

`GroupOutputVector4` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `FloatX4`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

### Game I/O {#family-3}

<span id="node-inputproperty"></span>
#### Input Property

`InputProperty` — Define a value input at the boundary of the effect root and host.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, World Field, Local Field
- **Settings and defaults:**
  - Scope `scope` (`string`): `"Effect"`
  - Name `name` (`string`): `""`
  - Type `valueType` (`PropertyValueType`): Scalar (0) — Options: Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / Bool / World Position
  - Initial value `initialValue` (`float`): `0`

<span id="node-inputsignal"></span>
#### Input Signal

`InputSignal` — An event the game fires. With a Value Type, each firing also brings its own value on the Value pin; see Game I/O, Signals with a value.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - Scope `scope` (`string`): `"Effect"`
  - Name `name` (`string`): `""`
  - Value Type `valueType` (`SignalValueType`): None (0) — Options: None / Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / World Position
  - Preview Value `previewValue` (`vector4`): `[0, 0, 0, 0]`

<span id="node-outputproperty"></span>
#### Output Property

`OutputProperty` — Define a value output at the boundary of the effect root and host.

- **Inputs:** Value `value`: `Float`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Type `valueType` (`PropertyValueType`): Scalar (0) — Options: Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / Bool / World Position

<span id="node-outputsignal"></span>
#### Output Signal

`OutputSignal` — An event sent to the game each time a Signal arrives. With a Value Type, the event carries its Value pin's value. Many flames in one effect: put it inside their Spawnable Group, and the event says which one sent it (Game I/O, State Signal).

- **Inputs:** Signal `signal`: `Signal`, Position `position`: `FloatX3`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - Scope `scope` (`string`): `"Effect"`
  - Name `name` (`string`): `""`
  - Value Type `valueType` (`SignalValueType`): None (0) — Options: None / Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / World Position

<span id="node-ownerdiscontinuity"></span>
#### Owner Discontinuity

`OwnerDiscontinuity` — Tells the effect its owner jumped this frame: a camera cut, a switch to another camera or bone, a teleport. The game reports it (Report Owner Discontinuity), or the engine glue detects it (re-attached to another parent, moved further than the teleport distance in one frame, or a Current Camera cut; switchable per effect). What happens is up to the graph: wire Then or Happened into an Emission burst (prefill), a particle input that sets Life to 0 (kill) or adds Offset to Position (relocate); branch on Kind or Distance. Kind is the game's own value (0 or more), or -1 re-attached, -2 teleport, -3 camera cut. On frames where Happened is 0 the other outputs keep the last report.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`, Happened `active`: `Float`, Kind `kind`: `Float`, Offset `offset`: `FloatX3`, Distance `distance`: `Float`, Delta Matrix `delta`: `Matrix`, Previous Matrix `previous`: `Matrix`, New Matrix `next`: `Matrix`
- **Usable in:** Effect Graph

### Instance Game I/O {#family-6}

<span id="node-instanceinputproperty"></span>
#### Instance Input Property

`InstanceInputProperty` — Define a value input at the boundary of a spawned instance and host.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Type `valueType` (`PropertyValueType`): Scalar (0) — Options: Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / Bool / World Position
  - Initial value `initialValue` (`float`): `0`

<span id="node-instanceinputsignal"></span>
#### Instance Input Signal

`InstanceInputSignal` — An Input Signal for one spawned instance; with a Value Type each firing brings its own value.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Value Type `valueType` (`SignalValueType`): None (0) — Options: None / Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / World Position
  - Preview Value `previewValue` (`vector4`): `[0, 0, 0, 0]`

<span id="node-instanceoutputproperty"></span>
#### Instance Output Property

`InstanceOutputProperty` — Define a value output at the boundary of a spawned instance and host.

- **Inputs:** Value `value`: `Float`
- **Outputs:** None
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Type `valueType` (`PropertyValueType`): Scalar (0) — Options: Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / Bool / World Position

<span id="node-instanceoutputsignal"></span>
#### Instance Output Signal

`InstanceOutputSignal` — An Output Signal of one spawned instance; with a Value Type the event carries its value.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Usable in:** Spawnable Group
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Value Type `valueType` (`SignalValueType`): None (0) — Options: None / Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / World Position

### Host transforms {#family-11}

<span id="node-instancematrix"></span>
#### Instance Matrix

`InstanceMatrix` — This Spawnable instance's transform: the value wired into the group's Instance Matrix pin (identity when nothing is wired). Wire it into an Emitter or Draw Matrix to place the instance's particles there. Its position is also where the instance is measured from for LOD, draw order and bounds.

- **Inputs:** Implicit definition port: `Matrix`
- **Outputs:** Matrix `value`: `Matrix3x4`
- **Usable in:** Spawnable Group

<span id="node-ownermatrix"></span>
#### Owner Matrix

`OwnerMatrix` — Read the owner transform supplied by the host.

- **Inputs:** Implicit definition port: `Matrix`
- **Outputs:** Matrix `value`: `Matrix3x4`
- **Usable in:** Effect Graph, Spawnable Group, Attribute, Local Field, particle's Constraint


<span id="category-visuals"></span>
## Rendering and particles

### Rendering {#family-14}

<span id="node-cpuparticledecalrenderer"></span>
#### CPU Decal Renderer

`CpuParticleDecalRenderer` — Projects a decal box at every live CPU particle (or a Direct Draw point) onto the scene: scorch marks, ground magic circles, impact marks. The Render Graph places each box: Position is its center, Y Axis the surface normal it projects along (down onto the ground by default), X Axis / Z Axis its footprint, Size (metres) its width (X), projection depth (Y) and length (Z), Color its tint (alpha fades it). Wire an Engine Material that is a decal material in each engine (Unreal: Deferred Decal domain; Unity: a URP decal shader; Godot: a StandardMaterial3D whose albedo, normal and emission textures the Decal uses). Without one, the decal shows as a plain square; a Procedural Material cannot draw a decal. Max angle limits the surfaces it lands on (180 = every surface). Drawn by the engine's own decals, so they follow its lighting and limits (see Engine differences).

- **Inputs:** Material `material`: `Material`
- **Outputs:** None
- **Usable in:** particle level
- **Needs from the engine:** Decals ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Max angle `maxAngle` (`float`): `180`

<span id="node-cpuparticlelightrenderer"></span>
#### CPU Light Renderer

`CpuParticleLightRenderer` — Lets live CPU particles (or a Direct Draw point) light the scene around them. The Render Graph gives each light its Position, Color (alpha multiplies), Brightness (1 lights a white matte surface one metre away to white) and Radius in metres, where the light ends. Light type: a Fake light is drawn over the picture and is cheap with many lights; an Engine light is a real light of the engine, and at most Engine lights at once particles are one, the strongest first. Where a renderer cannot draw fake lights, the card makes engine lights. Neither has shadows: the light goes through walls, so keep the Radius small near thin ones.

- **Inputs:** None
- **Outputs:** None
- **Usable in:** particle level
- **Needs from the engine:** Lights ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Light type `lightType` (`string`): `"fake"`
  - Engine lights at once `maxLights` (`int`): `8`

<span id="node-cpuparticlemetaballrenderer"></span>
#### CPU Metaball Renderer

`CpuParticleMetaballRenderer` — Surfaces live CPU particles (or a Direct Draw point) as a smooth fused 3D metaball mesh via Marching Cubes. Wire an Engine Material or Procedural Material to Material, or leave unconnected for a plain surface that is lighter where it faces the camera. Particle colors blend smoothly across the surface as vertex colors. Cast Shadows makes an Opaque or Masked material cast shadows; it is off at first. Shape makes every particle a Box, Capsule or Ring; connect the Shape output of the Render Graph (0 Sphere, 1 Box, 2 Capsule, 3 Ring) to choose for each particle, so that different shapes melt into each other. Size is the whole box around the shape in metres (a capsule stands along Y, a ring lies flat with Y as its thickness), the three axes turn it, and Melt Width is how far from its face it reaches for others (at least one Voxel Size). A Sphere uses Radius only.

- **Inputs:** Material `material`: `Material`
- **Outputs:** None
- **Usable in:** particle level
- **Needs from the engine:** CPU metaballs ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Shape `shape` (`string`): `"sphere"`
  - Iso Level `isoLevel` (`float`): `0.5`
  - Voxel Size `voxelSize` (`float`): `0.1`
  - Max Grid Resolution `maxGridResolution` (`int`): `48`
  - Cast Shadows `castShadows` (`bool`): `false`

<span id="node-cpuparticlemodeldraw"></span>
#### CPU Model Renderer

`CpuParticleModelDraw` — Draws a model at each live CPU particle (or once, in a Direct Draw). Wire an Engine Model or a Procedural Model to its Model pin. A material on its Material pin (an Engine Material or a Procedural Material) replaces the model's own materials. Its Render Graph sets position, axes, scale and color. The color reaches the material as per-instance custom data (Unreal PerInstanceCustomData 0-3, Godot INSTANCE_CUSTOM, Unity _LiberaCustomData). On Unity, where the models are expanded into one mesh, the color arrives in the highest unused TexCoord instead. On Unreal every material needs Used with Instanced Static Meshes; without it the renderer is not drawn and a warning names the material. Sort particles orders the models back to front or by age. Cast Shadows makes an Opaque or Masked material cast shadows; it is off at first.

- **Inputs:** Model `model`: `Model`, Material `material`: `Material`
- **Outputs:** None
- **Usable in:** particle level
- **Needs from the engine:** CPU models ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Sort particles `sortMode` (`string`): `"None"`
  - Sort method `sortMethod` (`string`): `"Exact"`
  - Cells per axis `sortCells` (`int`): `4`
  - Buckets `sortBuckets` (`int`): `128`
  - Cast Shadows `castShadows` (`bool`): `false`

<span id="node-cpuparticleradialblurrenderer"></span>
#### CPU Radial Blur Renderer

`CpuParticleRadialBlurRenderer` — Blurs the picture outward from every live CPU particle (or from a Direct Draw point). Its Render Graph sets each place: Reach (metres) is where the blur ends, Strength how much of it there is, Length how far along the ray (a part of the distance to the place), Falloff how fast it gets weaker, and Spin turns it into a swirl. Big and small blasts can stand side by side, as many as you like. A place behind the camera blurs nothing, and what stands in front of a place stays sharp unless "Spare what stands in front" is off. The scene needs a LiberaFx Post Process Controller, as for the other values of the post process. For more than a few hundred places, give fewer particles a longer Reach.

- **Inputs:** None
- **Outputs:** None
- **Usable in:** particle level
- **Needs from the engine:** Post Process ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Spare what stands in front `depthTest` (`bool`): `true`

<span id="node-cpuparticleribbonrenderer"></span>
#### CPU Ribbon Renderer

`CpuParticleRibbonRenderer` — Draws a ribbon through the points of a named topology (◆ name), or, in a Direct Draw, through the Ribbon Point List or Point History wired to its Points pin, with width, tint, facing, single/cross, loop (join the last point to the first, closing a ring) and UV controls. Its Render Graph places each point. Its look comes only from the material on its Material pin on the container: an Engine Material (one material) or a Procedural Material; with none, a built-in white ribbon coloured by its points. A GPU Ribbon Renderer puts a Procedural Material's texture on its strips, and draws the strips as a surface with an Engine Material.

- **Inputs:** Points `points`: `RibbonPoints`, Material `material`: `Material`, Width multiplier `width`: `Float`, Tint `tint`: `FloatX4`, Draw Matrix `drawMatrix`: `Matrix`
- **Outputs:** Implicit definition port: `RenderInstance`
- **Usable in:** particle level
- **Needs from the engine:** CPU ribbons ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Topology `topology` (`string`): `""`
  - Width multiplier `width` (`float`): `1`
  - Tint `tint` (`vector4`): `[1, 1, 1, 1]`
  - Camera facing `cameraFacing` (`bool`): `true`
  - Cross ribbon (2 planes) `crossRibbon` (`bool`): `false`
  - Loop `loop` (`bool`): `false`
  - Exposure compensation (0-1, no material) `exposureCompensation` (`float`): `0`
  - Fixed up `up` (`vector3`): `[0, 1, 0]`
  - UV mode `uvMode` (`RibbonUvMode`): Stretch (0) — Options: Stretch / Tile / 3-Slice (Length) / 3-Slice (Ratio) / Tile (World)
  - Repeat length `repeatLength` (`float`): `1`
  - Head length `headLength` (`float`): `1`
  - Tail length `tailLength` (`float`): `1`
  - Head ratio (0-1) `headRatio` (`float`): `0.25`
  - Tail ratio (0-1) `tailRatio` (`float`): `0.25`
  - Head U end (3-Slice) `headU` (`float`): `0.25`
  - Tail U width (3-Slice) `tailU` (`float`): `0.25`

<span id="node-cpuparticlespritedraw"></span>
#### CPU Sprite Renderer

`CpuParticleSpriteDraw` — Draws a quad at every live CPU particle with its material: an Engine Material or a Procedural Material; without one, a plain square in the particle's colour, blended as alpha (for a glow, wire a Procedural Material with Blend Additive). Sprite editor animation plays through the material (LiberaFlipbookSample); Frame blending crossfades frames for slow motion. Sort particles draws alpha-blended smoke back to front (view depth or distance) or by age.

- **Inputs:** Material `material`: `Material`
- **Outputs:** None
- **Usable in:** particle level
- **Needs from the engine:** CPU sprites ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Sort particles `sortMode` (`string`): `"None"`
  - Sort method `sortMethod` (`string`): `"Exact"`
  - Cells per axis `sortCells` (`int`): `4`
  - Buckets `sortBuckets` (`int`): `128`
  - Frame blending `frameBlend` (`bool`): `false`
  - Draw scale `drawScale` (`float`): `1`

<span id="node-directdraw"></span>
#### Direct Draw

`DirectDraw` — Draws once at its Draw Matrix with renderer cards. Each renderer has a Render Graph. Open it to see its renderers.

- **Inputs:** Draw Matrix `drawMatrix`: `Matrix`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - Write to World Field `fieldWrite` (`bool`): `false`

<span id="node-enginematerial"></span>
#### Engine Material

`EngineMaterial` — Bind an engine material asset and its dynamic parameters to a renderer Material input.

- **Inputs:** None
- **Outputs:** Material `value`: `Material`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Material schema `materialSchema` (`string`): `"{\"version\":1,\"materials\":[],\"parameters\":[]}"`

<span id="node-enginemodel"></span>
#### Engine Model

`EngineModel` — Bind an engine model asset, its material slots and dynamic parameters to a renderer Model input. A Model input also takes a Procedural Model.

- **Inputs:** None
- **Outputs:** Model `value`: `Model`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Model `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"{\"version\":1,\"materials\":[],\"parameters\":[]}"`

<span id="node-enginetexture"></span>
#### Engine Texture

`EngineTexture` — An engine texture asset (one per target engine). Wire it into a texture parameter pin of an Engine Material or a renderer material, or into a texture pin of a Procedural Material. On a Procedural Material, Edge says what is beyond the picture (Stop keeps the colour of the edge), and Read as makes a direction of a normal map.

- **Inputs:** None
- **Outputs:** Texture `value`: `Texture`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Texture `assetPath` (`string`): `""`
  - Edge `edge` (`string`): `"repeat"`
  - Read as `readAs` (`string`): `"color"`

<span id="node-vertexanimation"></span>
#### Vertex Animation

`VertexAnimation` — A model that moves by itself, from an animated .glb: a waving flag, a box that breaks. The editor reads the file once and keeps every frame in the project, so neither the game nor another PC needs the file. Nothing is simulated in the game, and every copy can be at another time. Parts that move, turn and shrink, shapes that blend (morph targets), bones and the plain colours of materials are read; textures are not. Connect it to the Model input of a Model Renderer. It runs by itself at the speed of the file: a loop goes on, anything else stops at its end. A particle uses its age, Direct Draw the time of the effect. To drive it yourself, wire 0 to 1 to Animation on the Render Output of the renderer. Example: Vertex Animation "flag.glb" → Model Renderer; every flag waves.

- **Inputs:** None
- **Outputs:** Model `value`: `Model`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, Motion graph of the preview
- **Needs from the engine:** Vertex Animation ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - File `file` (`string`): `""`
  - Loop `loop` (`string`): `"auto"`
  - Start `start` (`string`): `"together"`
  - Frames a second `frameRate` (`float`): `30.0`
  - Places (.exr) `textureFile` (`string`): `""`
  - Normals or rotations (.exr) `textureSecond` (`string`): `""`
  - Movement of the textures `textureMovement` (`string`): `"vertices"`
  - Frames of the textures (0: all) `textureFrames` (`int`): `0`
  - Smallest value (scaled textures) `textureLow` (`float`): `0.0`
  - Largest value (scaled textures) `textureHigh` (`float`): `0.0`
  - Layout of the textures `textureLayout` (`string`): `"auto"`

### Ribbon {#family-group-ribbon}

<span id="node-ribbonpointhistory"></span>
#### Ribbon Point History

`RibbonPointHistory` — Samples position, width and color over time to provide a trail bounded by capacity, age and Maximum length (first limit wins, the tail cut smoothly) to a Direct Ribbon Renderer or a named topology.

- **Inputs:** Position `position`: `FloatX3`, Width `width`: `Float`, Color `color`: `FloatX4`
- **Outputs:** Implicit definition port: `RibbonPoints`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Source name `sourceName` (`string`): `""`
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Width `width` (`float`): `1`
  - Color `color` (`vector4`): `[1, 1, 1, 1]`
  - Capacity `capacity` (`int`): `64`
  - Maximum age (seconds) `maxAge` (`float`): `1`
  - Maximum length (0 off) `maxLength` (`float`): `0`
  - Point spacing `minDistance` (`float`): `0`

<span id="node-ribbonpointlist"></span>
#### Ribbon Point List

`RibbonPointList` — Provides an ordered list of positions for a Direct Ribbon Renderer (wire it to the Direct Draw's Points pin) or a named topology; add or remove Position pins (2-64) on the node or inspector to connect them dynamically.

- **Inputs:** Position 0–63 `position0..63`: `FloatX3` (dynamic 2–64, default 2)
- **Outputs:** Implicit definition port: `RibbonPoints`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Source name `sourceName` (`string`): `""`

### Emitters {#family-group-emitters}

<span id="node-emitfromshape"></span>
#### Emit from Shape

`EmitFromShape` — Gives each new particle a place on a shape of the Attribute Graph: on its points, its surface, its edge or inside it. Follow emitter moves and turns the place with the effect. Offset is added in the shape's own space. Inside a shape, Normal is the direction from the middle, not the normal of the skin.

- **Inputs:** Offset `offset`: `FloatX3`
- **Outputs:** Position `position`: `FloatX3`, Normal `normal`: `FloatX3`, Location `location`: `Location`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Shape `pointSet` (`string`): `""`
  - Pick `pick` (`string`): `"surface"`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - Follow emitter `followEmitter` (`bool`): `true`

<span id="node-emitterrate"></span>
#### Emitter Rate

`EmitterRate` — Integrates particles per second into a cumulative requested count. Fractional counts accumulate per emitter instance; repeated evaluation at the same time does not emit twice. Duration ends the births that many seconds after the effect or its Spawnable Group started; 0 has no end. Add the output to Spawn requests inside Emission. No update Signal is required.

- **Inputs:** Particles / second `rate`: `Float`
- **Outputs:** Emitted total `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, Custom Topology, Point Attributes
- **Settings and defaults:**
  - Particles / second `rate` (`float`): `30`
  - Duration (s) `duration` (`float`): `0`

<span id="node-eventofparticle"></span>
#### Event of Particle

`EventOfParticle` — In Spawn: the event that a particle was born for, when Burst per Event in the same particle makes it. Location goes into Read Point Attributes. Event number counts the events of one frame from 0, Number in its burst the particles of one event from 0, and Part of its burst goes from 0 to 1. If the particle also has a rate or other bursts, those births come after the events and get the Location of the last one: give them a Particle card of their own.

- **Inputs:** None
- **Outputs:** Location `location`: `Location`, Event number `event`: `Float`, Number in its burst `place`: `Float`, Part of its burst `part`: `Float`
- **Usable in:** CPU Spawn stage, GPU Spawn stage
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`

<span id="node-pointset"></span>
#### Point Set

`PointSet` — Names a Point Set of the Attribute Graph and gives it as a value. Wire it to the Point Set input of Point Set Sample, Point Set Info, Sample Curve or Follow Curve; without a wire those read the one named on their card. Put several into a Select to choose the shape while playing: a number or a Bool chooses, and every shape is in the package.

- **Inputs:** None
- **Outputs:** Point Set `value`: `PointSet`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Also found by:** `shape`, `choose shape`, `switch shape`, `形`, `形を選ぶ`, `形状`
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`

<span id="node-pointsetcount"></span>
#### Point Set Count

`PointSetCount` — The number of points (or triangles) in a Point Set, for Emission graphs: wire it into a Burst's value to spawn one particle per point. A weighted set (Point Set Weight) counts only its selected part. Engine meshes count once the engine has sent the mesh, so their count is 0 until then.

- **Inputs:** None
- **Outputs:** Count `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`
  - Count `domain` (`string`): `"vertex"`

<span id="node-pointsetcurvefollow"></span>
#### Follow Curve

`PointSetCurveFollow` — Moves a particle along a curve Point Set every step and sets its position. u = Start U (plus the global u of Start Location, when connected) + Speed × Age; the particle circles the curve at Radius, turning at Angular speed from Phase, in the plane of the curve's Normal and Binormal. At the end: Loop wraps u, Clamp stops at the end, Kill ends the particle when u leaves 0 to 1. Matrix places the curve (the Emitter Input matrix when unconnected). Curve number chooses a curve of a Point Set that holds several, such as a Text as Curves. Put it in the Update stage's signal chain; with a Ribbon renderer it draws a spiral.

- **Inputs:** Signal `signal`: `Signal`, Start Location `location`: `Location`, Start U `start`: `Float`, Speed (u/s) `speed`: `Float`, Radius `radius`: `Float`, Angular speed (deg/s) `angularSpeed`: `Float`, Phase (deg) `phase`: `Float`, Age `age`: `Float`, Matrix `matrix`: `Matrix`, Point Set `pointSet`: `PointSet`, Curve number `curve`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`
  - At the end `end` (`string`): `"loop"`
  - Start U `start` (`float`): `0`
  - Speed (u/s) `speed` (`float`): `0.25`
  - Radius `radius` (`float`): `0`
  - Angular speed (deg/s) `angularSpeed` (`float`): `360`
  - Phase (deg) `phase` (`float`): `0`
  - Curve number `curve` (`float`): `0`

<span id="node-pointsetcurvesample"></span>
#### Sample Curve

`PointSetCurveSample` — Reads a curve Point Set at a global u (0 start, 1 end, by length; closed curves wrap): Position, Tangent, Normal, Binormal and the Curve Matrix, whose X, Y and Z axes are Normal, Binormal and Tangent times the knot Scale and whose origin is Position. Location, Scale, Length (from the start) and Roll are under advanced. Curve number (advanced) chooses a curve of a Point Set that holds several, such as a Text as Curves; numbers past the last begin again, so a Particle ID spreads the particles over all of them. Positions are in the curve's own space; move them with the Emitter Input matrix (Transform Point).

- **Inputs:** U `u`: `Float`, Point Set `pointSet`: `PointSet`, Curve number `curve`: `Float`
- **Outputs:** Position `position`: `FloatX3`, Tangent `tangent`: `FloatX3`, Normal `normal`: `FloatX3`, Binormal `binormal`: `FloatX3`, Curve Matrix `matrix`: `Matrix`, Location `location`: `Location`, Scale `scale`: `FloatX3`, Length `length`: `Float`, Roll `roll`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`
  - U `u` (`float`): `0`
  - Curve number `curve` (`float`): `0`

<span id="node-pointsetinfo"></span>
#### Point Set Info

`PointSetInfo` — The number of points (vertices) and triangles in a Point Set.

- **Inputs:** Point Set `pointSet`: `PointSet`
- **Outputs:** Point count `pointCount`: `Float`, Triangle count `primitiveCount`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`

<span id="node-pointsetread"></span>
#### Read Point Attributes

`PointSetRead` — Reads the attributes of a Point Set at a Location: Position, Normal, UV0 and Color (Tangent, UV1, Binormal and Scale under advanced). On a triangle they are blended from its corners, so a particle stays on the surface while the model animates. On a curve, Normal, Binormal and Tangent are its frame, UV0 is (global u, segment u), UV1 is (length so far, roll) and Scale the knots' scale. Positions are in the model's own space; move them with the Emitter Input matrix.

- **Inputs:** Location `location`: `Location`
- **Outputs:** Position `Position`: `FloatX3`, Normal `Normal`: `FloatX3`, UV0 `UV0`: `FloatX2`, Color `Color`: `Color`, Tangent `Tangent`: `FloatX4`, UV1 `UV1`: `FloatX2`, Binormal `Binormal`: `FloatX3`, Scale `Scale`: `FloatX3`, Bone Indices `BoneIndices`: `FloatX4`, Bone Weights `BoneWeights`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage

<span id="node-pointsetreadattribute"></span>
#### Read Point Attribute

`PointSetReadAttribute` — Reads one of your own attributes of a Point Set at a Location, by name. Declare the attribute on a Point Attributes card (its Render Output's Point attributes, for example Size:Float), then type the same name here and pick its type. On a triangle the value is blended from the corners. A Point Set whose card does not declare the attribute reads 0. Of a shared name's attributes, Velocity, Rotation and Radius are converted from the game's axes and units, any other name arrives as sent; its Normal is on Read Point Attributes. Without a Location it reads the vertex itself, for a value that goes to a pin of a Procedural Model: so each letter of a word can turn about its own middle.

- **Inputs:** Location `location`: `Location`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage
- **Settings and defaults:**
  - Attribute `attribute` (`string`): `""`
  - Type `type` (`string`): `"Float"`

<span id="node-pointsetsample"></span>
#### Point Set Sample

`PointSetSample` — Picks a place in a Point Set for each particle and outputs it as a Location. Surface picks a triangle by its area and a uniform point on it (on a curve, a segment by its length); Vertex picks a vertex. Index (0 or more) picks that triangle or vertex instead of a random one. The same Random stream gives a particle the same place in Spawn and Update. On a curve Point Set, Curve (at u) places the particle at the global u given by Index (0 start, 1 end, by length); Curve sweep moves along the curve over Sweep seconds of effect time; Curve uniform is for bursts: it spreads the particles spawned in one step evenly along it. With a rate only a few are born in each step, always at the same places; take Surface or Curve sweep there. When the Point Set holds several curves (a Text as Curves), Curve number chooses one; numbers past the last begin again. Connect the Location to Read Point Attributes, or store it with Particle Stage Output ▸ Location to read it again later. Index mode (when an Index is given): Wrap starts again from the first element after the last; Clamp stays on the last; Fit spreads the index over this set as Fit to's elements spread over theirs (index × count of this set ÷ count of Fit to), so particle i of a shape with 500 points finds its partner on a shape with 2000. Use it to morph: spawn on set A with Index = Particle ID, and write the Target from set B with the same Index and Fit to = A.

- **Inputs:** Index `index`: `Float`, Point Set `pointSet`: `PointSet`, Curve number `curve`: `Float`
- **Outputs:** Location `location`: `Location`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`
  - Pick `domain` (`string`): `"surface"`
  - Index `index` (`float`): `-1`
  - Index mode `indexMode` (`string`): `"wrap"`
  - Fit to `fitTo` (`string`): `""`
  - Random stream `stream` (`int`): `0`
  - Sweep seconds `duration` (`float`): `1`
  - Curve number `curve` (`float`): `0`

### CPU Particles {#family-group-cpu-particles}

<span id="node-cpuparticle"></span>
#### Particle

`CpuParticle` — Simulates a bounded CPU particle pool. Open Spawn and Update child graphs; ordinary CPU values and Signals run separately for each particle. Requires the matching updated SDK. When life ends: Stay until the effect ends keeps the particles. Age stops here; use Time for a movement that never ends.

- **Inputs:** Emitter Matrix `emitterMatrix`: `Matrix`, Draw Matrix `drawMatrix`: `Matrix`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group
- **Settings and defaults:**
  - Runs on `runsOn` (`ParticleRunsOn`): CPU (0) — Options: CPU / GPU
  - Source name `sourceName` (`string`): `""`
  - Write to World Field `fieldWrite` (`bool`): `false`
  - Field readback cell (tagged fluids) `fieldCell` (`float`): `0.5`
  - Particle capacity `capacity` (`int`): `1024`
  - Seed `seed` (`float`): `1`
  - Random from `seedFrom` (`SystemSeedSource`): Effect (0) — Options: Effect / Always the same (its Seed) / Truly Random
  - Spread births `spreadBirths` (`bool`): `true`
  - When life ends `whenLifeEnds` (`ParticleLifeEnd`): Disappear (0) — Options: Disappear / Stay until the effect ends
  - Age stops at (× Lifetime) `ageStopsAt` (`float`): `1`
  - Signal queue size `queueCapacity` (`int`): `4096`

<span id="node-cpuparticleage"></span>
#### Particle Age

`CpuParticleAge` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Age `value`: `Float`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticlearrive"></span>
#### Arrive

`CpuParticleArrive` — Moves the particle from Start to Target so it arrives exactly at Arrival Time, shaped by Easing. Time is the particle's Age in seconds, or its normalized age (Age / Life) when Time is Normalized Age; connect Time to drive it yourself. Unconnected Start is the particle's Home and unconnected Target its Target. Write Position to Particle Stage Output: while it is written, Arrive overrides forces. Progress (0 to 1, eased) is for blending other values. Color blends from Start Color to Target Color by Progress (clamped to 0 to 1, so overshooting easings keep the colours in range); unconnected, they are the particle's Source Color (its colour at birth, recorded automatically) and its Target Color.

- **Inputs:** Start `start`: `FloatX3`, Target `target`: `FloatX3`, Arrival Time `arrivalTime`: `Float`, Time `time`: `Float`, Start Color `startColor`: `Color`, Target Color `targetColor`: `Color`
- **Outputs:** Position `position`: `FloatX3`, Progress `progress`: `Float`, Color `color`: `Color`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Arrival Time `arrivalTime` (`float`): `1`
  - Easing `ease` (`EasingType`): Linear (0) — Options: Linear / InSine / OutSine / InOutSine / InQuad / OutQuad / InOutQuad / InCubic / OutCubic / InOutCubic / InQuart / OutQuart / InOutQuart / InQuint / OutQuint / InOutQuint / InExpo / OutExpo / InOutExpo / InCirc / OutCirc / InOutCirc / InBack / OutBack / InOutBack / InElastic / OutElastic / InOutElastic / InBounce / OutBounce / InOutBounce / Speeds
  - Time `timeMode` (`ArriveTimeMode`): Age (seconds) (0) — Options: Age (seconds) / Normalized Age

<span id="node-cpuparticleattributesinput"></span>
#### Particle Stage Input

`CpuParticleAttributesInput` — Reads the current particle's attributes at the start of a CPU Spawn/Update stage.

- **Inputs:** None
- **Outputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`, Step Delta `stepDelta`: `Float`, ID `id`: `Float`, Seed `seed`: `Float`, Rotation `rotation`: `Float`, Orientation `orientation`: `FloatX4`, Location `location`: `Location`, Target `target`: `FloatX3`, Target Color `targetColor`: `Color`, Home `home`: `FloatX3`, Source Color `sourceColor`: `Color`, InvMass `invMass`: `Float`, RestScale `restScale`: `Float`, Tension `tension`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Also found by:** `Particle Position`, `Particle Velocity`, `Particle Color`, `Particle Size`, `Particle Life`, `Particle Age`, `Particle ID`, `Particle Seed`, `Particle Step Delta`, `パーティクルの色`, `パーティクルのサイズ`, `パーティクルの寿命`, `パーティクルの経過時間`, `パーティクル ID`, `パーティクルのシード`, `パーティクルのステップ時間差`

<span id="node-cpuparticleattributesoutput"></span>
#### Particle Stage Output

`CpuParticleAttributesOutput` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`, Rotation `rotation`: `Float`, Orientation `orientation`: `FloatX4`, Location `location`: `Location`, Target `target`: `FloatX3`, Target Color `targetColor`: `Color`, Home `home`: `FloatX3`, Source Color `sourceColor`: `Color`, InvMass `invMass`: `Float`, RestScale `restScale`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Also found by:** `Set Particle Position`, `Set Particle Velocity`, `Set Particle Color`, `Set Particle Size`, `Set Particle Life`, `Set Particle Age`, `パーティクルの位置を設定`, `パーティクルの速度を設定`, `パーティクルの色を設定`, `パーティクルのサイズを設定`, `パーティクルの寿命を設定`, `パーティクルの経過時間を設定`

<span id="node-cpuparticlecolor"></span>
#### Particle Color

`CpuParticleColor` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Color `value`: `Color`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticleconstraintshape"></span>
#### Constraint Shape

`CpuParticleConstraintShape` — One shape that holds the particles of this system's Constraint Solver: a Plane, a Sphere or a Box. Put it above the Constraint Solver in the particle's Constraint and connect the cards downwards. Add a card for each shape, at most 8. The shapes work inside every iteration of the solver, after the links and from the top card down, so a link cannot pull a particle through them; where two disagree, the last one wins. Plane: particles stay on the side the Normal points to, Offset metres along it. Sphere and Box: particles stay out of it, or in it with Inside. A Box lies along the axes. Values are in the particles' space, in metres. Matrix (optional) places the shape: its position and rotation move and turn it, its scale changes its size (a Sphere takes the largest one). A shape that its Matrix moves pushes with its own speed, and with Collide friction it carries along what lies on it. Feed it from Owner Matrix, Transform, Compose Matrix or Matrix Multiply in this graph; Owner Matrix makes the shape follow the owner of the effect. Only CPU particles can do this: on a GPU particle a wired Matrix is an error. Pinned particles and particles without a link are not held. Collide radius and Collide friction on the Constraint Solver count for all its shapes. To bounce loose particles, use the Collide nodes instead. Example: a Sphere below a rope, and the rope lies over the ball.

- **Inputs:** Shapes `shapes`: `Constraint`, Matrix `matrix`: `Matrix3x4`
- **Outputs:** Implicit definition port: `Constraint`
- **Usable in:** particle's Constraint
- **Settings and defaults:**
  - Shape `shape` (`string`): `"plane"`
  - Normal `normal` (`vector3`): `[0, 1, 0]`
  - Offset (m) `offset` (`float`): `0`
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Radius (m) `radius` (`float`): `0.5`
  - Half size (m) `halfSize` (`vector3`): `[0.5, 0.5, 0.5]`
  - Inside `inside` (`bool`): `false`

<span id="node-cpuparticleconstraintsolver"></span>
#### Constraint Solver

`CpuParticleConstraintSolver` — Holds particles together as ropes, chains, rubber bands and cloth. It is the last card of a Constraint in the particle's Connect, the stage after Update; when every particle has run Update, it pulls linked particles back to the distance at which the topology joined them. It does not make links itself: Stretch links picks a ◆ of a Topology card above this Constraint (for example Source → Chain → Topology Output), and every pair of particles that topology joins is a link. Bend links (optional) picks a second topology whose links are softer (Bend Compliance), for example Custom Topology with Link To = Index + 2, so the shape resists folding. Tether links (optional) picks a topology whose particles only may not go apart: each pair stays within Tether Length times the distance at which it was joined, and comes as near as it likes. Join every particle with the pinned one that it hangs from (Custom Topology with Link To = 0 for one rope), and a long rope or a cloth does not get longer although it has few Iterations. A pinned particle can hold any number of tethers; they never break and give no Tension. The topology joins the particles in the same step, so a newborn particle is linked from its birth. InvMass (Particle Stage Output, advanced; on a GPU particle the attribute of that name) scales how much a particle moves: 0 (or a negative or non-finite value) pins it, so it only follows its own Update. RestScale (the same card, advanced, default 1) scales the rest length of the particle's links, the mean of both ends: below 1 tightens them, and a negative value counts as 0. Only particles with a live link are corrected and damped; the others keep their Update motion. Compliance sets the stiffness (0 is rigid, larger values stretch); Iterations and Substeps make the links reach it and cost more. Damping slows the motion each step. Break Stretch above 1 breaks a link when it stretches past that ratio; it stays broken while both particles live. Constraint Shape cards above it (Plane, Sphere or Box, at most 8) hold linked particles inside the same iterations, so a link cannot pull them through; Collide radius keeps them that far from every shape, and Collide friction (0 to 1) slows their sliding on one. Tension (Particle Stage Input, advanced) reads how far each particle's most stretched link is from its rest length (0.1 = 10%). A particle can have several Constraints; they run from top to bottom and the lower one wins. A lower Constraint without a floor can push a particle through the floor of an upper one: give both the same Constraint Shape. InvMass and RestScale are written in Spawn or Update.

- **Inputs:** Shapes `shapes`: `Constraint`
- **Outputs:** Implicit definition port: `ConstraintSolver`
- **Usable in:** particle's Constraint
- **Settings and defaults:**
  - Stretch links `stretchTopology` (`string`): `""`
  - Bend links `bendTopology` (`string`): `""`
  - Tether links `tetherTopology` (`string`): `""`
  - Iterations `iterations` (`int`): `8`
  - Substeps `substeps` (`int`): `1`
  - Compliance `compliance` (`float`): `0`
  - Bend Compliance `bendCompliance` (`float`): `0.001`
  - Damping `damping` (`float`): `0.01`
  - Tether Length `tetherLength` (`float`): `1`
  - Break Stretch `breakStretch` (`float`): `0`
  - Collide radius `collideRadius` (`float`): `0`
  - Collide friction `collideFriction` (`float`): `0`

<span id="node-cpuparticlecustomread"></span>
#### Particle Custom Attribute

`CpuParticleCustomRead` — Reads the current particle's attributes at the start of a CPU Spawn/Update stage.

- **Inputs:** Slot `slot`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Slot `slot` (`int`): `0`

<span id="node-cpuparticlecustomwrite"></span>
#### Set Particle Custom Attribute

`CpuParticleCustomWrite` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Slot `slot`: `Float`, Value `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Slot `slot` (`int`): `0`
  - Value `value` (`float`): `0`

<span id="node-cpuparticledeltaposition"></span>
#### Emitter Delta Position

`CpuParticleDeltaPosition` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Delta Position `value`: `FloatX3`
- **Usable in:** CPU stage

<span id="node-cpuparticleemitevent"></span>
#### Emit Event

`CpuParticleEmitEvent` — On Signal arrival, the current particle becomes an event point (as it is now) and the Signal continues through Then. An Event Points set with Emit Event reads these points in the next frame. Event name tells the events of one system apart: an Event Points set reads the events of one name, or of any. A particle that fires several Emit Events in one step makes one point, which has all their names. Example: in Update, Compare Position.y < 0 → Emit Event → Set Life 0 makes a rain drop splash where it hits the ground. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Emit `signal`: `Signal`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Event name `eventName` (`string`): `""`

<span id="node-cpuparticleemitterinput"></span>
#### Emitter Input

`CpuParticleEmitterInput` — Reads emitter-level attributes in a CPU Spawn/Update stage. Delta Matrix is the emitter's transform change since the preceding simulation step; connect it directly to a Matrix input.

- **Inputs:** None
- **Outputs:** Emitter Matrix `matrix`: `Matrix`, Delta Matrix `deltaMatrix`: `Matrix`, Effect Time `time`: `Float`, Seed `seed`: `Float`, Rate `rate`: `Float`, Capacity `capacity`: `Float`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticleid"></span>
#### Particle ID

`CpuParticleId` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** ID (UInt32 sample index) `value`: `Float`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticleinputbool"></span>
#### Particle Input Bool

`CpuParticleInputBool` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Bool`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Default `value` (`bool`): `false`

<span id="node-cpuparticleinputfloat"></span>
#### Particle Input Scalar

`CpuParticleInputFloat` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Default `value` (`float`): `0`

<span id="node-cpuparticleinputmaterial"></span>
#### Particle Input Material

`CpuParticleInputMaterial` — A renderer card's material input. Each one feeds one card's Material port and shows on its container (CPU Particle, GPU Particle or Direct Draw) as the pin "card name: Material". Wire an Engine Material or a Procedural Material to that pin; textures reach a renderer only through its material. Added and removed with its card.

- **Inputs:** None
- **Outputs:** Material `value`: `Material`
- **Usable in:** particle level

<span id="node-cpuparticleinputmodel"></span>
#### Particle Input Model

`CpuParticleInputModel` — A model renderer card's model input. It feeds the card's Model port and shows on its container (CPU Particle, GPU Particle or Direct Draw) as the pin "card name: Model". Wire an Engine Model or a Procedural Model to that pin. Added and removed with its card.

- **Inputs:** None
- **Outputs:** Model `value`: `Model`
- **Usable in:** particle level

<span id="node-cpuparticleinputsignal"></span>
#### Particle Input Signal

`CpuParticleInputSignal` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Signal`
- **Usable in:** CPU stage

<span id="node-cpuparticleinputvector3"></span>
#### Particle Input Vector3

`CpuParticleInputVector3` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleinputvector4"></span>
#### Particle Input Vector4

`CpuParticleInputVector4` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-cpuparticleintegratemotion"></span>
#### Integrate Motion

`CpuParticleIntegrateMotion` — Pure data-flow motion integration: computes Velocity + Acceleration * Delta and Position + NewVelocity * Delta, then outputs Position and Velocity for Particle Stage Output.

- **Inputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Acceleration `acceleration`: `FloatX3`, Delta `delta`: `Float`
- **Outputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Velocity `velocity` (`vector3`): `[0, 0, 0]`
  - Acceleration `acceleration` (`vector3`): `[0, 0, 0]`
  - Delta `delta` (`float`): `0`

<span id="node-cpuparticlelife"></span>
#### Particle Life

`CpuParticleLife` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Life `value`: `Float`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticlemove"></span>
#### Move Particle

`CpuParticleMove` — On Signal arrival, applies velocity += acceleration * stepDelta, then position += velocity * stepDelta. Connect the CPU Stage Event in Update.

- **Inputs:** Update `signal`: `Signal`, Acceleration `acceleration`: `FloatX3`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Acceleration `acceleration` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleneighbors"></span>
#### Nearby Particles

`CpuParticleNeighbors` — Finds other live particles of this CPU Particle within Radius of this particle's current position (strictly closer than Radius, excluding itself), using the step-start snapshot. Count, Found, Nearest ID (0 if none; usable with Read Particle By ID), Nearest Distance (Radius if none) and Center (average neighbor position; this particle's position if none). Search Limit (1-65536) bounds the cells and particles examined per particle; when it is reached, Complete is false and results cover only the examined particles. Costs nothing unless placed in a stage.

- **Inputs:** Radius `radius`: `Float`
- **Outputs:** Count `count`: `Float`, Found `found`: `Bool`, Nearest ID `nearestId`: `Float`, Nearest Distance `nearestDistance`: `Float`, Center `center`: `FloatX3`, Complete `complete`: `Bool`
- **Usable in:** CPU stage
- **Settings and defaults:**
  - Radius `radius` (`float`): `1`
  - Search Limit `searchLimit` (`int`): `256`

<span id="node-cpuparticleoutputbool"></span>
#### Particle Output Bool

`CpuParticleOutputBool` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `Bool`
- **Outputs:** Implicit definition port: `Bool`
- **Usable in:** CPU stage
- **Settings and defaults:**
  - Default `value` (`bool`): `false`

<span id="node-cpuparticleoutputfloat"></span>
#### Particle Output Scalar

`CpuParticleOutputFloat` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** CPU stage
- **Settings and defaults:**
  - Default `value` (`float`): `0`

<span id="node-cpuparticleoutputsignal"></span>
#### Particle Output Signal

`CpuParticleOutputSignal` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Implicit definition port: `Signal`
- **Usable in:** CPU stage

<span id="node-cpuparticleoutputvector3"></span>
#### Particle Output Vector3

`CpuParticleOutputVector3` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Usable in:** CPU stage
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleoutputvector4"></span>
#### Particle Output Vector4

`CpuParticleOutputVector4` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; each output Signal reaches the graph around the CPU Particle in the next step, with the output Properties of its own particle. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Usable in:** CPU stage
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-cpuparticleposition"></span>
#### Particle Position

`CpuParticlePosition` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Position `value`: `FloatX3`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticlereadattribute"></span>
#### Particle Custom Attribute

`CpuParticleReadAttribute` — Reads a custom attribute of this CPU particle by its name. It is 0 until something writes it. Renderers and other stages can read the same attribute.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Also found by:** `read attribute`, `get attribute`, `custom data`, `カスタム属性`, `属性を読む`
- **Settings and defaults:**
  - Attribute `attribute` (`string`): `""`

<span id="node-cpuparticlereadbyid"></span>
#### Read Particle By ID

`CpuParticleReadById` — Reads another active particle's attributes by its ID (from the step-start snapshot). Useful for following ID - 1 or targeting particle ID 1.

- **Inputs:** ID `id`: `Float`
- **Outputs:** Found `found`: `Bool`, Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - ID `id` (`float`): `1`

<span id="node-cpuparticleseed"></span>
#### Particle Seed

`CpuParticleSeed` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Seed `value`: `Float`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticlesetage"></span>
#### Set Particle Age

`CpuParticleSetAge` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Age `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Age `value` (`float`): `0`

<span id="node-cpuparticlesetattribute"></span>
#### Set Particle Custom Attribute

`CpuParticleSetAttribute` — Writes a custom attribute of this CPU particle when the signal comes. Use it to write only sometimes; Particle Stage Output writes in every step.

- **Inputs:** Set `signal`: `Signal`, Value `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Also found by:** `set attribute`, `write attribute`, `custom data`, `カスタム属性`, `属性に書く`
- **Settings and defaults:**
  - Attribute `attribute` (`string`): `""`
  - Value `value` (`float`): `0`

<span id="node-cpuparticlesetcolor"></span>
#### Set Particle Color

`CpuParticleSetColor` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Color `value`: `Color`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Color `value` (`color`): `[1, 1, 1, 1]`

<span id="node-cpuparticlesetlife"></span>
#### Set Particle Life

`CpuParticleSetLife` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Life `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Life `value` (`float`): `2`

<span id="node-cpuparticlesetmaterial"></span>
#### Set Material Param

`CpuParticleSetMaterial` — Writes a value for each particle to the material parameter of this name. Type is the type of the value: a number, Vector2, Vector3 or Vector4, as in the ParticleParam node of the material. Another type removes the wire of the Value pin.

- **Inputs:** Set `signal`: `Signal`, Value `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Parameter name `parameterName` (`string`): `"Parameter"`
  - Type `type` (`string`): `"Float"`
  - Value `value` (`float`): `0`

<span id="node-cpuparticlesetposition"></span>
#### Set Particle Position

`CpuParticleSetPosition` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Position `value`: `FloatX3`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Position `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticlesetsize"></span>
#### Set Particle Size

`CpuParticleSetSize` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Size `value`: `FloatX2`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Size `value` (`vector2`): `[1, 1]`

<span id="node-cpuparticlesetvelocity"></span>
#### Set Particle Velocity

`CpuParticleSetVelocity` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Velocity `value`: `FloatX3`
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Velocity `value` (`vector3`): `[0, 1, 0]`

<span id="node-cpuparticlesize"></span>
#### Particle Size

`CpuParticleSize` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Size `value`: `FloatX2`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticlespawn"></span>
#### Spawn

`CpuParticleSpawn` — Edit this CPU particle stage as an ordinary graph. Spawn runs once at birth; Update runs once per simulation step. Attribute readers sample the stage input state; chain Signal setters to change attributes.

- **Inputs:** None
- **Outputs:** None
- **Usable in:** particle level

<span id="node-cpuparticlespawnindex"></span>
#### Spawn Index

`CpuParticleSpawnIndex` — In Spawn: the particle's place among the particles spawned in this step (0, 1, 2 …); -1 for a particle spawned earlier. Example: Floor(Spawn Index ÷ 40) is the Event Points vertex each group of 40 sparks starts from.

- **Inputs:** None
- **Outputs:** Index `value`: `Float`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticlespring"></span>
#### Spring

`CpuParticleSpring` — Pulls the particle toward a goal like a damped spring. Connect Target, or leave it unconnected to pull toward the particle's own Target or Home (Goal). Stiffness sets how hard it pulls; Damping Ratio 1 arrives without overshooting, below 1 wobbles, above 1 creeps in. Add Acceleration to the particle's other forces (World Field, Local Field), or write Velocity directly. Position, Velocity and Delta default to the particle's own.

- **Inputs:** Target `target`: `FloatX3`, Stiffness `stiffness`: `Float`, Damping Ratio `dampingRatio`: `Float`, Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Delta `delta`: `Float`
- **Outputs:** Acceleration `acceleration`: `FloatX3`, Velocity `velocity`: `FloatX3`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Goal `goal` (`ParticleGoalSource`): Home (1) — Options: Target / Home
  - Stiffness `stiffness` (`float`): `20`
  - Damping Ratio `dampingRatio` (`float`): `1`

<span id="node-cpuparticlestageevent"></span>
#### CPU Stage Event

`CpuParticleStageEvent` — Edit this CPU particle stage as an ordinary graph. Spawn runs once at birth; Update runs once per simulation step. Attribute readers sample the stage input state; chain Signal setters to change attributes.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticlestepdelta"></span>
#### Particle Step Delta

`CpuParticleStepDelta` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Step delta `value`: `Float`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticleupdate"></span>
#### Update

`CpuParticleUpdate` — Edit this CPU particle stage as an ordinary graph. Spawn runs once at birth; Update runs once per simulation step. Attribute readers sample the stage input state; chain Signal setters to change attributes.

- **Inputs:** None
- **Outputs:** None
- **Usable in:** particle level

<span id="node-cpuparticlevelocity"></span>
#### Particle Velocity

`CpuParticleVelocity` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Velocity `value`: `FloatX3`
- **Usable in:** CPU stage, GPU stage

<span id="node-cpuparticleworldfield"></span>
#### World Field

`CpuParticleWorldField` — Reads a Field from this effect's World Field graph by its name. Fields see every Libera effect in the world as it was at the start of the frame. Influence is 1 at the nearest source and 0 at Radius; Direction points to the nearest source; Force is the combined push of collected Fields. With a ribbon-shaped Field, Along is 0 to 1 along the ribbons and Tangent is their direction. With a Field that remembers, Captured is 1 when the nearest particle is captured, Time Since Captured is the seconds since then and Capture Order its place in the order (0 first). With external shapes, Distance is signed, Direction is the surface normal and Velocity the nearest shape's velocity. An effect played on its own (such as the preview) sees only itself, so turn off Exclude this effect to read its own particles. Position is the place that it reads; without a wire that is the particle's own. While Enabled is off, it does not search the Field: the outputs are as with nothing near, and Distance is the Radius. Several outputs of one node cost one search. Example: add Force to Velocity to pull particles toward another effect. Color (advanced) is the colour the nearest collected point carries: a particle's colour, or the Color of a Point Set's point (8 bits a channel). Channels (advanced) are the four values of the nearest external shape (Libera Field Source Channels), for example a charge the game sets.

- **Inputs:** Position `position`: `FloatX3`, Enabled `enabled`: `Bool`
- **Outputs:** Influence `influence`: `Float`, Inside `inside`: `Float`, Distance `distance`: `Float`, Direction `direction`: `FloatX3`, Force `force`: `FloatX3`, Count `count`: `Float`, Nearest Point `nearest`: `FloatX3`, Along `along`: `Float`, Tangent `tangent`: `FloatX3`, Captured `captured`: `Float`, Time Since Captured `sinceCaptured`: `Float`, Capture Order `captureOrder`: `Float`, Velocity `velocity`: `FloatX3`, Density `density`: `Float`, Temperature `temperature`: `Float`, Color `color`: `Color`, Channels `channels`: `FloatX4`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Field `field` (`string`): `""`
  - Enabled `enabled` (`bool`): `true`

<span id="node-cpuparticleworldfieldcolor"></span>
#### World Field (Color)

`CpuParticleWorldFieldColor` — Reads a Field from this effect's World Field graph by its name. Fields see every Libera effect in the world as it was at the start of the frame. Influence is 1 at the nearest source and 0 at Radius; Direction points to the nearest source; Force is the combined push of collected Fields. With a ribbon-shaped Field, Along is 0 to 1 along the ribbons and Tangent is their direction. With a Field that remembers, Captured is 1 when the nearest particle is captured, Time Since Captured is the seconds since then and Capture Order its place in the order (0 first). With external shapes, Distance is signed, Direction is the surface normal and Velocity the nearest shape's velocity. An effect played on its own (such as the preview) sees only itself, so turn off Exclude this effect to read its own particles. Position is the place that it reads; without a wire that is the particle's own. While Enabled is off, it does not search the Field: the outputs are as with nothing near, and Distance is the Radius. Several outputs of one node cost one search. Example: add Force to Velocity to pull particles toward another effect. Color (advanced) is the colour the nearest collected point carries: a particle's colour, or the Color of a Point Set's point (8 bits a channel). Channels (advanced) are the four values of the nearest external shape (Libera Field Source Channels), for example a charge the game sets.

- **Inputs:** Result `kind`: `Float`, Field `field`: `Float`
- **Outputs:** Value `value`: `Color`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Result `kind` (`int`): `0`
  - Field `field` (`int`): `0`

<span id="node-cpuparticleworldfieldscalar"></span>
#### World Field (Scalar)

`CpuParticleWorldFieldScalar` — Reads a Field from this effect's World Field graph by its name. Fields see every Libera effect in the world as it was at the start of the frame. Influence is 1 at the nearest source and 0 at Radius; Direction points to the nearest source; Force is the combined push of collected Fields. With a ribbon-shaped Field, Along is 0 to 1 along the ribbons and Tangent is their direction. With a Field that remembers, Captured is 1 when the nearest particle is captured, Time Since Captured is the seconds since then and Capture Order its place in the order (0 first). With external shapes, Distance is signed, Direction is the surface normal and Velocity the nearest shape's velocity. An effect played on its own (such as the preview) sees only itself, so turn off Exclude this effect to read its own particles. Position is the place that it reads; without a wire that is the particle's own. While Enabled is off, it does not search the Field: the outputs are as with nothing near, and Distance is the Radius. Several outputs of one node cost one search. Example: add Force to Velocity to pull particles toward another effect. Color (advanced) is the colour the nearest collected point carries: a particle's colour, or the Color of a Point Set's point (8 bits a channel). Channels (advanced) are the four values of the nearest external shape (Libera Field Source Channels), for example a charge the game sets.

- **Inputs:** Result `kind`: `Float`, Field `field`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Result `kind` (`int`): `0`
  - Field `field` (`int`): `0`

<span id="node-cpuparticleworldfieldvec3"></span>
#### World Field (Vector3)

`CpuParticleWorldFieldVec3` — Reads a Field from this effect's World Field graph by its name. Fields see every Libera effect in the world as it was at the start of the frame. Influence is 1 at the nearest source and 0 at Radius; Direction points to the nearest source; Force is the combined push of collected Fields. With a ribbon-shaped Field, Along is 0 to 1 along the ribbons and Tangent is their direction. With a Field that remembers, Captured is 1 when the nearest particle is captured, Time Since Captured is the seconds since then and Capture Order its place in the order (0 first). With external shapes, Distance is signed, Direction is the surface normal and Velocity the nearest shape's velocity. An effect played on its own (such as the preview) sees only itself, so turn off Exclude this effect to read its own particles. Position is the place that it reads; without a wire that is the particle's own. While Enabled is off, it does not search the Field: the outputs are as with nothing near, and Distance is the Radius. Several outputs of one node cost one search. Example: add Force to Velocity to pull particles toward another effect. Color (advanced) is the colour the nearest collected point carries: a particle's colour, or the Color of a Point Set's point (8 bits a channel). Channels (advanced) are the four values of the nearest external shape (Libera Field Source Channels), for example a charge the game sets.

- **Inputs:** Result `kind`: `Float`, Field `field`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, CPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Result `kind` (`int`): `0`
  - Field `field` (`int`): `0`

### GPU {#family-2}

<span id="node-flowmapfield"></span>
#### Flow Map Field

`FlowMapField` — A fixed flow from a texture, as a Field: read it by name, let it push a fluid or carry another Field; see Local Field.

- **Inputs:** None
- **Outputs:** Field `field`: `Field`
- **Usable in:** Local Field
- **Needs from the engine:** Fluids ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Texture `assetPath` (`string`): `""`
  - U axis (0 X, 1 Y, 2 Z) `axisU` (`int`): `0`
  - V axis (0 X, 1 Y, 2 Z) `axisV` (`int`): `2`
  - World minimum (U, V) `worldMinimum` (`vector2`): `[-1, -1]`
  - World maximum (U, V) `worldMaximum` (`vector2`): `[1, 1]`
  - Scale (m/s) (at full) `scale` (`float`): `1`
  - Cells of a side (8 to 256) `cells` (`int`): `128`
  - Bake from World Field `bakeField` (`string`): `""`
  - Bake at time (s) `bakeTime` (`float`): `0`
  - Bake plane height `bakeHeight` (`float`): `0`
  - Bake resolution `bakeResolution` (`int`): `256`

<span id="node-fluid2d"></span>
#### Fluid 2D

`Fluid2D` — Simulate smoke, water or fire on a 2D grid. Double-click to open its Fluid Flow; see Fluid2D.

- **Inputs:** Draw Matrix `drawMatrix`: `Matrix`, Pushed by `pushedBy`: `Field`, Strength of the Field `fieldStrength`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** Local Field
- **Needs from the engine:** Fluids ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Pushed by `pushedBy` (`string`): `""`
  - Write to World Field `fieldWrite` (`bool`): `false`
  - Strength of the Field `fieldStrength` (`float`): `1`
  - Fluid workspace `gpuState` (`gpuState`): `{}`

<span id="node-fluid3d"></span>
#### Fluid 3D

`Fluid3D` — Simulate a smoke, fire or water volume on a 3D grid; see Fluid 3D.

- **Inputs:** Draw Matrix `drawMatrix`: `Matrix`, Pushed by `pushedBy`: `Field`, Filled by `filledBy`: `Field`, Strength of the Field `fieldStrength`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** Local Field
- **Needs from the engine:** Fluids ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Pushed by `pushedBy` (`string`): `""`
  - Filled by `filledBy` (`string`): `""`
  - Write to World Field `fieldWrite` (`bool`): `false`
  - Strength of the Field `fieldStrength` (`float`): `1`
  - Field readback cell (tagged fluids) `fieldCell` (`float`): `0.5`
  - Fluid workspace `gpuState` (`gpuState`): `{}`

<span id="node-gpuparticle"></span>
#### GPU Particle

`GpuParticle` — Runs its particles on the GPU. Open it for its Spawn and Update kernels and its renderers. When life ends: Stay until the effect ends keeps the particles. Age stops here; use Time for a movement that never ends.

- **Inputs:** Emitter Position (default) `emitterPosition`: `FloatX3`, Emitter Matrix `emitterMatrix`: `Matrix`, Draw Matrix `drawMatrix`: `Matrix`, Discontinuity: Happened `discontinuityHappened`: `Float`, Discontinuity: Kind `discontinuityKind`: `Float`, Discontinuity: Distance `discontinuityDistance`: `Float`, Discontinuity: Offset `discontinuityOffset`: `FloatX3`, Discontinuity: Delta Matrix `discontinuityDelta`: `Matrix`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group
- **Needs from the engine:** GPU particles ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Random from `seedFrom` (`SystemSeedSource`): Effect (0) — Options: Effect / Always the same (its Seed) / Truly Random
  - Spread births `spreadBirths` (`bool`): `true`
  - When life ends `whenLifeEnds` (`ParticleLifeEnd`): Disappear (0) — Options: Disappear / Stay until the effect ends
  - Age stops at (× Lifetime) `ageStopsAt` (`float`): `1`
  - Source name `sourceName` (`string`): `""`
  - Write to World Field `fieldWrite` (`bool`): `false`
  - Field readback cell (tagged fluids) `fieldCell` (`float`): `0.5`
  - GPU workspace `gpuState` (`gpuState`): `{}`


<span id="category-tools"></span>
## Authoring and preview

### Utilities {#family-17}

<span id="node-comment"></span>
#### Comment

`Comment` — Annotate the graph without contributing to runtime execution.

- **Inputs:** None
- **Outputs:** None
- **Usable in:** every graph
- **Settings and defaults:**
  - Text `text` (`string`): `""`
  - Comment format `format` (`CommentFormat`): Plain text (0) — Options: Plain text / Markdown / HTML
  - Width `width` (`float`): `360`
  - Height `height` (`float`): `200`
  - Font (empty = default) `fontFamily` (`string`): `""`
  - Font size (0 = default) `fontSize` (`float`): `0`
  - Image `image` (`commentImage`): `""`

### Debug (Preview Only) {#family-1}

<span id="node-debugmodel"></span>
#### Debug Model [PREVIEW ONLY]

`DebugModel` — World-space Matrix observers only (unconnected Matrix = identity). Distribution export always strips debug draws, text and debug-only assets. Disabled nodes remain visible in the graph.

- **Inputs:** World Matrix `matrix`: `Matrix`, Visible (0/1) `visible`: `Float`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Enabled (live transfer only) `enabled` (`bool`): `true`
  - Model asset `assetPath` (`string`): `""`
  - World size `size` (`float`): `1`
  - Visible (0/1) `visible` (`float`): `1`

<span id="node-debugtext"></span>
#### Debug Text [PREVIEW ONLY]

`DebugText` — World-space Matrix observers only (unconnected Matrix = identity). Distribution export always strips debug draws, text and debug-only assets. Disabled nodes remain visible in the graph.

- **Inputs:** World Matrix `matrix`: `Matrix`, Visible (0/1) `visible`: `Float`
- **Outputs:** None
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Settings and defaults:**
  - Enabled (live transfer only) `enabled` (`bool`): `true`
  - Text `text` (`string`): `"Debug"`
  - World size `size` (`float`): `1`
  - Visible (0/1) `visible` (`float`): `1`


<span id="category-other"></span>
## Other definitions

### Collision {#family-group-collision}

<span id="node-collidebox"></span>
#### Collide Box

`CollideBox` — Bounces a particle off an axis-aligned box (Center, Half Size, in the particle's space) without a Field, or keeps it inside the box when Inside is 1. A particle whose centre got inside a solid box leaves through the nearest face. Radius, Bounce, Friction and the outputs are as on Collide Plane. The same as the GPU Collide Shape.

- **Inputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Radius (m) `radius`: `Float`, Bounce (0-1) `bounce`: `Float`, Friction (0-1) `friction`: `Float`, Center `center`: `FloatX3`, Half Size (m) `halfSize`: `FloatX3`, Inside (0 or 1) `inside`: `Float`
- **Outputs:** Position `value`: `FloatX3`, Velocity `velocity`: `FloatX3`, Hit `hit`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Velocity `velocity` (`vector3`): `[0, 0, 0]`
  - Radius (m) `radius` (`float`): `0.05`
  - Radius from Size `radiusFromSize` (`bool`): `false`
  - Size Factor `sizeFactor` (`float`): `1`
  - Bounce (0-1) `bounce` (`float`): `0.5`
  - Friction (0-1) `friction` (`float`): `0.1`
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Half Size (m) `halfSize` (`vector3`): `[0.5, 0.5, 0.5]`
  - Inside (0 or 1) `inside` (`float`): `0`

<span id="node-collidefield"></span>
#### Collide Field

`CollideField` — Bounces a particle off the surface of an SDF Field (shapes or a mesh, the whole surface, on screen or not) or of a Scene Depth Field (what the camera sees). Choose the Field, and wire the particle's Position after it moved and its Velocity. Radius, Bounce, Friction and the outputs are as on Collide Plane. It runs on the CPU and on the GPU.

- **Inputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Radius (m) `radius`: `Float`, Bounce (0-1) `bounce`: `Float`, Friction (0-1) `friction`: `Float`
- **Outputs:** Position `value`: `FloatX3`, Velocity `velocity`: `FloatX3`, Hit `hit`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Field `field` (`string`): `""`
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Velocity `velocity` (`vector3`): `[0, 0, 0]`
  - Radius (m) `radius` (`float`): `0.05`
  - Radius from Size `radiusFromSize` (`bool`): `false`
  - Size Factor `sizeFactor` (`float`): `1`
  - Bounce (0-1) `bounce` (`float`): `0.5`
  - Friction (0-1) `friction` (`float`): `0.1`

<span id="node-collideplane"></span>
#### Collide Plane

`CollidePlane` — Bounces a particle off an endless plane (a ground or a wall) without a Field. Wire the particle's Position after it moved and its Velocity; the plane is Point and Normal (the side Normal points to is free). Radius is the particle's radius in metres; with Radius from Size it is half the smaller side of the particle's Size × Size Factor instead, also while the size changes. Bounce is how much of the speed into the surface comes back (0 stops, 1 keeps it), Friction how much of the sliding speed is lost (0 to 1). Gives the Position pushed out of the plane, the Velocity after the bounce and Hit (1 when touching this step, else 0). Kill on hit: multiply Life by 1 - Hit. Count hits: add Hit to a custom attribute. Spawn from hits: Hit → Emit Event with Event Points. The same as the GPU Collide Shape.

- **Inputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Radius (m) `radius`: `Float`, Bounce (0-1) `bounce`: `Float`, Friction (0-1) `friction`: `Float`, Point `point`: `FloatX3`, Normal `normal`: `FloatX3`
- **Outputs:** Position `value`: `FloatX3`, Velocity `velocity`: `FloatX3`, Hit `hit`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Velocity `velocity` (`vector3`): `[0, 0, 0]`
  - Radius (m) `radius` (`float`): `0.05`
  - Radius from Size `radiusFromSize` (`bool`): `false`
  - Size Factor `sizeFactor` (`float`): `1`
  - Bounce (0-1) `bounce` (`float`): `0.5`
  - Friction (0-1) `friction` (`float`): `0.1`
  - Point `point` (`vector3`): `[0, 0, 0]`
  - Normal `normal` (`vector3`): `[0, 1, 0]`

<span id="node-collidescenedepth"></span>
#### Collide Scene Depth

`CollideSceneDepth` — Bounces a CPU particle off what the camera sees (the engine's scene depth), as the GPU Collide does with the Scene Depth field. Wire the particle's Position after it moved and its Velocity. Radius, Bounce, Friction and the outputs are as on Collide Plane; Thickness (m) is how far behind a surface still counts as touching it, so thin walls are not passed. Only what is on screen collides, and the engine hands the depth one frame late; outside the view, or in an engine that gives no depth, nothing is hit (Hit 0). The depth is shared by every effect of the engine world.

- **Inputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Radius (m) `radius`: `Float`, Bounce (0-1) `bounce`: `Float`, Friction (0-1) `friction`: `Float`, Thickness (m) `thickness`: `Float`
- **Outputs:** Position `value`: `FloatX3`, Velocity `velocity`: `FloatX3`, Hit `hit`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Needs from the engine:** Scene Depth collision ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Velocity `velocity` (`vector3`): `[0, 0, 0]`
  - Radius (m) `radius` (`float`): `0.05`
  - Radius from Size `radiusFromSize` (`bool`): `false`
  - Size Factor `sizeFactor` (`float`): `1`
  - Bounce (0-1) `bounce` (`float`): `0.5`
  - Friction (0-1) `friction` (`float`): `0.1`
  - Thickness (m) `thickness` (`float`): `0.5`

<span id="node-collidesphere"></span>
#### Collide Sphere

`CollideSphere` — Bounces a particle off a ball (Center, Sphere Radius) without a Field, or keeps it inside the ball when Inside is 1. Radius, Bounce, Friction and the outputs are as on Collide Plane. The same as the GPU Collide Shape.

- **Inputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Radius (m) `radius`: `Float`, Bounce (0-1) `bounce`: `Float`, Friction (0-1) `friction`: `Float`, Center `center`: `FloatX3`, Sphere Radius (m) `sphereRadius`: `Float`, Inside (0 or 1) `inside`: `Float`
- **Outputs:** Position `value`: `FloatX3`, Velocity `velocity`: `FloatX3`, Hit `hit`: `Float`
- **Usable in:** CPU stage, GPU stage
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Velocity `velocity` (`vector3`): `[0, 0, 0]`
  - Radius (m) `radius` (`float`): `0.05`
  - Radius from Size `radiusFromSize` (`bool`): `false`
  - Size Factor `sizeFactor` (`float`): `1`
  - Bounce (0-1) `bounce` (`float`): `0.5`
  - Friction (0-1) `friction` (`float`): `0.1`
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Sphere Radius (m) `sphereRadius` (`float`): `1.0`
  - Inside (0 or 1) `inside` (`float`): `0`

### Custom Topology {#family-group-custom-topology}

<span id="node-topologybirthoffset"></span>
#### Point By Birth Offset

`TopologyBirthOffset` — The index of the point born Offset places later (-1: the previous point), or -1 when there is none.

- **Inputs:** None
- **Outputs:** Point `point`: `Float`
- **Usable in:** Custom Topology
- **Settings and defaults:**
  - Offset (-1 the previous point) `offset` (`int`): `-1`

<span id="node-topologynearestpoint"></span>
#### Nearest Point

`TopologyNearestPoint` — The index of the nearest other point within the radius, or -1 when there is none. Pick limits it to older or younger points.

- **Inputs:** None
- **Outputs:** Point `point`: `Float`, Distance `distance`: `Float`
- **Usable in:** Custom Topology
- **Settings and defaults:**
  - Neighbour radius `radius` (`float`): `100`
  - Pick `direction` (`string`): `"any"`

<span id="node-topologypoint"></span>
#### Topology Point

`TopologyPoint` — The point the rule runs for. Index counts the live points in birth order (0 is the oldest); Count is how many are alive. Age and Life are in seconds, and Normalized Age goes from 0 at birth to 1 at the end; the points of a Point Set have none, so all three are 0.

- **Inputs:** None
- **Outputs:** Index `index`: `Float`, Count `count`: `Float`, Position `position`: `FloatX3`, Color `color`: `Color`, Size `size`: `Float`, Age `age`: `Float`, Life `life`: `Float`, Normalized Age `normalizedAge`: `Float`, ID `id`: `Float`
- **Usable in:** Custom Topology

### Field {#family-group-field}

<span id="node-worldfieldcarry"></span>
#### Carry Field

`WorldFieldCarry` — Another Field, carried along by a flow. Wire what is carried to Field and who carries it to Flow (a fluid, a Simulation Field, a Particle Field...). Example: a Noise carried by a smoke fluid swirls with the smoke. Seconds is how far back the flow is followed before it starts again; two readings are mixed so that nobody sees that. When the picture is torn into threads, make Seconds smaller. Nothing is stored, so a loop or a jump in time gives the same picture. A chain of Composite Fields may hold one Carry Field, which counts as one of its 8 steps.

- **Inputs:** Field `source`: `Field`, Flow `flow`: `Field`, Seconds `seconds`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Carried"`
  - Seconds `seconds` (`float`): `0.25`

<span id="node-worldfieldcollectexternal"></span>
#### Collect External Shapes

`WorldFieldCollectExternal` — Collects the shapes the game registers with a Libera Field Source (spheres, capsules and boxes on actors, bones or sockets, with tags, velocity, a strength and four Channels), each frame. In a World Field node, Distance is the signed distance to the nearest surface (negative inside), Inside is 1 inside a shape, Direction is the surface normal, Nearest Point the surface point, Velocity the shape's velocity and Channels (advanced) the nearest shape's Channels. Force is Push strength × the shape's strength, fading to 0 at Reach outside the surface: Push Out pushes along the normal (a negative strength pulls in), Around wraps around the shape's up axis. Example: a hand tagged Libera.Hand scatters a swarm, and a Spring brings it home when the hand leaves.

- **Inputs:** Reach outside the surface `radius`: `Float`, Push strength `strength`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Shapes"`
  - Match `queryMode` (`WorldFieldMatch`): Any tag (0) — Options: Any tag / All tags / No tag
  - Reach outside the surface `radius` (`float`): `1`
  - Push strength `strength` (`float`): `1`
  - Push `push` (`WorldFieldExternalPush`): Out (0) — Options: Out / Around
  - Combine `combine` (`WorldFieldCombine`): Add (0) — Options: Add / Strongest / Weakest
  - Max shapes `maxSources` (`int`): `64`

<span id="node-worldfieldcollectfields"></span>
#### Collect Libera Fields

`WorldFieldCollectFields` — Collects the Fields other Libera effects publish whose tags match, each frame. Combine: Add sums their forces (Influence is the strongest), Strongest keeps only the strongest and Weakest only the weakest, so the result never depends on who published first. Example: every Field tagged Wind together is the world's wind.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"World"`
  - Match `queryMode` (`WorldFieldMatch`): Any tag (0) — Options: Any tag / All tags / No tag
  - Exclude this effect `excludeSelf` (`bool`): `true`
  - Combine `combine` (`WorldFieldCombine`): Add (0) — Options: Add / Strongest / Weakest
  - Max fields `maxSources` (`int`): `64`

<span id="node-worldfieldcollectfluids"></span>
#### Collect Libera Fluids

`WorldFieldCollectFluids` — Collects the Fluid 2D and Fluid 3D simulations of every Libera effect in the world whose tags match, each frame. A fluid joins when its Write to World Field is on; choose its tags with the Tags button. The engine reduces each fluid to a coarse grid (at most 64 cells an axis) on the GPU. GPU particles get a finer grid (at most 256 cells an axis and 262144 cells: 64 x 64 x 64 of a Fluid 3D) by a copy on the GPU: that of this frame for a fluid of their own effect, that of the frame before for a fluid of another effect. For readers on the CPU it is read back, 2 to 3 frames late. A fluid that nobody reads costs nothing. In a World Field node, Velocity is the fluid's velocity (m/s), Force is Velocity x Strength, Influence is its density (up to 1), Inside is 1 inside a fluid's box and Count is how many fluids contain the point. Overlapping fluids add their velocities. A Fluid 2D is one coarse cell thick around its plane. Example: smoke tagged Smoke carries the CPU particles of another effect along.

- **Inputs:** Strength `strength`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field
- **Needs from the engine:** Fluids ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Fluid"`
  - Match `queryMode` (`WorldFieldMatch`): Any tag (0) — Options: Any tag / All tags / No tag
  - Strength `strength` (`float`): `1`
  - Exclude this effect `excludeSelf` (`bool`): `true`
  - Max fluids `maxSources` (`int`): `4`

<span id="node-worldfieldcollectparticles"></span>
#### Collect Libera Particles

`WorldFieldCollectParticles` — Collects the particles of every Libera effect in the world whose tags match, each frame. Choose tags with the Tags button; Match picks any tag, all tags or none of them. Use the Field name in a World Field node of the Effect Graph. Shape Ribbon joins consecutive particles of each system into ribbons (like a trail) for Along and Tangent. With Remember what comes in, the Field remembers each particle that came within Radius of its center (Offset): when and in which order. It forgets a particle that has been outside for Forget after seconds. World Field reads this as Captured and more, and a World Topology graph Source can use the Field by name. Example: a crystal collects particles tagged Ki within Radius 5 and glows by Count.

- **Inputs:** Radius `radius`: `Float`, Center (offset) `offset`: `FloatX3`, Forget after (seconds) (outside) `forget`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Nearby"`
  - Match `queryMode` (`WorldFieldMatch`): Any tag (0) — Options: Any tag / All tags / No tag
  - Radius `radius` (`float`): `1`
  - Exclude this effect `excludeSelf` (`bool`): `true`
  - Shape `shape` (`WorldFieldParticleShape`): Points (0) — Options: Points / Ribbon
  - Max particles `maxSources` (`int`): `4096`
  - Remember what comes in `memory` (`bool`): `false`
  - Center (offset) `offset` (`vector3`): `[0, 0, 0]`
  - Forget after (seconds) (outside) `forget` (`float`): `0.5`

<span id="node-worldfieldcomposite"></span>
#### Composite Field

`WorldFieldComposite` — Combines Fields of this graph, wired to A and B (wire a Field node's output). Drop a third Field and more on the card, and they join in the same way (C, D …). Add sums their forces (Influence is the stronger). Multiply masks A by B's Influence (or by its Density or Temperature, see By): Noise × a Primitive sphere is turbulence only inside the sphere. Blend takes only A and B and mixes them by Blend, or by the Influence, Density or Temperature of the Field wired to Weight. Max and Min keep whichever has the stronger or weaker Influence. For another Operation, wire a Composite into the next one's A (at most 9 Fields in a chain). Example: (Noise × Bounds) + Bounds swirls inside a ball and pulls strays back.

- **Inputs:** A `a`: `Field`, B `b`: `Field`, Weight `weight`: `Field`, Blend `blend`: `Float`, C, D, … `more0..6`: `Field` (dynamic 0–7, default 0)
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Composite"`
  - Operation `operation` (`WorldFieldCompositeOperation`): Add (0) — Options: Add / Multiply (mask) / Blend / Max / Min
  - By `by` (`WorldFieldCompositeBy`): Influence (0) — Options: Influence / Density / Temperature
  - Blend `blend` (`float`): `0.5`

<span id="node-worldfieldderived"></span>
#### Derived Field

`WorldFieldDerived` — A Field read from lines this effect already has. From Ribbon: the chosen CPU particle system of this effect, its particles joined in birth order like a trail. From Topology: the lines of the chosen topology (◆). From Curve: a curve Point Set (Procedural Spline or Engine Spline; an Engine Spline's extra splines too). Within Radius it gives Distance, Direction, Along and Tangent of the nearest line, and a Force that pulls toward it (Direction × Strength × Influence). A curve also adds Flow along the line (Tangent × Flow) and Swirl around it ((Tangent × Direction) × Swirl). Only this effect reads it.

- **Inputs:** Radius `radius`: `Float`, Strength `strength`: `Float`, Flow `flow`: `Float`, Swirl `swirl`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Lines"`
  - From `source` (`WorldFieldDerivedSource`): Ribbon (particles) (0) — Options: Ribbon (particles) / Topology / Curve (Point Set)
  - Particle system `system` (`string`): `""`
  - Topology `topology` (`string`): `""`
  - Curve Point Set `pointSet` (`string`): `""`
  - Radius `radius` (`float`): `1`
  - Strength `strength` (`float`): `1`
  - Flow `flow` (`float`): `0`
  - Swirl `swirl` (`float`): `0`

<span id="node-worldfieldgather"></span>
#### Particle Field

`WorldFieldGather` — A Field made from one particle system's particles. Choose a CPU or GPU particle system of the same scope (the root for the World Field graph). Each frame its particles are gathered into a grid (Half size around Offset, Cell size; at most 64 cells along an axis, 32768 in all, 65536 particles). Gather Density: Force pushes away from crowded cells (down the density gradient). Gather Velocity: Velocity is the particles' mean velocity and Force = Velocity × Strength. Gather Attribute: the mean of a custom attribute (a GPU attribute name, or a CPU custom slot number with Attribute lanes). Influence = particles in the cell ÷ Full density (at most 1); Velocity and Attribute fade where a cell holds fewer than Full density. Lag: a CPU system is read as of the frame start (1 frame late, also when a system reads its own Field); a GPU system is gathered on the GPU and read back (2–3 frames late).

- **Inputs:** Full density (particles a cell) `fullDensity`: `Float`, Strength `strength`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Crowd"`
  - Particle system `system` (`string`): `""`
  - Gather `channel` (`WorldFieldGatherChannel`): Velocity (1) — Options: Density (push away from crowds) / Velocity / Custom attribute
  - Attribute `attribute` (`string`): `""`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - Half size `extent` (`vector3`): `[4, 4, 4]`
  - Cell size (m) `cell` (`float`): `0.5`
  - Full density (particles a cell) `fullDensity` (`float`): `4`
  - Strength `strength` (`float`): `1`

<span id="node-worldfieldlinevelocity"></span>
#### Line Velocity Field

`WorldFieldLineVelocity` — The velocity of the lines this effect already has: the Velocity of the nearest place on the lines of the chosen topology (◆), within Radius. A Trail keeps the velocity its head had when it laid each point; the points of every other line give their velocity now. Force is Velocity × Strength. It does not pull and does not fade: combine it with a Derived Field of the same topology through Composite Field, Multiply, and it is strong near the line and 0 at the Radius. Then fast ribbons carry smoke or dust further than slow ones. The lines must come from CPU particles or a Point Set; CPU and GPU particles can read the Field. Only this effect reads it.

- **Inputs:** Radius `radius`: `Float`, Strength `strength`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"LineVelocity"`
  - Topology `topology` (`string`): `""`
  - Radius `radius` (`float`): `1`
  - Strength `strength` (`float`): `1`

<span id="node-worldfieldprocedural"></span>
#### Procedural Field

`WorldFieldProcedural` — A Field made by a formula of the position, everywhere. Noise: curl noise (it swirls without piling up) whose Influence is a 0–1 noise; Frequency sets the size of its swirls (per metre), Octaves adds detail, Flow speed makes it drift with time and Seed picks another pattern. Gradient: Influence goes from 0 at Offset to 1 at Offset + End, pushing along End by Strength × Influence. Radial: pushes out from Offset (negative Strength pulls in), fading to 0 at Radius by the Falloff power. Procedural Fields have no edge, so mask them with a Primitive Field in a Composite (Multiply).

- **Inputs:** Strength `strength`: `Float`, Offset `offset`: `FloatX3`, Frequency (per metre) `frequency`: `Float`, Octaves `octaves`: `Float`, Flow speed `speed`: `Float`, Seed `seed`: `Float`, End (from Offset) `end`: `FloatX3`, Radius `radius`: `Float`, Falloff (power) `falloff`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Noise"`
  - Pattern `mode` (`WorldFieldProceduralPattern`): Noise (0) — Options: Noise / Gradient / Radial
  - Strength `strength` (`float`): `1`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - Frequency (per metre) `frequency` (`float`): `0.5`
  - Octaves `octaves` (`int`): `2`
  - Flow speed `speed` (`float`): `0.2`
  - Seed `seed` (`int`): `0`
  - End (from Offset) `end` (`vector3`): `[0, 1, 0]`
  - Radius `radius` (`float`): `5`
  - Falloff (power) `falloff` (`float`): `1`

<span id="node-worldfieldpublishattractor"></span>
#### Primitive Field

`WorldFieldPublishAttractor` — Publishes a shape Field that pushes nearby things, tagged with the tags you choose; other effects read it with Collect Libera Fields. Shape is a Point (a sphere of Radius), a Box (Half size, along the effect's axes) or a Capsule (a segment along the effect's Y, half length = Half size Y). The push falls from Strength at the core to 0 at Radius outside it. Push: Pull in draws things to the center, Wind blows along Direction, Swirl turns around Direction. Time: Always keeps it, Burst lasts Duration seconds and Fade weakens to 0 over Duration, counted from the start of the effect. With Also push engine physics, rigid bodies in reach get the same push (a burst is one impulse). Linger (seconds) leaves the push in the air: while the Field blows it fills the world's shared wind grid (1 m cells), and after it ends the push fades over Linger seconds and spreads, so Collect Libera Fields and engine receivers still feel it. Offset moves the core from the effect's origin. Shell (metres) pushes only in a band that thick just inside the reach, like a shock wave. Growth (m/s) grows the Radius over time (negative shrinks it). Delay (seconds) starts the Field later. Examples: an explosion is a Point with negative Strength, Time Burst and engine physics; implode then explode is a Pull in Field with Time Burst 0.5 s and a second one with negative Strength, Delay 0.5, Growth 20 and Shell 1.

- **Inputs:** Radius `radius`: `Float`, Strength `strength`: `Float`, Offset `offset`: `FloatX3`, Half size `extent`: `FloatX3`, Shell (m) (0 = the whole reach) `shell`: `Float`, Growth (m/s) `growth`: `Float`, Delay (seconds) `delay`: `Float`, Direction `direction`: `FloatX3`, Duration (seconds) `duration`: `Float`, Linger (seconds) (in the air after it passes; 0 off) `linger`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Pull"`
  - Radius `radius` (`float`): `10`
  - Strength `strength` (`float`): `1`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - Shape `coreShape` (`WorldFieldShape`): Point (0) — Options: Point / Box / Capsule
  - Half size `extent` (`vector3`): `[0.5, 0.5, 0.5]`
  - Shell (m) (0 = the whole reach) `shell` (`float`): `0`
  - Growth (m/s) `growth` (`float`): `0`
  - Delay (seconds) `delay` (`float`): `0`
  - Push `forceMode` (`WorldFieldPush`): Pull in (0) — Options: Pull in / Wind / Swirl
  - Direction `direction` (`vector3`): `[1, 0, 0]`
  - Time `timeShape` (`WorldFieldTime`): Always (0) — Options: Always / Burst / Fade
  - Duration (seconds) `duration` (`float`): `1`
  - Also push engine physics `physics` (`bool`): `false`
  - Linger (seconds) (in the air after it passes; 0 off) `linger` (`float`): `0`

<span id="node-worldfieldscenedepth"></span>
#### Scene Depth

`WorldFieldSceneDepth` — The depth of what the camera sees, for particles to collide with. Read it in Spawn or Update with World Field (Inside, Distance, Direction = surface normal, Nearest Point = surface point) or with Collide Field. Thickness is how far behind a surface still counts as inside it. Only what is on screen collides. CPU particles use Collide Scene Depth instead, which needs no Field.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Usable in:** World Field
- **Needs from the engine:** Scene Depth collision ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Scene"`
  - Thickness `thickness` (`float`): `0.5`

<span id="node-worldfieldsdf"></span>
#### SDF Field

`WorldFieldSdf` — A signed distance to a surface: negative inside, with the outward normal (Direction) and the closest surface point (Nearest), read everywhere. Shapes: the SDF Shape chain wired to Shapes, in the Field's local space at Offset. Baked: a distance grid made by Bake SDF from the shapes or from a mesh file (OBJ). Force mode — Repel: out of the surface within Radius; Attract: toward the surface, holding at Hover metres outside it; Flow: along the surface (Flow direction pressed onto it); None: no push, for reading Distance, Direction and Inside. Influence is 1 inside and fades to 0 at Radius outside.

- **Inputs:** Shapes `shapes`: `SdfShape`, Radius `radius`: `Float`, Strength `strength`: `Float`, Offset `offset`: `FloatX3`, Hover (m) `hover`: `Float`, Flow direction `direction`: `FloatX3`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Surface"`
  - Source `source` (`WorldFieldSdfSource`): Shapes (0) — Options: Shapes / Baked
  - Force mode `forceMode` (`WorldFieldSdfForce`): Repel (0) — Options: Repel / Attract / Flow / None
  - Radius `radius` (`float`): `1`
  - Strength `strength` (`float`): `1`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - Hover (m) `hover` (`float`): `0`
  - Flow direction `direction` (`vector3`): `[1, 0, 0]`
  - Bake resolution `bakeResolution` (`int`): `32`
  - Bake from mesh file `bakeMesh` (`string`): `""`
  - Up in the file `bakeMeshUp` (`string`): `"+y"`
  - Front in the file `bakeMeshFront` (`string`): `"+z"`
  - Metres for one unit `bakeMeshUnit` (`float`): `1.0`
  - Mirror left and right `bakeMeshMirror` (`bool`): `false`

<span id="node-worldfieldsdfshape"></span>
#### SDF Shape

`WorldFieldSdfShape` — One shape of an SDF Field: Sphere (Size X = radius), Box (Size = half size), Capsule (X = radius, Y = half length along Y), Torus (X = ring radius, Y = tube radius, around Y) Plane (the XZ plane facing +Y) or Point Set (a shape of the Attribute Graph that stands still: a model, letters, a curve; Thickness is for what has no inside). Chain shapes through Previous; each folds into the ones before it by Operation (the first one starts the surface). Smooth operations blend over Smooth metres.

- **Inputs:** Previous `previous`: `SdfShape`, Smooth (m) `smooth`: `Float`, Centre `center`: `FloatX3`, Rotation (degrees) `rotation`: `FloatX3`, Size `size`: `FloatX3`
- **Outputs:** Shape `shape`: `SdfShape`
- **Usable in:** World Field, Local Field
- **Settings and defaults:**
  - Shape `primitive` (`WorldFieldSdfPrimitive`): Sphere (0) — Options: Sphere / Box / Capsule / Torus / Plane / Point Set
  - Operation `operation` (`WorldFieldSdfOperation`): Union (0) — Options: Union / Subtract / Intersect / Smooth Union / Smooth Subtract / Smooth Intersect
  - Smooth (m) `smooth` (`float`): `0.25`
  - Centre `center` (`vector3`): `[0, 0, 0]`
  - Rotation (degrees) `rotation` (`vector3`): `[0, 0, 0]`
  - Size `size` (`vector3`): `[0.5, 0.5, 0.5]`
  - Point Set `pointSet` (`string`): `""`
  - Cells (0: automatic) `cells` (`int`): `0`
  - Thickness (m) `thickness` (`float`): `0.05`

<span id="node-worldfieldsimulation"></span>
#### Simulation Field

`WorldFieldSimulation` — Wind that moves on its own: a grid of cells (Half size around Offset, Cell size) whose velocity the Field wired to Source pushes every frame. The wind is carried along by itself, spreads by Diffusion and fades over Decay seconds (0 keeps it). Fluid also keeps it from piling up, so pushes roll up into swirls and vortex rings. Readers get Velocity, and Force = Velocity × Strength. At most 64 cells along an axis and 32768 in all; it runs on the CPU and GPU particles read the same grid. Bake (Node Properties) stores the grid for Bake Seconds in the node; Play Baked then plays it instead of simulating, the same on every engine.

- **Inputs:** Source `source`: `Field`, Offset `offset`: `FloatX3`, Decay (seconds) (0 keeps) `decay`: `Float`, Diffusion (0–1) `diffusion`: `Float`, Strength `strength`: `Float`
- **Outputs:** Field `field`: `Field`
- **Usable in:** World Field
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Wind"`
  - Solver `solver` (`WorldFieldSolver`): Velocity (0) — Options: Velocity / Fluid
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - Half size `extent` (`vector3`): `[4, 4, 4]`
  - Cell size (m) `cell` (`float`): `0.5`
  - Decay (seconds) (0 keeps) `decay` (`float`): `1`
  - Diffusion (0–1) `diffusion` (`float`): `0.1`
  - Strength `strength` (`float`): `1`
  - Play Baked `playBaked` (`bool`): `false`
  - Bake Seconds `bakeSeconds` (`float`): `4`
  - Bake Frames per Second `bakeFps` (`float`): `30`
  - Bake Loops `bakeLoop` (`bool`): `false`

### Flow {#family-group-flow}

<span id="node-namedreroutedeclaration"></span>
#### Named Reroute Declaration

`NamedRerouteDeclaration` — Declare a named reroute value from an input wire (with optional passthrough) so Usage nodes can read it without long wires.

- **Inputs:** In `in`: `Float`
- **Outputs:** Out `out`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Name `name` (`string`): `"Var"`

<span id="node-namedrerouteusage"></span>
#### Named Reroute Usage

`NamedRerouteUsage` — Read the value of the Named Reroute Declaration with the same Name in the current graph.

- **Inputs:** None
- **Outputs:** Out `out`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview
- **Settings and defaults:**
  - Name `name` (`string`): `""`

<span id="node-reroute"></span>
#### Reroute

`Reroute` — Pass a wire through a compact waypoint without changing its value.

- **Inputs:** In `in`: `Float`
- **Outputs:** Out `out`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, particle level, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, World Field, Local Field, particle's Constraint, Procedural Texture, Procedural Material, Procedural Model, Motion graph of the preview

### Noise {#family-group-noise}

<span id="node-curlnoise"></span>
#### Curl Noise

`CurlNoise` — A swirling, divergence-free 3D vector field (it never piles particles up): the curl of three Fbm potentials. Its typical length is about 0.5 and a component rarely goes past 1.2, whatever Octaves and Gain are, so multiply it by the speed you want. The same as the GPU curlnoise. The Noise Force module wraps it with strength, frequency and flow.

- **Inputs:** Position `position`: `FloatX3`, Seed (whole number) `seed`: `Float`, Octaves (1-8) `octaves`: `Float`, Gain (0-1) `gain`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0.0, 0.0, 0.0]`
  - Seed (whole number) `seed` (`float`): `0`
  - Octaves (1-8) `octaves` (`float`): `3`
  - Gain (0-1) `gain` (`float`): `0.5`

<span id="node-fbm"></span>
#### Fbm

`Fbm` — Fractal noise: Octaves layers of Gradient Noise, each twice the frequency and Gain times the strength of the one before, averaged to -1 to 1. The same as the GPU fbm.

- **Inputs:** Position `position`: `FloatX3`, Seed (whole number) `seed`: `Float`, Octaves (1-8) `octaves`: `Float`, Gain (0-1) `gain`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0.0, 0.0, 0.0]`
  - Seed (whole number) `seed` (`float`): `0`
  - Octaves (1-8) `octaves` (`float`): `3`
  - Gain (0-1) `gain` (`float`): `0.5`

<span id="node-gradientnoise"></span>
#### Gradient Noise

`GradientNoise` — Smooth 3D gradient noise of Position, -1 to 1 (0 at whole-number positions). The same formula and hashes as the GPU gradientnoise3d, so CPU and GPU particles get the same value. Multiply Position to change the size of the pattern.

- **Inputs:** Position `position`: `FloatX3`, Seed (whole number) `seed`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0.0, 0.0, 0.0]`
  - Seed (whole number) `seed` (`float`): `0`

<span id="node-turbulence"></span>
#### Turbulence

`Turbulence` — Like Fbm but adds the absolute value of each layer, 0 to 1: billowy, always positive. The same as the GPU turbulence.

- **Inputs:** Position `position`: `FloatX3`, Seed (whole number) `seed`: `Float`, Octaves (1-8) `octaves`: `Float`, Gain (0-1) `gain`: `Float`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, GPU stage, CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0.0, 0.0, 0.0]`
  - Seed (whole number) `seed` (`float`): `0`
  - Octaves (1-8) `octaves` (`float`): `3`
  - Gain (0-1) `gain` (`float`): `0.5`

### Point Attributes {#family-group-point-attributes}

<span id="node-pointsetnoise"></span>
#### Point Noise

`PointSetNoise` — A soft 3D noise of the point's position, from 0 to 1 (the same noise as the Procedural Field). Frequency is how many bumps a metre; Octaves adds finer detail; change Seed for another pattern. Only inside a Point Attributes card.

- **Inputs:** None
- **Outputs:** Value (0 to 1) `value`: `Float`
- **Usable in:** Point Attributes
- **Settings and defaults:**
  - Frequency (per metre) `frequency` (`float`): `1`
  - Octaves (1 to 8) `octaves` (`int`): `3`
  - Seed `seed` (`int`): `0`

<span id="node-pointsetpoint"></span>
#### Point Set Point

`PointSetPoint` — The point a Point Attributes graph is running for: its Position, Normal and Color, its UV0 (U, V), its Index and the point Count, and Fraction = Index / (Count - 1). Only inside a Point Attributes card.

- **Inputs:** None
- **Outputs:** Position `position`: `FloatX3`, Normal `normal`: `FloatX3`, Color `color`: `Color`, U `u`: `Float`, V `v`: `Float`, Index `index`: `Float`, Count `count`: `Float`, Fraction (index / (count - 1)) `fraction`: `Float`
- **Usable in:** Point Attributes

<span id="node-pointsettexture"></span>
#### Point Texture

`PointSetTexture` — The colour of a texture at the point's UV, read once when the Point Set is built (a simulation input, not a renderer texture). Wire a Procedural Texture into its pin, or pick an engine texture in Engine texture; the engine sends its pixels. Wire Color into the card's Color to colour the points, so particles born there read it with Read Point Attributes. The colour is linear; between points it blends, so use a finely divided source for detail. Only inside a Point Attributes card.

- **Inputs:** Procedural Texture `proceduralTexture`: `ProceduralTexture`
- **Outputs:** Color `color`: `Color`
- **Usable in:** Point Attributes
- **Settings and defaults:**
  - Engine texture `texture` (`string`): `""`
  - UV `uvSet` (`string`): `"uv0"`
  - Outside 0 to 1 `address` (`string`): `"wrap"`

### Point Sets {#family-group-point-sets}

<span id="node-pointsetattributes"></span>
#### Point Attributes

`PointSetAttributes` — Computes each point's Color, and if you like its Normal, with a small graph, once when the Point Set is built. Click Edit Graph on the card: Point Set Point gives the point's Position, Normal, Color, U, V, Index, Count and Fraction, and Point Noise a soft noise of its position (0 to 1). Wire your result into Color. Example: Point Noise → Vector4 (R, G, B = noise, A = 1) → Color makes soft patches; a Point Set Weight after it can then emit only from the bright ones. Point Set Weight reads the colours this card wrote. Wire a direction into Normal when particles must fly another way from the same shape: whoever reads the points gets it at length 1. A drawn model does not change. With nothing connected, or where the result is zero, a point keeps its own Normal. On a Skeletal Mesh both come from the reference pose, and the bones turn the Normal.

- **Inputs:** Source `value`: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute

<span id="node-pointsetbranches"></span>
#### Branches

`PointSetBranches` — Puts smaller lines on lines, and smaller ones on those, by calculation: lightning, cracks, roots, a tree, the veins of a leaf. Connect a Procedural Spline, a Text with Points set to Curves, or another Branches card. Levels: how often lines branch; 0 only kinks the lines that come in. Branches on each line: how many start on each line, between From and To (0 is its start, 1 its end). Angle: how far they lean away from it. Around the line: left and right in one plane, each a turn further than the last one, or at random. Length: of a branch, as a part of its line; Length by place changes it along the line. Width: the attribute Width of a branch, as a part of that of its line; it changes nothing by itself. Kinks: how many points between the ends of a line move to the side, and Kink size how far, as a part of its length; Smooth bends the line there and makes no corners. Pull bends branches in a direction, such as down. Random: how much place, length and angle differ. Seed: another number gives another shape, and the same one always the same. Variants: as many different shapes in this one Point Set.

Each line has attributes: Level (0 for the lines that came in), Width (1 there), Begin and Span (where on the way from the root to the farthest tip it starts, and how much of it it covers, 0 to 1), Variant (from 0) and Random (0 to 1). In a Geometry Sweep along them, the formula Radius = Width * 0.05 makes branches thinner, and End = (Grow - Begin) / Span lets all of it grow from the root while Grow goes from 0 to 1. The shape is calculated when the effect is exported.

- **Inputs:** Lines `value`: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Levels `levels` (`int`): `2`
  - Branches on each line `count` (`int`): `5`
  - From `from` (`float`): `0.15`
  - To `to` (`float`): `0.95`
  - Angle (degrees) `angle` (`float`): `35`
  - Around the line `around` (`string`): `"random"`
  - Plane `plane` (`string`): `"upright"`
  - Turn (degrees) `turn` (`float`): `137.5`
  - Length `length` (`float`): `0.5`
  - Length by place `lengthCurve` (`curve`): `[{"time": 0, "value": 1, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - Width `width` (`float`): `0.6`
  - Kinks `kinks` (`int`): `7`
  - Kink size `kinkSize` (`float`): `0.08`
  - Kink the lines that come in `kinkGiven` (`bool`): `true`
  - Smooth `smooth` (`bool`): `false`
  - Pull `pull` (`vector3`): `[0, 0, 0]`
  - Random `random` (`float`): `0.5`
  - Seed `seed` (`int`): `1`
  - Variants `variants` (`int`): `1`

<span id="node-pointsetconstrain"></span>
#### Constrain Points

`PointSetConstrain` — Makes the Constraint own the points of this Point Set: every frame they move by Gravity, plus the Force of a Field when Field picks a ◇ (times Field Strength, read where each point is), and are pulled back to the lengths of their links, and the constrained points are published under the Point Set's name, so Topology, Draw and every other reader sees them. Stretch links (and optional Bend links) pick ◆ topologies whose Source is this Point Set, for example Source → Point Order → Topology Output; the links are the ones the topology built at the end of the previous frame, and a link's rest length is its length when it first appears. Columns from Point Attributes: InvMass (Float, 0 pins a point to its source position, default 1), RestScale (Float, scales the rest length of the links at that point, default 1) and Tension (Float, written: how far the point's links are stretched, 0 = at rest). Break Stretch above 1 breaks a link stretched past rest × Break Stretch; Constraint Shape cards in the same chain (Plane, Sphere or Box, at most 8) hold the points inside every iteration; Collide radius keeps them that far from every shape, and Collide friction (0 to 1) slows their sliding on one. Works on Procedural Models, Engine Meshes, External Points, shared points and frozen points; particles use the Constraint Solver in their Update. With shared points every Point Source is one chain in the order of its points, and one that goes away takes its chain with it. Example: Procedural Model (Disk) → Sort Points → Point Attributes (InvMass) → Constrain Points → Point Set Output, Point Order joins the rim into ◆ Band and a Direct Ribbon draws it (sample DirectRubberBand).

- **Inputs:** Source `value`: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Stretch links `stretchTopology` (`string`): `""`
  - Bend links `bendTopology` (`string`): `""`
  - Gravity `gravity` (`vector3`): `[0, -9.81, 0]`
  - Field `field` (`string`): `""`
  - Field Strength `fieldStrength` (`float`): `1`
  - Tether links `tetherTopology` (`string`): `""`
  - Iterations `iterations` (`int`): `8`
  - Substeps `substeps` (`int`): `1`
  - Compliance `compliance` (`float`): `0`
  - Bend Compliance `bendCompliance` (`float`): `0.001`
  - Damping `damping` (`float`): `0.01`
  - Tether Length `tetherLength` (`float`): `1`
  - Break Stretch `breakStretch` (`float`): `0`
  - Collide radius `collideRadius` (`float`): `0`
  - Collide friction `collideFriction` (`float`): `0`

<span id="node-pointsetconstraintshape"></span>
#### Constraint Shape

`PointSetConstraintShape` — One shape that holds the points of this Point Set's Constraint: a Plane, a Sphere or a Box. Put it into the same chain as Constrain Points, before or after it; add a card for each shape, at most 8. The shapes work inside every iteration, after the links and in the order of the cards from the source on, so a link cannot pull a point through them; where two disagree, the last one wins. Plane: points stay on the side the Normal points to, Offset metres along it. Sphere and Box: points stay out of it, or in it with Inside. A Box lies along the axes. Values are in the points' space, in metres. Matrix (optional) places the shape: its position and rotation move and turn it, its scale changes its size (a Sphere takes the largest one). A shape that its Matrix moves pushes with its own speed, and with Collide friction it carries along what lies on it. Feed it from Owner Matrix, Transform, Compose Matrix or Matrix Multiply in this graph. Pinned points and points without a link are not held. Collide radius and Collide friction on Constrain Points count for all its shapes. To bounce loose particles, use the Collide nodes instead. Example: a Sphere under a cloth, with Collide friction 0.5, lets the cloth hang over the ball.

- **Inputs:** Source `value`: `Model`, Matrix `matrix`: `Matrix3x4`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Shape `shape` (`string`): `"plane"`
  - Normal `normal` (`vector3`): `[0, 1, 0]`
  - Offset (m) `offset` (`float`): `0`
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Radius (m) `radius` (`float`): `0.5`
  - Half size (m) `halfSize` (`vector3`): `[0.5, 0.5, 0.5]`
  - Inside `inside` (`bool`): `false`

<span id="node-pointsetenginemesh"></span>
#### Engine Mesh

`PointSetEngineMesh` — A static mesh of the game engine, by its asset identity (for example /Game/Rocks/SM_Rock.SM_Rock in Unreal). The engine binds the identity to its mesh like a Model Draw's mesh and supplies its vertices and triangles when the effect starts: Position, Normal, Tangent, UV0, UV1 and Color, in metres on Libera axes. Unreal and Unity read meshes without CPU access from the copy they bake in the editor; Godot reads the mesh directly. The editor shows the table once a connected engine sends the mesh.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Mesh asset `mesh` (`string`): `""`

<span id="node-pointsetenginespline"></span>
#### Engine Spline

`PointSetEngineSpline` — A spline of the game engine, by slot. The effect names only the slot; the game's Libera component says which splines fill it (with none, the splines on the same actor or node, in order): Unreal Spline Components, Unity Spline Containers (com.unity.splines), Godot Path3D. Most splines reserves that many curves: the first keeps the Point Set's name, the others are Name#1, Name#2 … The engine resends a spline whenever it changes, so moving splines work. Until a spline arrives its Point Set is empty.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Slot `slot` (`string`): `"Spline"`
  - Most splines `count` (`int`): `1`

<span id="node-pointsetevents"></span>
#### Event Points

`PointSetEvents` — The particles of a CPU or GPU particle system that had an event in the last frame, as a Point Set with no triangles (the same attributes as Particle Points, taken at the moment of the event). Events: Deaths (Life ran out, or the graph set Life to 0) and Emit Event (the Emit Event node in Spawn or Update). Event name: only the Emit Events of that name, or (any). Broken links: one point for each link that a Constraint broke (Break Stretch above 1), from a CPU or GPU particle system or from a Point Set with Constrain Points: Position = the middle of the link, Normal = its direction, UV0 = (how far it was stretched, random), UV1.x = its rest length, PointA and PointB = its two ends (spawn number of a particle, index of a point). Spray of water: the places where the surface of a Fluid 3D's water meets water of another speed, by more than From speed. Position = on the surface, Normal = the direction in which a drop leaves (up, and a little away from the water), UV1 = (the difference of the speeds in m/s, how far above From speed, 0 to 1), Color = the water's. Foam of water: the places where the surface is churned on many sides. Position = on the surface, Normal × UV1.x = the velocity of the water there. Amount = points a second from a square metre at full strength, which is reached at twice From speed. Only GPU particles read it. Readers see the events of the previous frame, those of a water in the same frame. At most 4096 events a system or Point Set each frame; the rest are dropped and counted. To spawn K particles per event, wire Point Set Count (Events so far) × K into the Emission card's Requested total, and read each event's values in Spawn with Point Set Sample (Pick Vertex, Index = Floor(Spawn Index ÷ K)). In a GPU particle system's Emission the same wiring spawns the K particles on the GPU, without the CPU (K a whole number from 1 to 1024). Example: Event Points "Burst" of the launch rockets' deaths → each dead rocket becomes 40 sparks.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Particle system `system` (`string`): `""`
  - Events `events` (`string`): `"death"`
  - Event name `eventName` (`string`): `""`
  - Amount `amount` (`float`): `5000`
  - From speed (m/s) `fromSpeed` (`float`): `1.25`

<span id="node-pointsetexternalpoints"></span>
#### External Points

`PointSetExternalPoints` — Any list of points the game sends, by slot: enemy positions, hits, waypoints. The game's Libera component gives the points (position, and optionally normal, UV and color) whenever they change. They have no triangles: pick Vertex in Point Set Sample. Until the game sends points the Point Set is empty. From Shared name: the points every publisher in the world gives under a registered shared name (for example SM_Chandelier_A/Candles; a group reads all its names), relative to this effect, with the name's attributes and Alive (1 while published, 0 for a moment after a point goes). Among them, Normal, Velocity, Rotation and Radius are converted from the game's axes and units, like the position; any other name arrives as sent. One effect lights every chandelier. No publisher: the set is empty. From Bones and sockets: the bones of the character the effect is placed on. Bones is a list of names with commas (hand_l, hand_r); point 0 is the first one, finger_* takes every name that fits, and ; starts a new group. A line joins the points of one group. The placed effect can have another list for the slot, so one effect joins the hands of one character and the feet of another. Each point has Alive (0 while the bone is missing), Group (from 0), Velocity (metres a second, with the movement of the character in it) and Rotation (a quaternion): how far the bone has turned since its rest pose, or, with Absolute rotation, the own axes of the bone or socket. Read them with Read Point Attribute; the engine works them out only when something reads them.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Also found by:** `bone`, `socket`, `skeleton`, `joint`, `attach`, `hand`, `ボーン`, `骨`, `ソケット`, `スケルトン`
- **Settings and defaults:**
  - From `source` (`string`): `"slot"`
  - Shared name `shared` (`string`): `""`
  - Shared name last seen `sharedName` (`string`): `""`
  - Library id `library` (`string`): `""`
  - Library `libraryName` (`string`): `""`
  - Library Point Set `libraryOutput` (`string`): `""`
  - Load `libraryLoad` (`string`): `"hard"`
  - Slot `slot` (`string`): `"Points"`
  - Bones `bones` (`string`): `""`
  - Absolute rotation `absoluteRotation` (`bool`): `false`

<span id="node-pointsetfile"></span>
#### Point File

`PointSetFile` — The points of an OBJ, PLY, glTF or FBX file: a model, or a cloud from a scanner. The editor reads the file once and keeps the points in the project, so neither the game nor another PC needs the file. A model keeps its faces, so Surface spreads particles over them by area; a cloud has points only. Points can also be a count of your own, spread evenly over the faces or through the inside. Position, Normal, UV0 and Color come from the file. OBJ and PLY do not say which way is up or how long one unit is: check Up, Front and Metres for one unit. A change of a setting reads the file again. Example: Point File "statue.ply" → Point Set Output "Statue", then emit dust from Statue.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - File `file` (`string`): `""`
  - Up in the file `up` (`string`): `"+y"`
  - Front in the file `front` (`string`): `"+z"`
  - Metres for one unit `metresPerUnit` (`float`): `1.0`
  - Mirror left and right `mirror` (`bool`): `false`
  - Origin `origin` (`string`): `"file"`
  - Most points (cloud) `mostPoints` (`int`): `100000`
  - Points `pointsFrom` (`string`): `"vertices"`
  - Count (spread) `count` (`int`): `10000`
  - Seed (spread) `seed` (`int`): `0`
  - Read when it is saved `readOnSave` (`bool`): `false`

<span id="node-pointsetgrid"></span>
#### Point Grid

`PointSetGrid` — Points in columns, rows and layers around the origin, with Spacing metres between neighbours. On the Floor the rows go along +Z and the layers up; on a Wall the rows go down from the top and the layers away from a reader who looks along +Z. The index counts along a row, then row by row, then layer by layer. Read Point Attribute gives each particle its Column, Row and Layer, counted from 0; UV0 goes from 0 to 1 along a row and from the first row to the last. At most 65,536 points. For one particle for each point, connect Point Set Count to the burst. Example: Point Grid (14 columns, 10 rows) → Point Set Output "Cloth"; in Spawn, Point Set Sample "Cloth" with the Particle ID as its Index gives each particle its place.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Also found by:** `rows`, `columns`, `array`, `lattice`, `格子`, `グリッド`, `整列`, `列`, `行`
- **Settings and defaults:**
  - Columns `columns` (`int`): `10`
  - Rows `rows` (`int`): `10`
  - Layers `layers` (`int`): `1`
  - Spacing `spacing` (`float`): `0.2`
  - Lies on `stands` (`string`): `"floor"`

<span id="node-pointsetjoinlines"></span>
#### Join Lines

`PointSetJoinLines` — Makes one Point Set of the lines of up to eight cards: Procedural Splines, Texts with Points set to Curves, Branches. Each line stays a line of its own, open or closed, with its own width and values. Use it where one card has to know several lines together: an outer ring and the hole in it for a Fill, or a few strokes for one Sweep or Distance to Lines.

- **Inputs:** Lines 1 `lines1`: `Model`, Lines 2 `lines2`: `Model`, Lines 3 `lines3`: `Model`, Lines 4 `lines4`: `Model`, Lines 5 `lines5`: `Model`, Lines 6 `lines6`: `Model`, Lines 7 `lines7`: `Model`, Lines 8 `lines8`: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute

<span id="node-pointsetoutput"></span>
#### Point Set Output

`PointSetOutput` — Names a Point Set: the points of the connected source (Procedural Model, Procedural Spline, Engine Mesh, Skeletal Mesh, Particle Points or Topology Points) and their attributes. In the Effect Graph, Point Set Sample picks points from it by this name. Example: Procedural Model (Sphere) → Point Set Output "Body". Double-click it to see its points and triangles in a table and a 3D view; for a Procedural Spline, its knots and segments, which you can edit there. Merge Distance (0 = off): points this close to each other count as one, so a box has 8 corners and not 24.

- **Inputs:** Source `model`: `Model`
- **Outputs:** Implicit definition port: `PointSetOutput`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Point Set name `name` (`string`): `"Mesh"`
  - Merge Distance `mergeDistance` (`float`): `0`
  - Use Frozen `useFrozen` (`bool`): `false`

<span id="node-pointsetparticles"></span>
#### Particle Points

`PointSetParticles` — The live particles of a CPU or GPU particle system in this effect, as a Point Set with no triangles: Position, Normal (the direction of travel), Color, UV0 (age 0 to 1, then the particle's random value) and UV1 (size). Readers see the particles of the previous frame. A GPU system publishes them on the GPU (in slot order, at most 65536): GPU particles read them directly, CPU readers through a GPU readback 2 to 3 frames late; Point Set Weight and Point Attributes do not work on it. Example: Particle Points "Sparks" → Point Set Output "Trail", then emit smoke from Trail.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Particle system `system` (`string`): `""`

<span id="node-pointsetproceduralspline"></span>
#### Procedural Spline

`PointSetProceduralSpline` — A curve you edit here, with no engine needed. Catmull-Rom passes through every point; Bezier uses each knot's arrive and leave handles. Points are its knots, primitives its segments, and a segment is sampled by length, so Point Set Sample (Surface) spreads particles evenly along the curve. Reading Position, Normal and Tangent at a location gives the point and frame on the curve; UV0 is (u along the whole curve, u in the segment) and UV1 is (length from the start, roll). Edit the knots by double-clicking the Point Set Output: type values in the table, drag knots and handles in the 3D view, add or delete knots. Knots: a JSON list of {position, arrive, leave, up, roll, scale}; only position is required.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Curve `curveType` (`string`): `"catmullRom"`
  - Closed `closed` (`bool`): `false`
  - Knots `knots` (`string`): `"[{\"position\":[-2,0,0]},{\"position\":[-0.7,0.8,0]},{\"position\":[0.7,-0.8,0]},{\"position\":[2,0,0]}]"`

<span id="node-pointsetskeletalmesh"></span>
#### Skeletal Mesh

`PointSetSkeletalMesh` — A skeletal mesh of the game engine that follows its animation (GPU and CPU particles read it the same way). The engine binds the identity like an Engine Mesh, supplies the reference pose with each vertex's four bone weights once, and the bone pose before every step; each read skins the corners it touches, so particles sampled on it ride the animation. Sampling by area uses the reference pose. Unreal reads the Skeletal Mesh Component of the effect's owner, Unity the Skinned Mesh Renderer on the effect's object or its children, Godot the MeshInstance3D with a skeleton bound to the mesh.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Skeletal mesh asset `mesh` (`string`): `""`

<span id="node-pointsetsort"></span>
#### Sort Points

`PointSetSort` — Sets the order of the points, and splits them into strips, for a topology that joins them in order (Point Order). Sort by: keep the order the source made, along an axis, the angle around an axis through Center (counter-clockwise seen from the axis tip), the distance from Center, or an attribute value. Equal values keep the order they had. Split into strips: one strip, Parts equal runs of the sorted points, or one strip for each value of an attribute channel rounded to Strip step (for example UV0.y of a Disk, one ring each). The points themselves move in the set, so every reader (Index picks, GPU particles) sees the new order. Splines are already in order along the curve and cannot be sorted. Example: Procedural Model (Disk) → Sort Points (Angle around Y) → Point Set Output, then Point Order in the World Topology joins the rim into a ring.

- **Inputs:** Source `value`: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Sort by `sortBy` (`string`): `"angle"`
  - Axis `axis` (`string`): `"y"`
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Attribute `attribute` (`string`): `"UV0"`
  - Channel `lane` (`string`): `"x"`
  - Descending `descending` (`bool`): `false`
  - Split into strips `strips` (`string`): `"one"`
  - Parts `parts` (`int`): `2`
  - Strip attribute `stripAttribute` (`string`): `"UV0"`
  - Strip channel `stripLane` (`string`): `"y"`
  - Strip step `stripStep` (`float`): `0.1`

<span id="node-pointsettext"></span>
#### Text

`PointSetText` — A text as points, so that particles form words. Adding it asks for the text and the font; Edit text opens the same dialog again. The card keeps the letters as curves, so neither this project nor the game needs the font later. Points puts them on the outlines, inside the letters, or both; Spacing is the distance between two of them. Curves gives the outlines themselves in place of points: one closed curve for each outline, which Sample Curve and Follow Curve reach by Curve number; there are no attributes of letters then. The text stands upright around the origin and is read looking along +Z. Read Point Attributes gives each particle its Letter, Line, LetterPlace, LetterCenter, Outline and Along. For one particle for each point, connect Point Set Count to the burst. A tool can set the parameters text, font (a family, a font file, or empty for the font of the editor), secondFont and weight directly; the letters follow.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Text `text` (`string`): `"LIBERA"`
  - Size `size` (`float`): `1`
  - Letter spacing `letterSpacing` (`float`): `0`
  - Line spacing `lineSpacing` (`float`): `1.2`
  - Align `align` (`string`): `"center"`
  - Points `points` (`string`): `"both"`
  - Spacing `spacing` (`float`): `0.03`

<span id="node-pointsettopology"></span>
#### Topology Points

`PointSetTopology` — The lines of a topology from the Topology graph, as a Point Set: every strip point is a point (Position, Color, Tangent along the line, UV0 = (along the strip 0 to 1, strip index), UV1 = (width, strip index)) and every segment a primitive, so Surface sampling spreads particles evenly along the lines. The topology's Source may be CPU or GPU particles, a remembering Field or another Point Set. Readers see the lines of the previous frame. A topology of GPU particles is published on the GPU (at most 65536 points): GPU particles read it directly, CPU readers through a GPU readback 2 to 3 frames late. Example: Point Set "Shell" → Topology Source "Shell" → Spatial → Topology Output "Web"; Topology Points "Web" → Point Set Output "Web Lines", then emit sparks from Web Lines.

- **Inputs:** Implicit definition port: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Topology `topology` (`string`): `""`

<span id="node-pointsetweight"></span>
#### Point Set Weight

`PointSetWeight` — Makes some points more likely to be picked than others. Each point's weight is the chosen attribute channel mapped from Low (weight 0) to High (weight 1); a triangle weighs its area times the mean weight of its corners. Set Low and High to the same value for a mask: points at or above it emit, the rest do not. Example: Procedural Model → Point Set Weight (Color, R, 0.5, 0.5) → Point Set Output, so only the red part emits. When every weight is 0, the set is picked as if unweighted. Weights use the rest pose of a Skeletal Mesh. Bones (Skeletal Mesh only): the weight is each point's skin weight on the named bones, for example Hand_L*, so particles come from one part of a character. Sections (meshes with material slots): triangles in the named sections weigh 1 and the rest 0, so particles come only from, for example, the visor of a helmet (Visor, or #1 for the second section). Index picks count only the selected part, in order.

- **Inputs:** Source `value`: `Model`
- **Outputs:** Points `points`: `Model`
- **Usable in:** Attribute
- **Settings and defaults:**
  - Attribute `attribute` (`string`): `"Color"`
  - Channel `lane` (`string`): `"x"`
  - Bones (comma separated; Name* matches by prefix) `bones` (`string`): `""`
  - Sections (comma separated; Name* by prefix, #0 by number) `sections` (`string`): `""`
  - Low (weight 0) `low` (`float`): `0`
  - High (weight 1) `high` (`float`): `1`

### Preview {#family-group-preview}

<span id="node-previewcopy"></span>
#### Preview Copy

`PreviewCopy` — The copy of the effect that the Motion graph runs for: its number, how many copies play, how often the timeline has started again, and a seed that differs for each copy and each loop.

- **Inputs:** None
- **Outputs:** Index `index`: `Float`, Count `count`: `Float`, Loop `loop`: `Float`, Seed `seed`: `Float`
- **Usable in:** Motion graph of the preview

### Procedural {#family-group-procedural}

<span id="node-geometryarray"></span>
#### Array

`GeometryArray` — Duplicates the mesh in a linear or radial array.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Axis `axis` (`string`): `"Y"`
  - Count `count` (`int`): `1`
  - Radial array `radial` (`bool`): `false`
  - Translate X `translateX` (`float`): `0`
  - Translate Y `translateY` (`float`): `0`
  - Translate Z `translateZ` (`float`): `0`
  - Rotate X `rotateX` (`float`): `0`
  - Rotate Y `rotateY` (`float`): `0`
  - Rotate Z `rotateZ` (`float`): `0`
  - Scale X `scaleX` (`float`): `1`
  - Scale Y `scaleY` (`float`): `1`
  - Scale Z `scaleZ` (`float`): `1`
  - Radius `radius` (`float`): `0`
  - Sweep (degrees) `sweep` (`float`): `0`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrybend"></span>
#### Bend

`GeometryBend` — Bends the mesh along the chosen axis.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Axis `axis` (`string`): `"Y"`
  - Angle (degrees) `angle` (`float`): `0`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrycopytopoints"></span>
#### Copy to Points

`GeometryCopyToPoints` — Puts one copy of the geometry on each point of another geometry.

- **Inputs:** Geometry `geometry`: `Geometry`, Points `points`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Points from `pointsFrom` (`string`): `"geometry"`
  - Point Set `pointSet` (`string`): `""`
  - Stand along normals `align` (`bool`): `true`
  - Scale from `scaleFrom` (`float`): `1`
  - Scale to `scaleTo` (`float`): `1`
  - Rotation from (degrees) `rotationFrom` (`vector3`): `[0, 0, 0]`
  - Rotation to (degrees) `rotationTo` (`vector3`): `[0, 0, 0]`
  - Seed `seed` (`int`): `1`

<span id="node-geometryfill"></span>
#### Fill

`GeometryFill` — A flat surface inside the closed lines of a Point Set, with holes. Solidify gives it thickness.

- **Inputs:** None
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Lines `pointSet` (`string`): `""`
  - Holes `holes` (`string`): `"byDirection"`
  - Precision `precision` (`float`): `0.002`
  - Inner points `innerPoints` (`bool`): `false`
  - Distance `distance` (`float`): `0.05`
  - Flip faces `flipped` (`bool`): `false`

<span id="node-geometryinflate"></span>
#### Inflate

`GeometryInflate` — Pushes vertices outward along normals (negative shrinks).

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Distance `distance` (`float`): `0`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrykeeppart"></span>
#### Keep Part

`GeometryKeepPart` — Keeps the triangles of the selected part and removes the others.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - The rest instead `rest` (`bool`): `false`

<span id="node-geometrymerge"></span>
#### Merge

`GeometryMerge` — Joins up to eight geometries into one model. The pivot is the first one's.

- **Inputs:** Geometry 1 `geometry1`: `Geometry`, Geometry 2 `geometry2`: `Geometry`, Geometry 3 `geometry3`: `Geometry`, Geometry 4 `geometry4`: `Geometry`, Geometry 5 `geometry5`: `Geometry`, Geometry 6 `geometry6`: `Geometry`, Geometry 7 `geometry7`: `Geometry`, Geometry 8 `geometry8`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model

<span id="node-geometrymirror"></span>
#### Mirror

`GeometryMirror` — Mirrors geometry across the selected axis.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Axis `axis` (`string`): `"Y"`
  - Keep original `keepOriginal` (`bool`): `true`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrynoise"></span>
#### Noise

`GeometryNoise` — Adds pseudo-random noise displacement to vertices.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Axis `axis` (`string`): `"Y"`
  - Octaves (1–8) `count` (`int`): `1`
  - Seed `seed` (`int`): `1`
  - Amplitude `amplitude` (`float`): `0.1`
  - Frequency `frequency` (`float`): `2`
  - Phase `phase` (`float`): `0`
  - Speed `speed` (`float`): `1`
  - Roughness `roughness` (`float`): `0.5`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrypart"></span>
#### Part

`GeometryPart` — Selects a part. The steps after it change only this part, up to the next Part.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Select by `by` (`string`): `"box"`
  - Center `center` (`vector3`): `[0, 0.5, 0]`
  - Size `size` (`vector3`): `[10, 1, 10]`
  - Direction `direction` (`vector3`): `[0, 1, 0]`
  - Angle `angle` (`float`): `45`
  - UV from `uvFrom` (`vector2`): `[0, 0]`
  - UV to `uvTo` (`vector2`): `[1, 0.5]`
  - First `first` (`int`): `0`
  - How many `run` (`int`): `1`
  - Out of `every` (`int`): `2`
  - The rest instead `rest` (`bool`): `false`

<span id="node-geometrypointset"></span>
#### Point Set

`GeometryPointSet` — Starts from the triangles of a Point Set, for example an imported model from the Attribute Graph.

- **Inputs:** None
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Point Set `pointSet` (`string`): `""`

<span id="node-geometryresult"></span>
#### Result

`GeometryResult` — The finished model: wire a geometry to it.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** None
- **Usable in:** Procedural Model

<span id="node-geometryrevolve"></span>
#### Revolve

`GeometryRevolve` — Turns a profile around the up axis and makes one skin from it: a shock wave ring, a dome, a shield or a vase.

- **Inputs:** None
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Profile `path` (`string`): `"upright"`
  - Point Set `pointSet` (`string`): `""`
  - Height `height` (`float`): `1`
  - Inner radius `innerRadius` (`float`): `0.5`
  - Outer radius `outerRadius` (`float`): `1`
  - Radius or height `radiusOrHeight` (`float`): `0.5`
  - Radius or height along the profile `radiusCurve` (`curve`): `[{"time": 0, "value": 1, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - Profile segments `segments` (`int`): `32`
  - Segments around `sides` (`int`): `32`
  - Angle (degrees) `sweepDegrees` (`float`): `360`
  - Cap ends `capped` (`bool`): `false`
  - Flip faces `flipped` (`bool`): `false`
  - Twist (degrees) `twist` (`float`): `0`
  - Twist along the profile `twistCurve` (`curve`): `[{"time": 0, "value": 0, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - Start `start` (`float`): `0`
  - End `end` (`float`): `1`
  - Texture along the profile `textureV` (`string`): `"stretch"`
  - Length of one repeat (m) `tileLength` (`float`): `1`

<span id="node-geometryround"></span>
#### Round

`GeometryRound` — Spherizes vertices toward a rounded profile.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Blend `blend` (`float`): `0.5`
  - Radius `radius` (`float`): `0.5`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometryshape"></span>
#### Shape

`GeometryShape` — Configure base mesh shape, segments, size, and pivot. A Plane stands upright (X and Y); for a floor, turn it 90 degrees about X. Even Sphere and Even Hemisphere spread their points evenly, each place once: only the U segments count. Their texture lies on them as seen from above. A Rounded Box has its U segments on the flat part of a side and its V segments on each half of a rounded edge; Tube radius is the radius of its edges, as a share of its shortest side (0.5 = as round as can be).

- **Inputs:** None
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Shape `shape` (`string`): `"Plane"`
  - U segments `segmentsU` (`int`): `32`
  - V segments `segmentsV` (`int`): `8`
  - Size `size` (`vector3`): `[1, 1, 1]`
  - Inner radius ratio `innerRadius` (`float`): `0.6`
  - Sweep (degrees) `sweepDegrees` (`float`): `360`
  - Turns `turns` (`float`): `2`
  - Tube radius `tubeRadius` (`float`): `0.1`
  - Cap ends `capped` (`bool`): `true`
  - Pivot `pivotMode` (`string`): `"Center"`
  - Pivot position `pivot` (`vector3`): `[0, 0, 0]`
  - Source vertex index `pivotVertex` (`int`): `0`

<span id="node-geometrysolidify"></span>
#### Solidify

`GeometrySolidify` — Extrudes surface thickness into a solid shell.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Thickness `thickness` (`float`): `0.05`
  - Offset `offset` (`float`): `0`
  - Smooth below (degrees) (The side is smooth where the border turns by no more than this, and has a hard edge where it turns by more. 0: every edge is hard.) `smoothBelow` (`int`): `30`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrysubdivide"></span>
#### Subdivide

`GeometrySubdivide` — Subdivides triangles for smoother deformation.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Count `count` (`int`): `1`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrysweep"></span>
#### Sweep

`GeometrySweep` — Moves a cross-section along a path and makes one skin from it: a tornado, a tentacle, a tube or a flat trail.

- **Inputs:** None
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Path `path` (`string`): `"line"`
  - Point Set `pointSet` (`string`): `""`
  - Length or height `length` (`float`): `1`
  - Radius of the path `pathRadius` (`float`): `0.5`
  - Radius at the end `pathRadiusTo` (`float`): `0.5`
  - Turns `turns` (`float`): `2`
  - Segments `segments` (`int`): `32`
  - Section `section` (`string`): `"round"`
  - Sides `sides` (`int`): `12`
  - Opening (degrees) `sweepDegrees` (`float`): `360`
  - Cap ends `capped` (`bool`): `false`
  - Radius `radius` (`float`): `0.1`
  - Radius along the path `radiusCurve` (`curve`): `[{"time": 0, "value": 1, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - Twist (degrees) `twist` (`float`): `0`
  - Twist along the path `twistCurve` (`curve`): `[{"time": 0, "value": 0, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - Start `start` (`float`): `0`
  - End `end` (`float`): `1`
  - Texture along the path `textureV` (`string`): `"stretch"`
  - Length of one repeat (m) `tileLength` (`float`): `1`

<span id="node-geometryswirl"></span>
#### Swirl

`GeometrySwirl` — Rotates vertices in a radial swirl around the center.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Axis `axis` (`string`): `"Y"`
  - Angle (degrees) `angle` (`float`): `0`
  - Radius `radius` (`float`): `0`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrytaper"></span>
#### Taper

`GeometryTaper` — Scales cross-sections toward the tip.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Axis `axis` (`string`): `"Y"`
  - End scale `endScale` (`float`): `1`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrytransform"></span>
#### Transform

`GeometryTransform` — Translates, rotates, and scales the mesh.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Translate X `translateX` (`float`): `0`
  - Translate Y `translateY` (`float`): `0`
  - Translate Z `translateZ` (`float`): `0`
  - Rotate X `rotateX` (`float`): `0`
  - Rotate Y `rotateY` (`float`): `0`
  - Rotate Z `rotateZ` (`float`): `0`
  - Scale X `scaleX` (`float`): `1`
  - Scale Y `scaleY` (`float`): `1`
  - Scale Z `scaleZ` (`float`): `1`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrytwist"></span>
#### Twist

`GeometryTwist` — Twists vertices smoothly around the chosen axis. Speed (degrees per second) makes the twist travel along it.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Axis `axis` (`string`): `"Y"`
  - Angle (degrees) `angle` (`float`): `0`
  - Speed `speed` (`float`): `0`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-geometrywave"></span>
#### Wave

`GeometryWave` — Displaces vertices with a sine wave.

- **Inputs:** Geometry `geometry`: `Geometry`
- **Outputs:** Geometry `value`: `Geometry`
- **Usable in:** Procedural Model
- **Settings and defaults:**
  - Enabled `enabled` (`bool`): `true`
  - Animate values `animated` (`bool`): `false`
  - Axis `axis` (`string`): `"Y"`
  - Amplitude `amplitude` (`float`): `0.1`
  - Frequency `frequency` (`float`): `2`
  - Phase `phase` (`float`): `0`
  - Speed `speed` (`float`): `1`
  - Use custom modifier center `customPivot` (`bool`): `false`
  - Center X `centerX` (`float`): `0`
  - Center Y `centerY` (`float`): `0`
  - Center Z `centerZ` (`float`): `0`

<span id="node-imageabs"></span>
#### Absolute value

`ImageAbs` — Takes the sign away: -0.3 becomes 0.3.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imageadd"></span>
#### Add

`ImageAdd` — Adds two inputs (A + B).

- **Inputs:** Input A `a`: `FloatX4`, Input B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagealphamask"></span>
#### AlphaMask

`ImageAlphaMask` — Combines RGB color with a separate alpha mask.

- **Inputs:** Input A `color`: `Color`, Input B `mask`: `Float`
- **Outputs:** Value `value`: `Color`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagebreak"></span>
#### Break Vector4

`ImageBreak` — Gives each channel as a pin of its own, in all colours.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** X `value`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Also found by:** `Split`

<span id="node-imagecamerafade"></span>
#### Camera Fade

`ImageCameraFade` — 0 closer to the camera than the fade start, rising to 1 over the fade length. Multiply alpha by it so particles vanish before they touch the camera.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Fade start (m) `fadeStart` (`float`): `0.2`
  - Fade length (m) `fadeLength` (`float`): `0.5`

<span id="node-imagechannel"></span>
#### Channel / Break to Scalar

`ImageChannel` — Extracts a single R/G/B/A component.

- **Inputs:** Input A `a`: `FloatX4`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Component `channel` (`int`): `0`

<span id="node-imagechecker"></span>
#### Checker

`ImageChecker` — Generates a checkerboard pattern.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Repeat U `repeatU` (`float`): `8`
  - Repeat V `repeatV` (`float`): `8`

<span id="node-imageclamp"></span>
#### Clamp

`ImageClamp` — Keeps every channel between Min and Max.

- **Inputs:** Value `a`: `FloatX4`, Min `b`: `FloatX4`, Max `c`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Min `b` (`float`): `0.0`
  - Max `c` (`float`): `1.0`

<span id="node-imagecolorramp"></span>
#### ColorRamp

`ImageColorRamp` — Maps grayscale values to a color gradient.

- **Inputs:** Input A `a`: `Float`
- **Outputs:** Value `value`: `Color`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Keys `keys` (`colorKeys`): `[]`
  - Start red `startRed` (`float`): `0`
  - Start green `startGreen` (`float`): `0`
  - Start blue `startBlue` (`float`): `0`
  - Start alpha `startAlpha` (`float`): `0`
  - End red `endRed` (`float`): `1`
  - End green `endGreen` (`float`): `1`
  - End blue `endBlue` (`float`): `1`
  - End alpha `endAlpha` (`float`): `1`
  - Lower edge `lower` (`float`): `0`
  - Upper edge `upper` (`float`): `1`

<span id="node-imagecomposevector2"></span>
#### Compose Vector2

`ImageComposeVector2` — Packs two scalars into a Vector2.

- **Inputs:** X (U) `x`: `Float`, Y (V) `y`: `Float`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagecomposevector3"></span>
#### Compose Vector3

`ImageComposeVector3` — Packs three scalars into a Vector3.

- **Inputs:** X (U) `x`: `Float`, Y (V) `y`: `Float`, Z (B) `z`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagecomposevector4"></span>
#### Compose Vector4

`ImageComposeVector4` — Packs four scalars into a Vector4.

- **Inputs:** X (U) `x`: `Float`, Y (V) `y`: `Float`, Z (B) `z`: `Float`, W (A) `w`: `Float`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imageconstant"></span>
#### Constant

`ImageConstant` — Outputs a constant color or scalar value.

- **Inputs:** None
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Red `red` (`float`): `1`
  - Green `green` (`float`): `1`
  - Blue `blue` (`float`): `1`
  - Alpha `alpha` (`float`): `1`

<span id="node-imagecos"></span>
#### Cos

`ImageCos` — The cosine of an angle in radians: a wave from 1 to -1 that repeats every 6.283.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagecross"></span>
#### CrossVector3

`ImageCross` — The direction at a right angle to two others, from X, Y and Z. W is 1. Products above 65,504 are limited.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagecurlnoise"></span>
#### Curl Noise

`ImageCurlNoise` — A swirling flow that never piles up, as red (across) and green (up). 0.5 stands still. Use it as the map of Displace with Read map as: Vector. It tiles.

- **Inputs:** UV `uv`: `FloatX2`, Seed `extraSeed`: `Float`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Scale `scaleU` (`int`): `4`
  - Stretch `stretch` (`bool`): `false`
  - Scale up `scaleV` (`int`): `4`
  - Octaves `octaves` (`int`): `4`
  - Gain `gain` (`float`): `0.5`
  - Seed `seed` (`int`): `1`
  - Turns across `turnsU` (`int`): `0`
  - Turns up `turnsV` (`int`): `0`
  - Scroll seconds `seconds` (`float`): `10`

<span id="node-imagecurve"></span>
#### Curve

`ImageCurve` — Sends each channel through a curve that you draw. The input goes from 0 to 1. Outside 0 to 1 says what a value below 0 or above 1 gives: the value of that end, or the curve again.

- **Inputs:** Input (0 to 1; what is outside: see Outside 0 to 1) `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Curve `curve` (`curve`): `[{"time": 0, "value": 0, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - Outside 0 to 1 `outside` (`string`): `"hold"`

<span id="node-imagedepthfade"></span>
#### Depth Fade (soft particle)

`ImageDepthFade` — 0 where the scene is right behind the pixel, rising to 1 at the fade distance. Multiply alpha by it to soften where smoke meets the ground. 1 where the engine has no scene depth.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Material
- **Needs from the engine:** Soft particles (Depth Fade) ([what each renderer can draw](engine-differences.md#renderers))
- **Settings and defaults:**
  - Fade distance (m) `fadeDistance` (`float`): `0.5`

<span id="node-imagedisplace"></span>
#### Displace

`ImageDisplace` — Moves a picture by another picture, the map. 0.5 in the map does not move it. Without a picture it gives the moved UV.

- **Inputs:** Picture `picture`: `FloatX4`, Map `map`: `FloatX4`, Mask `mask`: `Float`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Strength `strength` (`float`): `0.1`
  - Read map as `readMapAs` (`string`): `"amount"`
  - Direction (degrees) `direction` (`float`): `0`

<span id="node-imagedistancetolines"></span>
#### Distance to Lines

`ImageDistanceToLines` — How far a pixel is from the edge of a drawn line: 0 on the edge, positive inside, negative outside, in widths of the picture. A core, a rim, an ink line and the light around it are bands of this one number, for example with a Color Ramp. Strips are runs of points, each with its place, its width and its light fall (how much faster the distance grows outside). Up to four sets have a distance each. It runs only when the texture is computed, and drawing costs one texture read. Keep this texture still: without time and wired values it is computed once and shared by all effects that play. Move, colour or fade it in the material that reads it.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Distance `value`: `Float`, Distance of set 1 `distance1`: `Float`, Distance of set 2 `distance2`: `Float`, Distance of set 3 `distance3`: `Float`, All four distances `all`: `FloatX4`
- **Usable in:** Procedural Texture
- **Settings and defaults:**
  - Lines from `linesFrom` (`string`): `"drawn"`
  - Point Set `pointSet` (`string`): `""`
  - Seen from `seenFrom` (`string`): `"front"`
  - Margin `margin` (`float`): `0.15`
  - Width `width` (`float`): `0.01`
  - Strips `strips` (`lineStrips`): `[{"points": [[0.3, 0.05, 0.06], [0.56, 0.42, 0.045], [0.42, 0.5, 0.04], [0.66, 0.95, 0]]}]`
  - Corners `corners` (`string`): `"sharp"`
  - Reach `reach` (`float`): `0.12`

<span id="node-imagedistortionring"></span>
#### Distortion Ring

`ImageDistortionRing` — Generates shockwave ring distortion offsets.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Radius `radius` (`float`): `0.65`
  - Width `width` (`float`): `0.25`
  - Strength `strength` (`float`): `0.03`

<span id="node-imagedivide"></span>
#### Divide

`ImageDivide` — Divides input A by input B. Where B is 0 the result is 0.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - B `b` (`float`): `1.0`

<span id="node-imagedot"></span>
#### Dot product

`ImageDot` — Multiplies the channels in pairs and adds the products. For two directions of length 1 it is 1 where they agree, 0 at a right angle and -1 where they are opposite. Products above 65,504 are limited.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Channels used `components` (`string`): `"2"`

<span id="node-imageexposurecompensation"></span>
#### Exposure Compensation

`ImageExposureCompensation` — Takes the camera's exposure out of a colour; the opacity stays. 0: it follows the exposure, as a campfire does. 1: it looks the same at every exposure, as magic fire may. Put it last, before the output. Unreal: the view's exposure. Unity: Post Exposure of Color Adjustments (URP). Godot: no change, because the camera's exposure does not reach these materials.

- **Inputs:** Input A `a`: `Color`
- **Outputs:** Value `value`: `Color`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Exposure compensation (0-1) `exposureCompensation` (`float`): `0`

<span id="node-imageflipbookuv"></span>
#### Flipbook UV

`ImageFlipbookUV` — Computes flipbook cell UV coordinates.

- **Inputs:** UV `uv`: `FloatX2`, Phase (frame) `phase`: `Float`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Columns `columns` (`int`): `1`
  - Rows `rows` (`int`): `1`
  - Loop `loop` (`int`): `1`
  - StartFrame `startFrame` (`int`): `0`

<span id="node-imagefraction"></span>
#### Fraction

`ImageFraction` — The part after the decimal point. It starts again at 0 at every whole number, so a scaled UV repeats.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Also found by:** `Fract`, `Frac`

<span id="node-imagefresnel"></span>
#### Fresnel

`ImageFresnel` — A glow at the rim of a surface, for shields, bubbles, ghosts and glass. 0 where the surface faces the camera, 1 where it is seen from the side; Exponent makes the rim thinner, and Glow Middle turns it round. Both sides of a surface give the same. It needs a round surface: a sprite that faces the camera or a flat ribbon is 0 nearly everywhere. The picture shows a ball. Colour it with a Color Ramp, or multiply the opacity by it.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Glow `glow` (`string`): `"rim"`
  - Exponent `exponent` (`float`): `3`
  - Normal `normal` (`string`): `"bent"`

<span id="node-imageinvert"></span>
#### Invert

`ImageInvert` — Inverts values (1 - A).

- **Inputs:** Input A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagelastpicture"></span>
#### Last Picture

`ImageLastPicture` — The picture of the step before, in a texture that has Repeat turned on at its Result. In Next it reads one whole cell: this one, or the one so many Cells right and Cells up. With the six-fold mirror the second direction is 60 degrees from the first. In the rest of the graph it reads the finished picture at the UV. Value has all four channels, X to W have one each. Number tells which of several pictures is being made, for example as the Seed of a noise in Start; the input Picture number chooses one of them when they are finished.

- **Inputs:** UV `uv`: `FloatX2`, Picture number `picture`: `Float`
- **Outputs:** Value `value`: `FloatX4`, X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`, Number `number`: `Float`
- **Usable in:** Procedural Texture
- **Settings and defaults:**
  - Cells right `cellsRight` (`int`): `0`
  - Cells up `cellsUp` (`int`): `0`
  - Between cells `betweenCells` (`string`): `"blend"`

<span id="node-imagelength"></span>
#### Length

`ImageLength` — The length of a vector. For X and Y it is the distance from 0, 0. The result is limited to 65,504.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Channels used `components` (`string`): `"2"`

<span id="node-imagelerp"></span>
#### Lerp

`ImageLerp` — Linearly interpolates between A and B.

- **Inputs:** Input A `a`: `FloatX4`, Input B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Blend `blend` (`float`): `0.5`

<span id="node-imagelinear"></span>
#### Linear

`ImageLinear` — Generates a directional linear gradient.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Direction U `directionU` (`float`): `1`
  - Direction V `directionV` (`float`): `0`
  - Offset `offset` (`float`): `0`

<span id="node-imagelodfade"></span>
#### LOD Fade

`ImageLodFade` — This draw's LOD transition in the view it is drawn in, as three channels: fade (1 fully shown; rises from 0 coming in, falls to 0 going out), progress (0 to 1 through the window, 1 outside) and direction (+1 in, -1 out, 0 not switching). Read one with Channel and multiply your alpha by the fade. A draw whose material reads it keeps drawing through the transition window of the LOD settings. The preview shows 1, 1, 0.

- **Inputs:** None
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Material

<span id="node-imagemask"></span>
#### Mask Vector4

`ImageMask` — Puts the channels in another order. Each channel reads the one you name: yxzw swaps X and Y.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Also found by:** `Swizzle`
- **Settings and defaults:**
  - Channels (x, y, z, w) `channels` (`string`): `"xyzw"`

<span id="node-imagemax"></span>
#### Max

`ImageMax` — Takes the maximum of two inputs.

- **Inputs:** Input A `a`: `FloatX4`, Input B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagemin"></span>
#### Min

`ImageMin` — Takes the minimum of two inputs.

- **Inputs:** Input A `a`: `FloatX4`, Input B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagemultiply"></span>
#### Multiply

`ImageMultiply` — Multiplies two inputs (A * B).

- **Inputs:** Input A `a`: `FloatX4`, Input B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagenoise"></span>
#### Noise

`ImageNoise` — A noise that always tiles, 0 to 1. Choose its kind from the list of pictures: Perlin, Simplex, Worley, Voronoi, fBm, Turbulence, Ridged, Gabor, blue noise and more. Voronoi borders and Worley F1 are dark at the border or the point and bright away from it; for bright lines, invert the picture. Scale is the number of cells across, a whole number.

- **Inputs:** UV `uv`: `FloatX2`, Seed `extraSeed`: `Float`
- **Outputs:** Value `value`: `Float`, Cell value `cellValue`: `Float`, Center `center`: `FloatX2`, Cell UV `cellUv`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Noise kind `noise` (`string`): `"perlin"` — Options: White `white` / Value `value` / Perlin `perlin` / Simplex `simplex` / Worley F1 `worleyF1` / Worley F2 `worleyF2` / Worley F2 − F1 `worleyF2MinusF1` / Voronoi cells `voronoiCells` / Voronoi borders `voronoiBorders` / fBm `fbm` / Turbulence `turbulence` / Ridged `ridged` / Gabor `gabor` / Blue `blue`
  - Scale `scaleU` (`int`): `4`
  - Stretch `stretch` (`bool`): `false`
  - Scale up `scaleV` (`int`): `4`
  - Octaves `octaves` (`int`): `4`
  - Gain `gain` (`float`): `0.5`
  - Distance `noiseDistance` (`NoiseDistance`): Euclidean (round) (0) — Options: Euclidean (round) / Manhattan (diamonds) / Chebyshev (squares)
  - Angle (degrees) `angle` (`float`): `0`
  - Waves in a cell `frequency` (`float`): `2`
  - Spread (degrees) `spread` (`float`): `0`
  - Seed `seed` (`int`): `1`
  - Turns across `turnsU` (`int`): `0`
  - Turns up `turnsV` (`int`): `0`
  - Scroll seconds `seconds` (`float`): `10`

<span id="node-imagenormalize"></span>
#### Normalize

`ImageNormalize` — Gives a vector the length 1 and keeps its direction. A vector of length 0 stays 0, and so does one shorter than about 1e-18. Channels that are not used become 0, and W becomes 1.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Channels used `components` (`string`): `"2"`

<span id="node-imagenormalmap"></span>
#### Normal Map

`ImageNormalMap` — Derives a tangent-space normal map from height.

- **Inputs:** Input A `height`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Strength `strength` (`float`): `2`
  - Sample step `step` (`float`): `0.005`
  - Flip Y (0 or 1) `flipY` (`float`): `0`

<span id="node-imageoutput"></span>
#### Output

`ImageOutput` — Combines final color and alpha for output.

- **Inputs:** Input A `a`: `Color`
- **Outputs:** Value `value`: `Color`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imageparticleage"></span>
#### Particle Age

`ImageParticleAge` — Reads particle age in seconds.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Material

<span id="node-imageparticlecolor"></span>
#### Particle Color

`ImageParticleColor` — The colour this draw has after its Render Graph: the particle's own colour, unless the Render Graph changes it.

- **Inputs:** None
- **Outputs:** Value `value`: `Color`
- **Usable in:** Procedural Material

<span id="node-imageparticlelife"></span>
#### Particle Life

`ImageParticleLife` — Reads particle lifetime in seconds.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Material

<span id="node-imageparticlenormalizedage"></span>
#### Particle Normalized Age

`ImageParticleNormalizedAge` — Reads particle normalized age (0-1).

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Material

<span id="node-imageparticleparam"></span>
#### Particle Param

`ImageParticleParam` — Reads a particle value that the renderer card links to this name. Without a link a GPU card takes the attribute with the same name.

- **Inputs:** None
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Parameter name `parameterName` (`string`): `"Parameter"`
  - Value type `parameterWidth` (`int`): `1`

<span id="node-imageparticleseed"></span>
#### Particle Seed

`ImageParticleSeed` — Reads per-particle random seed.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Material

<span id="node-imagepixelsize"></span>
#### Pixel Size

`ImagePixelSize` — How large a pixel is in the UV, X across and Y up: 0.01 when the picture is 100 pixels wide on the screen. It gets larger the farther away the picture is. For detail that goes away at small sizes. In a texture: 1 divided by its resolution.

- **Inputs:** None
- **Outputs:** Value `value`: `FloatX2`, X `x`: `Float`, Y `y`: `Float`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagepolaruv"></span>
#### Polar UV

`ImagePolarUV` — The angle around a center (0 to 1 for a whole turn, clockwise from above) and the distance from it, as a UV. Patterns after it become rays, rings and swirls. Whole numbers across meet at the seam.

- **Inputs:** UV `uv`: `FloatX2`, Center `center`: `FloatX2`
- **Outputs:** Polar UV `value`: `FloatX2`, Angle `angle`: `Float`, Distance `distance`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Surface `surface` (`string`): `"flat"`
  - Center U `centerU` (`float`): `0.5`
  - Center V `centerV` (`float`): `0.5`
  - Distance scale `scale` (`float`): `2`
  - Start angle (degrees) `angle` (`float`): `0`

<span id="node-imagepower"></span>
#### Power

`ImagePower` — Raises input A to the power of B.

- **Inputs:** Input A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Exponent `power` (`float`): `2`

<span id="node-imageradial"></span>
#### Radial

`ImageRadial` — Generates a radial falloff gradient from center.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Center U `centerU` (`float`): `0.5`
  - Center V `centerV` (`float`): `0.5`
  - Scale `scale` (`float`): `2`

<span id="node-imageremap"></span>
#### Remap

`ImageRemap` — Moves a range of numbers to another one. The lower end of the first becomes the lower end of the second, and so on. Numbers outside are not limited; put a Clamp after it for that. A first range without width gives the lower end of the second.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Also found by:** `Map Range`
- **Settings and defaults:**
  - From: lower `inLower` (`float`): `0.0`
  - From: upper `inUpper` (`float`): `1.0`
  - To: lower `outLower` (`float`): `0.0`
  - To: upper `outUpper` (`float`): `1.0`

<span id="node-imageresult"></span>
#### Result

`ImageResult` — The result of the image graph: wire a colour to Color, or turn on separate channels and wire or set R, G, B and A. Normal, in a material, is where its surface seems to face: Fresnel and Surface Normal see it. It changes the look only; particles that leave the model follow the model's own normals. Repeat, in a texture, runs the graph again and again over its own picture: Start is the picture before the first step, and Next is one step.

- **Inputs:** Output `color`: `Color`, R `r`: `FloatX4`, G `g`: `FloatX4`, B `b`: `FloatX4`, A `a`: `FloatX4`, Normal `normal`: `FloatX3`, Start `start`: `FloatX4`, Next `next`: `FloatX4`
- **Outputs:** None
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Repeat `repeat` (`bool`): `false`
  - Steps `repeatSteps` (`int`): `100`
  - Cells `repeatCells` (`int`): `128`
  - Mirror `repeatMirror` (`string`): `"none"`
  - Around the picture `repeatOutside` (`string`): `"repeats"`
  - Pictures `repeatPictures` (`int`): `1`
  - Normal is `normalIs` (`string`): `"picture"`
  - Map R, G, B, A separately (render targets) `channels` (`bool`): `false`
  - R: channel (0 = X/R to 3 = W/A) `rComponent` (`int`): `0`
  - R: value without a wire `rConstant` (`float`): `0`
  - G: channel (0 = X/R to 3 = W/A) `gComponent` (`int`): `1`
  - G: value without a wire `gConstant` (`float`): `0`
  - B: channel (0 = X/R to 3 = W/A) `bComponent` (`int`): `2`
  - B: value without a wire `bConstant` (`float`): `0`
  - A: channel (0 = X/R to 3 = W/A) `aComponent` (`int`): `3`
  - A: value without a wire `aConstant` (`float`): `0`

<span id="node-imagering"></span>
#### Ring

`ImageRing` — Generates a ring mask with configurable radius and thickness.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Center U `centerU` (`float`): `0.5`
  - Center V `centerV` (`float`): `0.5`
  - Radius `radius` (`float`): `0.35`
  - Width `width` (`float`): `0.05`
  - Softness `softness` (`float`): `0.02`

<span id="node-imagesaturate"></span>
#### Saturate

`ImageSaturate` — Clamps values to the 0-1 range.

- **Inputs:** Input A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagescrolluv"></span>
#### Scroll UV

`ImageScrollUV` — Moves the UV by whole turns in a number of seconds, so a picture that tiles ends as it began. Put it before a picture; Noise has its own Scroll.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Turns across `turnsU` (`int`): `0`
  - Turns up `turnsV` (`int`): `1`
  - Seconds `seconds` (`float`): `10`

<span id="node-imageshape"></span>
#### Shape

`ImageShape` — One polygon or star, filled or as an outline. Distance is 0 at the edge and 1 in the middle, as with Tiles, and negative outside. A polygon stands on a flat side; a star has a tip above.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Shape `value`: `Float`, Outline `outline`: `Float`, Distance `distance`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Shape `shape` (`string`): `"polygon"` — Options: Polygon `polygon` / Star `star`
  - Corners `corners` (`int`): `5`
  - Size `size` (`float`): `0.4`
  - Rotation (degrees) `angle` (`float`): `0`
  - Inner radius `dent` (`float`): `0.45`
  - Roundness `roundness` (`float`): `0`
  - Softness `softness` (`float`): `0`
  - Line width `lineWidth` (`float`): `0.08`
  - Center U `centerU` (`float`): `0.5`
  - Center V `centerV` (`float`): `0.5`

<span id="node-imagesin"></span>
#### Sin

`ImageSin` — The sine of an angle in radians: a wave from -1 to 1 that repeats every 6.283.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagesmoothstep"></span>
#### Smoothstep

`ImageSmoothstep` — Applies smooth Hermite thresholding between 0 and 1.

- **Inputs:** Input A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Lower edge `lower` (`float`): `0`
  - Upper edge `upper` (`float`): `1`

<span id="node-imagespriteflipbook"></span>
#### Sprite Flipbook

`ImageSpriteFlipbook` — Samples and crossfades sprite flipbook cells.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Color`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Texture slot (0–31) `textureSlot` (`int`): `0`

<span id="node-imagespriteflipbookuv"></span>
#### Sprite Flipbook UV

`ImageSpriteFlipbookUV` — Reads current or next sprite cell UV.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Cell `spriteCell` (`int`): `0`

<span id="node-imagespritetime"></span>
#### Sprite Time

`ImageSpriteTime` — Reads sprite playback phase, frame, or blend.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Value `spriteValue` (`int`): `0`

<span id="node-imagestep"></span>
#### Step

`ImageStep` — 0 below Edge, and 1 at Edge and above: a hard border.

- **Inputs:** Value `a`: `FloatX4`, Edge `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Edge `b` (`float`): `0.0`

<span id="node-imagestripes"></span>
#### Stripes

`ImageStripes` — Generates repeating stripe bands.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Frequency U `frequencyU` (`float`): `8`
  - Frequency V `frequencyV` (`float`): `0`
  - Phase `phase` (`float`): `0`

<span id="node-imagesubtract"></span>
#### Subtract

`ImageSubtract` — Subtracts input B from A (A - B).

- **Inputs:** Input A `a`: `FloatX4`, Input B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagesurfacenormal"></span>
#### Surface Normal

`ImageSurfaceNormal` — The direction in which the surface faces, each axis -1 to 1. Space World: X right, Y up, Z forward in the world. Space Camera: X right and Y up in the picture, Z towards the viewer. For light that you paint yourself: a Dot with a direction is bright on that side. Turned to the side that one sees. 0 where there is no surface.

- **Inputs:** None
- **Outputs:** Value `value`: `FloatX3`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Space `space` (`string`): `"world"`
  - Normal `normal` (`string`): `"bent"`

<span id="node-imagetexturesample"></span>
#### TextureSample

`ImageTextureSample` — Samples an engine or connected texture slot.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `Color`
- **Usable in:** Procedural Material
- **Settings and defaults:**
  - Texture slot (0–31) `textureSlot` (`int`): `0`

<span id="node-imagetiles"></span>
#### Tiles

`ImageTiles` — Hexagons, bricks, triangles or rhombuses that always tile. Line draws their edges. Distance is 0 at the edge and 1 in the middle of a tile. Cell value is a random number for each tile, Center is the UV of its middle, and Cell UV goes from 0 to 1 inside it.

- **Inputs:** UV `uv`: `FloatX2`, Seed `extraSeed`: `Float`
- **Outputs:** Line `value`: `Float`, Distance `distance`: `Float`, Cell value `cellValue`: `Float`, Center `center`: `FloatX2`, Cell UV `cellUv`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Tiles `tiles` (`string`): `"hexagons"` — Options: Hexagons `hexagons` / Bricks `bricks` / Triangles `triangles` / Rhombuses `rhombuses` / Hexagons on a sphere `sphere`
  - Tiles in a row `scaleU` (`int`): `8`
  - Choose the rows `stretch` (`bool`): `false`
  - Rows `scaleV` (`int`): `8`
  - Row shift `rowShift` (`float`): `0.5`
  - Rows run `tileRows` (`TileRows`): Across (0) — Options: Across / Up
  - Line width `lineWidth` (`float`): `0.08`
  - Softness `softness` (`float`): `0.04`
  - Seed `seed` (`int`): `1`

<span id="node-imagetime"></span>
#### Time

`ImageTime` — Outputs elapsed effect time in seconds.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagetransformuv"></span>
#### TransformUV

`ImageTransformUV` — Offsets, rotates, and scales UV coordinates.

- **Inputs:** UV `uv`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Scale U `scaleU` (`float`): `1`
  - Scale V `scaleV` (`float`): `1`
  - Offset U `offsetU` (`float`): `0`
  - Offset V `offsetV` (`float`): `0`
  - Angle (degrees) `angle` (`float`): `0`
  - Center U `centerU` (`float`): `0.5`
  - Center V `centerV` (`float`): `0.5`

<span id="node-imageuv"></span>
#### UV

`ImageUV` — Generates normalized 0-1 texture coordinates.

- **Inputs:** None
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material

<span id="node-imagewarpuv"></span>
#### WarpUV

`ImageWarpUV` — Distorts UV coordinates using an input offset.

- **Inputs:** UV `uv`: `FloatX2`, Offset `offset`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Usable in:** Procedural Texture, Procedural Material
- **Settings and defaults:**
  - Amplitude `amplitude` (`float`): `0.1`
  - Neutral value `center` (`float`): `0.5`

<span id="node-proceduralmaterial"></span>
#### Procedural Material

`ProceduralMaterial` — Combine procedural textures, color and opacity. Connect to Model Draw together with a Procedural Model.

- **Inputs:** Texture 0 `texture0`: `ProceduralTexture`, Texture 1 `texture1`: `ProceduralTexture`, Texture 2 `texture2`: `ProceduralTexture`, Texture 3 `texture3`: `ProceduralTexture`
- **Outputs:** Output `value`: `Material`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage
- **Needs from the engine:** Procedural Material ([what each renderer can draw](engine-differences.md#renderers))

<span id="node-proceduralmodel"></span>
#### Procedural Model

`ProceduralModel` — Choose a shape, stack modifiers and set its pivot. Double-click to edit the Flow, then connect to Model Draw.

- **Inputs:** None
- **Outputs:** Output `value`: `Model`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, Attribute

<span id="node-proceduraltexture"></span>
#### Procedural Texture

`ProceduralTexture` — Build a texture with noise, gradients and masks. Double-click to edit the Flow. Identical static outputs are shared across effects.

- **Inputs:** None
- **Outputs:** Output `value`: `ProceduralTexture`
- **Usable in:** Effect Graph, Spawnable Group, Emission, CPU stage, Point Attributes
- **Needs from the engine:** Procedural Texture that stays the same ([what each renderer can draw](engine-differences.md#renderers))

### Render Graph {#family-group-render-graph}

<span id="node-rendercamerawrap"></span>
#### Camera Wrap

`RenderCameraWrap` — Draws particles inside a box that travels with the camera (rain, snow, dust). Each Position is wrapped by the Box size around the camera position plus Box centre, so a particle that leaves one face comes back at the opposite face and the box looks endless; the particles keep their place in the world while the camera moves. Only the drawn position changes: simulation, collision and World Fields still see the simulated position. Edge Fade is 1 inside the box and falls to 0 over Edge Fade metres at its faces; multiply your opacity by it to hide the wrap. The box follows the camera's position only, never its rotation. Use Camera bounds (or Auto on CPU) on this renderer. Unconnected Position reads the particle.

- **Inputs:** Position `position`: `FloatX3`
- **Outputs:** Position `position`: `FloatX3`, Edge Fade `fade`: `Float`
- **Usable in:** CPU Render Graph, GPU Render Graph
- **Settings and defaults:**
  - Box size (m) `size` (`vector3`): `[20, 20, 20]`
  - Box centre from the camera (m) `center` (`vector3`): `[0, 0, 0]`
  - Edge fade (m) `fade` (`float`): `1`

<span id="node-rendercontext"></span>
#### Render Context

`RenderContext` — The renderer's draw transform from simulation space to world effect space.

- **Inputs:** None
- **Outputs:** Draw Matrix `drawMatrix`: `Matrix3x4`
- **Usable in:** CPU Render Graph, GPU Render Graph

<span id="node-renderfacing"></span>
#### Facing

`RenderFacing` — A sprite's Right and Up for the view being drawn. Camera faces the camera (the view's Right and Up). Velocity and Axis keep Up along the particle's Velocity or a fixed Axis and turn Right toward the viewer, so the sprite stretches along that direction; when the direction is zero or points at the viewer, it falls back to Camera. Target faces a point as if a camera stood there (world Y is up; a target straight above or below the particle, or at it, falls back to Camera). Unconnected Position and Velocity read the particle.

- **Inputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Axis `axis`: `FloatX3`, Target `target`: `FloatX3`
- **Outputs:** Right `right`: `FloatX3`, Up `up`: `FloatX3`
- **Usable in:** CPU Render Graph, GPU Render Graph
- **Settings and defaults:**
  - Facing `mode` (`RenderFacingMode`): Camera (0) — Options: Camera / Velocity / Axis / Target
  - Axis `axis` (`vector3`): `[0, 1, 0]`
  - Target `target` (`vector3`): `[0, 0, 0]`

<span id="node-renderorientaxes"></span>
#### Orient Axes

`RenderOrientAxes` — A model's X, Y and Z axes = Matrix x Orientation: the quaternion (x, y, z, w) turns the unit axes, then the Matrix (for example the Draw Matrix of Render Context) carries them into the world, with its scale. Unconnected Matrix is the identity. The default model graph uses the Draw Matrix and the particle's Orientation.

- **Inputs:** Matrix `matrix`: `Matrix`, Orientation `orientation`: `FloatX4`
- **Outputs:** X Axis `xAxis`: `FloatX3`, Y Axis `yAxis`: `FloatX3`, Z Axis `zAxis`: `FloatX3`
- **Usable in:** CPU Render Graph, GPU Render Graph
- **Settings and defaults:**
  - Orientation `orientation` (`vector4`): `[0, 0, 0, 1]`

<span id="node-renderoutput"></span>
#### Render Output

`RenderOutput` — The values this renderer draws. Its pins come from the renderer's Render Graph contract; unconnected pins use the stated default.

- **Inputs:** None
- **Outputs:** None
- **Usable in:** CPU Render Graph, GPU Render Graph, Custom Topology, Point Attributes, Motion graph of the preview
- **Settings and defaults:**
  - Point attributes (Name:Type, …) `pointAttributes` (`string`): `""`
  - Material parameters (owner.params/Name, …) `materialParameters` (`string`): `""`

<span id="node-renderparticle"></span>
#### Render Particle

`RenderParticle` — Read-only attributes of the particle being drawn. Position and Velocity are in world effect space; Size includes the draw scale. Rotation is the particle's roll in radians and Orientation its quaternion (x, y, z, w) in simulation space; a particle that never sets them reads 0 and the identity. Tangent (ribbon Render Graphs only) is the ribbon point's unit direction along its strip. Drawing never changes simulation attributes.

- **Inputs:** None
- **Outputs:** Position `position`: `FloatX3`, Local Position `localPosition`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Age `age`: `Float`, Life `life`: `Float`, Normalized Age `normalizedAge`: `Float`, ID `id`: `Float`, Seed `seed`: `Float`, Rotation `rotation`: `Float`, Orientation `orientation`: `FloatX4`, Tangent `tangent`: `FloatX3`
- **Usable in:** CPU Render Graph, GPU Render Graph

<span id="node-renderparticlecustom"></span>
#### Render Particle Custom

`RenderParticleCustom` — Reads a custom attribute of the particle for drawing. Choose it by name; Value has the type of the attribute (a Bool is 1 or 0).

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Usable in:** CPU Render Graph, GPU Render Graph
- **Settings and defaults:**
  - Attribute `attribute` (`string`): `""`

<span id="node-renderribbonfacing"></span>
#### Ribbon Facing

`RenderRibbonFacing` — A ribbon's surface Normal at each strip point, for the Ribbon Render Output's Normal. It keeps the strip's Tangent and turns the ribbon's face toward the Camera (the drawing view's position; -Forward under an orthographic view), a Target position, or a Fixed axis (Axis (0, 1, 0) lays the ribbon flat along the ground): the direction is projected onto the plane perpendicular to the Tangent. Twist (radians) then turns the Normal around the Tangent. When the direction is parallel to the Tangent, the point keeps the previous point's width direction; a zero direction falls back to the Ribbon renderer's own facing. Width Direction is Tangent x Normal. Only Ribbon renderers' Render Graphs can use it; unconnected Position and Tangent read the ribbon point.

- **Inputs:** Position `position`: `FloatX3`, Tangent `tangent`: `FloatX3`, Target `target`: `FloatX3`, Axis `axis`: `FloatX3`, Twist `twist`: `Float`
- **Outputs:** Normal `normal`: `FloatX3`, Width Direction `side`: `FloatX3`
- **Usable in:** CPU Render Graph, GPU Render Graph
- **Settings and defaults:**
  - Face `mode` (`RibbonFacingMode`): Camera (0) — Options: Camera / Target position / Fixed axis
  - Target `target` (`vector3`): `[0, 0, 0]`
  - Axis `axis` (`vector3`): `[0, 1, 0]`
  - Twist `twist` (`float`): `0`

<span id="node-renderrollaxes"></span>
#### Roll Axes

`RenderRollAxes` — Rolls a sprite's Right and Up by Angle in radians: Right turns toward Up. The default sprite graph rolls by the particle's Rotation.

- **Inputs:** Right `right`: `FloatX3`, Up `up`: `FloatX3`, Angle `angle`: `Float`
- **Outputs:** Right `right`: `FloatX3`, Up `up`: `FloatX3`
- **Usable in:** CPU Render Graph, GPU Render Graph
- **Settings and defaults:**
  - Right `right` (`vector3`): `[1, 0, 0]`
  - Up `up` (`vector3`): `[0, 1, 0]`
  - Angle `angle` (`float`): `0`

<span id="node-renderview"></span>
#### Render View

`RenderView` — The camera of the view being drawn, as a world Matrix in effect space (columns: Right, Up, Forward, Position). Evaluated once per view; use Matrix Axes to get its axes and position. Projection is (mode 0 perspective / 1 orthographic, vertical field of view in radians or orthographic height in metres, aspect = width / height, near in metres).

- **Inputs:** None
- **Outputs:** View Matrix `matrix`: `Matrix4x4`, Projection `projection`: `FloatX4`
- **Usable in:** CPU Render Graph, GPU Render Graph

### Topology {#family-group-topology}

<span id="node-topologychain"></span>
#### Chain

`TopologyChain` — Joins the live particles in the order they were born, like a string of beads. Points per line makes many lines of the same length of them. Break longer than splits the line where neighbours are farther apart (0 never splits). Use with a CPU particle system or a Field that remembers as the Source (a Field joins in capture order). On a Point Set it makes one line through all strips and all Point Sources; Point Order draws them apart.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Points per line (0 one line) `pointsPerLine` (`int`): `0`
  - Break longer than (0 never) `maxSegment` (`float`): `0`
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`

<span id="node-topologycustom"></span>
#### Custom Topology

`TopologyCustom` — Connects points with your own rule. Edit Graph opens a graph that runs once for every point and outputs Link To (the index of the point to connect to, -1 for none), Width and Color.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Wrap Link To around `wrap` (`bool`): `false`

<span id="node-topologyfilter"></span>
#### Filter

`TopologyFilter` — Removes segments longer than a length from the topology above it.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Drop segments longer than `maxLength` (`float`): `100`

<span id="node-topologyinterpolate"></span>
#### Interpolate

`TopologyInterpolate` — Puts points between the points of the lines above it: every link becomes Pieces per link pieces. Catmull-Rom goes through every point, B-spline is softer and passes near them, Linear keeps the shape. The new points are points like the others: the ribbon's Render Graph can move them, and Topology Points and a Derived Field see them. Put a Filter above it.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Curve `curve` (`TopologyCurve`): Catmull-Rom (0) — Options: Catmull-Rom / B-spline / Linear
  - Pieces per link (2-64) `pieces` (`int`): `4`

<span id="node-topologymerge"></span>
#### Merge

`TopologyMerge` — Draws two topologies as one: connect each into A and B.

- **Inputs:** A `a`: `Topology`, B `b`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology

<span id="node-topologyoutput"></span>
#### Topology Output

`TopologyOutput` — Names a topology. A Ribbon renderer draws it when you pick this name (in the Effect Graph: Add Node ▸ Topology ▸ ◆ name adds a Direct Draw with a Direct Ribbon Renderer). Example: Source "Sword" → Topology Output "Trail".

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `TopologyOutput`
- **Usable in:** Topology
- **Settings and defaults:**
  - Topology name `name` (`string`): `"Trail"`

<span id="node-topologypointorder"></span>
#### Point Order

`TopologyPointOrder` — Joins the points of a Point Set in the set's own order (set it with Sort Points in the Attribute Graph), one strip for each strip Sort Points made. A point at the same place as the one before it (the seam of a ring) is joined once. Only for Point Set sources: particles have Chain (birth order). The topology is built once while the set does not change; a Direct Ribbon Renderer draws it, moved by its Direct Draw's Matrix. With Closed, every strip becomes a ring. Shared points: with Constrain Points each Point Source is a strip of its own, without it the points of all sources are one strip.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Closed `closed` (`bool`): `false`
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`

<span id="node-topologypropagation"></span>
#### Neighbor Propagation

`TopologyPropagation` — Spreads particle colours to their neighbours over a few passes, then draws the neighbour links in the spread colours.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Neighbour radius `radius` (`float`): `100`
  - Neighbours per particle (1-64) `maxNeighbors` (`int`): `4`
  - Min Distance (0 off) `minDistance` (`float`): `0`
  - Group `group` (`string`): `""`
  - Connect `joinGroup` (`string`): `"other"`
  - Combine neighbours by `aggregate` (`TopologyAggregate`): Average (0) — Options: Average / Maximum / Minimum / Sum
  - Passes (1-4) `passes` (`int`): `1`
  - Blend (0-1) `blendWeight` (`float`): `0.5`
  - Include the particle itself `includeSelf` (`bool`): `true`
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`

<span id="node-topologyradial"></span>
#### Radial

`TopologyRadial` — Draws a line from a center to each point. With a Field as the Source the center is the Field's center and Center offsets it; otherwise Center is a position in effect space. Example: connection lines from a force field to everything it captured.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Width at the center `tailWidth` (`float`): `1`
  - Opacity at the center `tailAlpha` (`float`): `1`

<span id="node-topologysequential"></span>
#### Sequential

`TopologySequential` — Joins every live particle in the order it was born, coloured red (oldest) to blue (newest). Use it to check the spawn order.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`

<span id="node-topologyshortestpath"></span>
#### Shortest Path

`TopologyShortestPath` — From the oldest particle, follows neighbour links to every particle it can reach and draws the shortest routes, like branching lightning. Reach limits how far it goes; Fade with distance dims the far ends.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Neighbour radius `radius` (`float`): `100`
  - Neighbours per particle (1-64) `maxNeighbors` (`int`): `4`
  - Min Distance (0 off) `minDistance` (`float`): `0`
  - Group `group` (`string`): `""`
  - Connect `joinGroup` (`string`): `"other"`
  - Reach (0 unlimited) `maxDistance` (`float`): `0`
  - Distance by `metric` (`TopologyMetric`): Length (0) — Options: Length / Steps
  - Fade with distance `falloff` (`TopologyFalloff`): None (0) — Options: None / Linear / Smooth
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`

<span id="node-topologysource"></span>
#### Source

`TopologySource` — Points from the Effect Graph: enter the Source name of a Ribbon Point List, Ribbon Point History, CPU or GPU particle system, the name of a Point Set, or the name of a Field that remembers (what it captured). Connect it to a Topology Output; particles, Point Sets and Fields need a topology operation (Trail, Chain, Radial, Spatial, …) in between.

- **Inputs:** Implicit definition port: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Source name `source` (`string`): `""`

<span id="node-topologyspatial"></span>
#### Spatial

`TopologySpatial` — Connects particles that are close: each particle links to its nearest neighbours within the radius. Good for webs, nets and lightning between sparks.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Neighbour radius `radius` (`float`): `100`
  - Neighbours per particle (1-64) `maxNeighbors` (`int`): `4`
  - Min Distance (0 off) `minDistance` (`float`): `0`
  - Group `group` (`string`): `""`
  - Connect `joinGroup` (`string`): `"other"`
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`

<span id="node-topologysurfaceedges"></span>
#### Surface Edges

`TopologySurfaceEdges` — Joins points where a surface has an edge: a wire frame. Each edge is one line, and points at the same place (the seam of a sphere, the edges of a box) count as one. The lines stay the same however the points move, and no distance is searched, so it costs less than Spatial. With a Point Set as the Source it joins the points of that set. With particles, spawn as many as the Surface has points (Point Set Count) and place each with Particle ID into the Index of Point Set Sample: these are the points the rule joins. The squares of a shape are made of two triangles, so their diagonal is a line too. Even Sphere and Even Hemisphere (Shape) give an even net.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Surface `pointSet` (`string`): `""`
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`

<span id="node-topologytrail"></span>
#### Trail

`TopologyTrail` — Each particle leaves a trail of its recent positions; it gets thinner and fainter toward the tail (Width / Opacity at the tail, 1 keeps it constant). Length (distance) caps how long the trail may be; whichever of the time and distance limits is reached first wins, and the tail is cut smoothly. When a particle dies its trail shrinks until it is gone. Point spacing adds a point only after the particle moved that far. An Interpolate below it makes the trail round. Use with a CPU particle system as the Source.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Usable in:** Topology
- **Settings and defaults:**
  - Points per trail `points` (`int`): `32`
  - Length (seconds) `maxAge` (`float`): `0.5`
  - Length (distance) (0 off) `maxLength` (`float`): `0`
  - Width at the tail `tailWidth` (`float`): `0`
  - Opacity at the tail `tailAlpha` (`float`): `0`
  - Point spacing `minDistance` (`float`): `0`


<span id="standard-modules"></span>
## Standard Group Modules

These bundled modules are locked reusable groups. Clone one to your project library to edit its internal graph.

### Start / Loop / End

One instance, three lazy phases. Start completes by time; Loop completes by count or the next boundary after a Loop-only End Request. End Complete does not destroy. Clone this group to change its policy; for immediate End, wire a separate unguarded Enter End. Reset the instance to replay this single-pass preset.

- **Inputs:** Start/Loop/End lengths, count, limit flag, Loop-only End Request
- **Outputs:** Active interval data (time/index/boundaries/complete), phase time, End Complete
- **Phase:** Start / repeated Loop / End
- **Units:** Seconds; whole loop intervals; limit flag 0 or 1
- **State:** Instance-owned phase and clocks; no implicit Life Time, random or child reset
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Start length:** Seconds before entering Loop.
- **Loop interval:** Seconds per interval; zero is supported only with a bounded count.
- **Loop count:** Nonnegative whole intervals, captured at Loop entry.
- **Limit loop count:** Checked: finish after the count. Unchecked: wait for an external request during Loop.
- **End length:** Seconds until End Complete; does not determine Life Time or destruction.

### Euler Position Step

Pure update-step kernel: positionNext = positionPrevious + velocity * deltaTime. The caller must pass and retain particle state.

- **Inputs:** Previous Position (Vector3), Velocity (Vector3), Delta Time (Scalar seconds).
- **Outputs:** Next Position (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Position units are caller-defined; velocity is position-units/second; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Time Scale:** Multiplies the supplied delta time. This does not create or retain simulation state.

### Euler Velocity Step

Pure update-step kernel: velocityNext = velocityPrevious + acceleration * deltaTime. The caller must pass and retain particle state.

- **Inputs:** Previous Velocity (Vector3), Acceleration (Vector3), Delta Time (Scalar seconds).
- **Outputs:** Next Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity is position-units/second; acceleration is position-units/second²; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Time Scale:** Multiplies the supplied delta time. This does not create or retain simulation state.

### Initial Velocity from Direction and Speed

Normalizes a caller-supplied direction and scales it by speed. No random direction or hidden spawn state is introduced.

- **Inputs:** Direction (Vector3) and Speed (Scalar).
- **Outputs:** Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Direction is dimensionless; speed and output velocity use caller-defined position-units/second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Speed Scale:** Multiplies the supplied speed.

### Effect-Time F-Curve

Exposes a scalar F-Curve sampled by the runtime's effect-time clock. Curve key times are seconds; they are not normalized particle age.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Curve Value (Scalar).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode.
- **Effect-Time Curve:** Authored in seconds and sampled against effect time, not particle normalized age.

### F-Curve Vec2

Animate each vector component independently over effect time.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Animated value (Vector2).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode.

### F-Curve Vec3

Animate each vector component independently over effect time.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Animated value (Vector3).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode.

### F-Curve Vec4

Animate each vector component independently over effect time.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Animated value (Vector4).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode.

### F-Curve Color

Animate red, green, blue and alpha independently over effect time.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Animated RGBA value (Color).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode.

### Billboard

Builds a world-facing transform. Connect an explicit world point, or the Translation of Current Camera via Matrix Axes, to Target. Axis Locked preserves World Up.

- **Inputs:** Position, Target, World Up, Local Forward, Local Up, Scale, and Pivot. Target is explicit (use camera position for a camera-facing effect); no engine camera singleton is read.
- **Outputs:** World Matrix (Matrix) and Valid (Scalar: 1 for a valid orientation, 0 for a degenerate frame; invalid matrix is zero).
- **Phase:** Caller-invoked orientation / render-transform preparation
- **Units:** Position and Target are world positions in the caller's coordinate units; Pivot is mesh-local. World Up and local axes are dimensionless directions; Scale is dimensionless. World Matrix maps mesh-local coordinates into world space.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Mode:** Select spherical camera facing, axis-locked facing, or explicit look-at.
- **World Position:** World-space anchor for the mesh. Position and Target must use the same coordinate system.
- **Target / Camera Position:** Explicit world point the mesh faces. Supply the camera position for camera-facing output; no global camera is queried.
- **World Up:** Reference up direction. Tree Billboard preserves this axis.
- **Mesh Forward Axis:** Mesh-local forward axis that will face Target. Default is +X.
- **Mesh Up Axis:** Mesh-local up axis; keep it perpendicular to Local Forward. Default is +Z.
- **Mesh Scale:** Nonuniform mesh-local scale. Negative components deliberately flip the corresponding facing axis.
- **Mesh Pivot:** Mesh-local point mapped onto World Position.

### Sphere Glow Texture

A simple radial sphere glow built with a Procedural Texture node.

- **Inputs:** None
- **Outputs:** Procedural Texture (Radial sphere glow)
- **Phase:** Effect-time evaluation
- **Units:** Normalized UV (0–1)
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Normalize Age

Divides particle Age by Life and clamps to [0, 1]. Connect to a Scalar F-Curve Time pin for lifetime animation.

- **Inputs:** Age (Scalar) and Life (Scalar).
- **Outputs:** Normalized Age (Scalar in [0, 1]).
- **Phase:** Update step (caller invoked)
- **Units:** Dimensionless [0, 1].
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Drag

Applies linear velocity damping: Velocity * max(0, 1 - Drag * Delta). Useful for slowing or stopping particles naturally.

- **Inputs:** Velocity (Vector3), Drag (Scalar), Delta (Scalar).
- **Outputs:** Next Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity is position-units/second; acceleration is position-units/second²; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Gravity Force

Adds gravitational acceleration to Velocity: Velocity + Gravity * Delta.

- **Inputs:** Velocity (Vector3), Gravity (Vector3), Delta (Scalar).
- **Outputs:** Next Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity is position-units/second; acceleration is position-units/second²; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Noise Force

Pushes Velocity along curl noise that flows with the particle's age: Velocity + CurlNoise(Position * Frequency + Particle Age * Flow Speed) * Strength * Delta. Curl noise swirls without piling particles up; its typical length is about 0.5, so Strength is about twice the typical acceleration (m/s²). The same noise as the GPU curlnoise.

- **Inputs:** Position, Velocity, Strength, Frequency (1/m), Flow Speed, Octaves (1-8), Seed, Delta.
- **Outputs:** Next Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity is position-units/second; acceleration is position-units/second²; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Vortex Force

Applies a tangential swirl force around Center and Axis to Velocity.

- **Inputs:** Position, Velocity, Center, Axis, Strength, Delta.
- **Outputs:** Next Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity is position-units/second; acceleration is position-units/second²; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Radial Velocity

Computes outward velocity from Center to Position scaled by Speed: Normalize(Position - Center) * Speed.

- **Inputs:** Position (Vector3), Center (Vector3), Speed (Scalar).
- **Outputs:** Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Direction is dimensionless; speed and output velocity use caller-defined position-units/second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Transform Spawn

Transforms local spawn Position and Velocity into world space using Emitter Input (with Apply Scale 0..1).

- **Inputs:** Local Position (Vector3), Local Velocity (Vector3), Apply Scale (Scalar 0..1).
- **Outputs:** Position (Vector3), Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Direction is dimensionless; speed and output velocity use caller-defined position-units/second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Follow Emitter

Moves world-space particles along with the emitter's per-frame Delta Matrix of Emitter Input (Follow Weight 0..1).

- **Inputs:** Position (Vector3), Follow Weight (Scalar 0..1).
- **Outputs:** Next Position (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Position units are caller-defined; velocity is position-units/second; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Sphere Location

Generates a local-space sphere volume or shell position (Inner Radius Ratio 0..1) and outward Normal.

- **Inputs:** Radius (Scalar), Inner Radius Ratio (Scalar 0..1).
- **Outputs:** Position (Vector3), Normal (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Box Location

Generates a local-space box volume position and outward Normal.

- **Inputs:** Size (Vector3).
- **Outputs:** Position (Vector3), Normal (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Torus Location

Generates a local-space torus (donut) volume or shell position and outward Normal.

- **Inputs:** Major Radius (Scalar), Minor Radius (Scalar), Inner Ratio (Scalar 0..1).
- **Outputs:** Position (Vector3), Normal (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Cone Location

Generates a local-space cone volume or shell position and outward Direction.

- **Inputs:** Angle deg (Scalar), Length (Scalar), Inner Ratio (Scalar 0..1).
- **Outputs:** Position (Vector3), Direction (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Mesh Shell

Offsets a mesh surface position along its normal between Thickness Min and Thickness Max.

- **Inputs:** Surface Position (Vector3), Surface Normal (Vector3), Thickness Min (Scalar), Thickness Max (Scalar).
- **Outputs:** Position (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### World CPU Particle

Editable Graph Group pre-wired with an Emitter Matrix input and Identity -> Draw Matrix so CPU particles spawn at the emitter and stay in world space.

- **Inputs:** Emitter Matrix (Matrix4x4, e.g. Owner Matrix).
- **Outputs:** None (renders particles directly in world space).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### World GPU Particle

Editable Graph Group pre-wired with an Emitter Matrix input and Identity -> Draw Matrix so GPU particles spawn at the emitter and stay in world space.

- **Inputs:** Emitter Matrix (Matrix4x4, e.g. Owner Matrix).
- **Outputs:** None (renders particles directly in world space).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Initialize Particle

Sets the start values of a particle in Spawn: a random Life between Life Min and Life Max, Size scaled by a random 1 ± Size Random, Color, a random Rotation between Rotation Min and Max (degrees, output in radians) and Inverse Mass (1 / Mass). Wire the outputs to Particle Stage Output. Size over Life and Size by Speed repeat the same size variation.

- **Inputs:** Life Min, Life Max (s), Size (Vector2, m), Size Random (fraction), Color, Rotation Min / Max (degrees), Mass.
- **Outputs:** Life, Size (Vector2), Color, Rotation (radians), Inverse Mass.
- **Phase:** Initialization / caller-selected phase
- **Units:** Life in seconds; Size and Mass in metres and kilograms; Rotation inputs in degrees, output in radians.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Add Velocity

Adds a velocity in a random direction inside a cone around Direction (Cone Angle in degrees, 0 = straight, 180 = every direction) with a random speed between Speed Min and Speed Max. The directions spread evenly over the cone.

- **Inputs:** Velocity, Direction, Cone Angle (degrees), Speed Min, Speed Max (m/s).
- **Outputs:** Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Velocity in m/s; angles in degrees; Delta in seconds.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Add Velocity from Point

Adds a velocity pointing away from Point with a random speed between Speed Min and Speed Max (use a negative speed to point toward it).

- **Inputs:** Position, Velocity, Point, Speed Min, Speed Max (m/s).
- **Outputs:** Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Velocity in m/s; angles in degrees; Delta in seconds.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Size over Life

Sets Size from the start size over the particle's life: Size × the same random variation as Initialize Particle × Lerp(Start Scale, End Scale, normalized age) × Scale Curve. The size is recomputed each step, so it never compounds.

- **Inputs:** Size (Vector2, m), Size Random, Start Scale, End Scale; Scale Curve (exposed).
- **Outputs:** Size (Vector2).
- **Phase:** Update step (caller invoked)
- **Units:** Normalized age 0 (birth) to 1 (death) from the particle's Age / Life; fades are fractions of life.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Scale Curve:** Multiplies the size over normalized age (0 = birth, 1 = death).

### Color over Life

Goes from Start Color to End Color over the particle's life, through the Color Keys between them if there are any, fades alpha in over the first Fade In and out over the last Fade Out (fractions of life, 0 = off) and multiplies alpha by Alpha Curve.

- **Inputs:** Start Color, End Color, Fade In, Fade Out (fractions of life); Color Keys, Between Keys, Alpha Curve (exposed).
- **Outputs:** Color.
- **Phase:** Update step (caller invoked)
- **Units:** Normalized age 0 (birth) to 1 (death) from the particle's Age / Life; fades are fractions of life.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Color Keys:** The colors from birth (0) to death (1). The first key is Start Color, the last one End Color, and up to 14 more go between them.
- **Between keys:** How the color changes between two keys: evenly (Linear), slowly near each key (Smooth), or not until the next key (Step).
- **Alpha Curve:** Multiplies the alpha over normalized age (0 = birth, 1 = death).

### Alpha over Life

Keeps the RGB of Color and sets its alpha to Opacity × fade envelope × Alpha Curve: in over the first Fade In, out over the last Fade Out (fractions of life; the default fades out over the whole life).

- **Inputs:** Color, Opacity, Fade In, Fade Out (fractions of life); Alpha Curve (exposed).
- **Outputs:** Color.
- **Phase:** Update step (caller invoked)
- **Units:** Normalized age 0 (birth) to 1 (death) from the particle's Age / Life; fades are fractions of life.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Alpha Curve:** Multiplies the alpha over normalized age (0 = birth, 1 = death).

### Velocity over Life

Moves Position by an extra velocity that blends from Start Velocity to End Velocity over life. The extra velocity is not stored in the particle's Velocity, so gravity and drag are not affected (as in other engines' Velocity over Lifetime).

- **Inputs:** Position, Start Velocity, End Velocity (m/s), Delta.
- **Outputs:** Position (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity in m/s; angles in degrees; Delta in seconds.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Rotation over Life

Sets Rotation from Start to End (degrees) over the particle's life; the output is in radians for Particle Stage Output.

- **Inputs:** Start, End (degrees).
- **Outputs:** Rotation (radians).
- **Phase:** Update step (caller invoked)
- **Units:** Normalized age 0 (birth) to 1 (death) from the particle's Age / Life; fades are fractions of life.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Rotation Rate

Turns Rotation by Rate (degrees per second) plus a random ± Rate Random per particle each step.

- **Inputs:** Rotation (radians), Rate, Rate Random (degrees/s), Delta.
- **Outputs:** Rotation (radians).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity in m/s; angles in degrees; Delta in seconds.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Size by Speed

Scales Size between Scale at Min and Scale at Max as the speed goes from Speed Min to Speed Max.

- **Inputs:** Velocity, Size (Vector2), Speed Min, Speed Max (m/s), Scale at Min, Scale at Max.
- **Outputs:** Size (Vector2).
- **Phase:** Update step (caller invoked)
- **Units:** Speed in m/s.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Color by Speed

Blends Slow Color to Fast Color as the speed goes from Speed Min to Speed Max.

- **Inputs:** Velocity, Slow Color, Fast Color, Speed Min, Speed Max (m/s).
- **Outputs:** Color.
- **Phase:** Update step (caller invoked)
- **Units:** Speed in m/s.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Limit Velocity

Keeps the speed at or below Max Speed. Dampen 1 clamps at once; a smaller Dampen moves only that fraction of the way toward the limit each step.

- **Inputs:** Velocity, Max Speed (m/s), Dampen (0-1).
- **Outputs:** Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity in m/s; angles in degrees; Delta in seconds.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Inherit Velocity

Adds the emitter's velocity times Amount, measured from the Emitter Input's Delta Matrix over Delta Time. Use it in Spawn so particles of a moving emitter keep its motion.

- **Inputs:** Velocity, Amount.
- **Outputs:** Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Velocity in m/s; angles in degrees; Delta in seconds.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Spawn per Unit Distance

An Emission module: emits Per Metre particles for each metre the emitter moves (from Emitter Context), at most Max Rate per second. Add its Emitted total into the Spawn requests (for example with Add next to the Emitter Rate).

- **Inputs:** Per Metre (particles/m), Max Rate (particles/s).
- **Outputs:** Emitted total (Scalar, like Emitter Rate).
- **Phase:** Emission graph
- **Units:** Distances in metres; rates per second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Point Attraction Force

Pulls Velocity toward Point by Strength (m/s²). With Radius above 0 the pull fades to zero at Radius.

- **Inputs:** Position, Velocity, Point, Strength (m/s²), Radius (m, 0 = no falloff), Delta.
- **Outputs:** Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity is position-units/second; acceleration is position-units/second²; delta time is seconds.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Kill in Sphere

Sets Life to 0 (the particle is removed) while it is inside the sphere, or outside it when Invert is 1.

- **Inputs:** Position, Life, Center, Radius (m), Invert (0 or 1).
- **Outputs:** Life.
- **Phase:** Update step (caller invoked)
- **Units:** Positions and sizes in metres.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Kill in Box

Sets Life to 0 (the particle is removed) while it is inside the box, or outside it when Invert is 1. Half Size is half the box's size on each axis.

- **Inputs:** Position, Life, Center, Half Size (m), Invert (0 or 1).
- **Outputs:** Life.
- **Phase:** Update step (caller invoked)
- **Units:** Positions and sizes in metres.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Camera Offset

A Render Graph module: moves the drawn Position toward the camera by Offset metres (a glow in front of a mesh, sprites that do not cut into walls). The simulation is not changed.

- **Inputs:** Position (world effect space), Offset (m).
- **Outputs:** Position (Vector3).
- **Phase:** Render Graph
- **Units:** Distances in metres; rates per second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Wave

A value that swings over time: Sine, Triangle, Square or Saw, times Amplitude, plus Offset. For a value from 0 to 1, set both to 0.5. Without a wire, Time is the time of the effect; wire Particle Age for a wave over a particle's life.

- **Inputs:** Time (default: the time of the effect), Frequency, Phase, Amplitude, Offset. Shape is a setting.
- **Outputs:** Value: Shape × Amplitude + Offset. Every shape goes from −1 to 1.
- **Phase:** Any graph, also on the GPU
- **Units:** Time in seconds; Frequency in waves per second; Phase in turns (1 is a whole wave).
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### One by One

Many things that move one after the other: Amount is 0 before a thing's turn, 1 after it, and rises in between. Each turn starts Delay later than the one before it. Wire a clock into Time and the number of the thing into Number.

- **Inputs:** Time, Number, Delay, Duration.
- **Outputs:** Amount (0 to 1).
- **Phase:** Any graph, also on the GPU
- **Units:** Time, Delay and Duration in seconds; Number counts from 0; Amount 0 to 1.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### End in Water

Sets Life to 0 (the particle is removed) when it is in the water of a Fluid 3D. Wire the Density of a World Field that reads the water at the particle's Position. For Not Before seconds after its birth a particle is left alone, because a drop of spray starts on the surface.

- **Inputs:** Density, Life, Water From, Not Before.
- **Outputs:** Life.
- **Phase:** Update step (caller invoked)
- **Units:** Water From 0 to 1 (1 = all water); Not Before in seconds.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Keep Height

Takes the vertical part out of the velocity, so smoke and dust stay low and flat. Put it last, after the forces. With a Strength below 1 a part of the vertical speed stays, and it is taken again in every step.

- **Inputs:** Velocity, Strength.
- **Outputs:** Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Strength 0 to 1 (1 = no vertical speed).
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Fade by Distance

A Render Graph module: fades and shrinks by the distance from Point. The particle is whole at Full At and gone at Gone At; with Gone At below Full At it goes away near the point. Wire Color, Size or both. In Update, use Amount only and multiply it into a color that is made anew in each step, or the fading adds up.

- **Inputs:** Position, Color, Size, Point, Full At and Gone At (m).
- **Outputs:** Amount (0 to 1), Color, Size.
- **Phase:** Render Graph
- **Units:** Distances in metres; rates per second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Twinkle

A Render Graph module: the alpha goes down and up again, for sparks and stars. Variation gives each particle its own moment and a slightly different speed; at 0 all of them twinkle together.

- **Inputs:** Color, Times per Second, Strength, Variation.
- **Outputs:** Amount (0 to 1), Color.
- **Phase:** Render Graph
- **Units:** Times per Second; Strength and Variation 0 to 1.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Flat on Ground

For the Render Graph of sprites: the sprite lies on the ground, for rings, magic circles and flat smoke. Wire Right and Up to Render Output. Rotation turns it on the ground; without a wire it is the particle's own. Lift the particle a little, for example 0.02 m, so that it does not flicker with the floor.

- **Inputs:** Rotation.
- **Outputs:** Right, Up.
- **Phase:** Render Graph
- **Units:** Rotation in radians.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Stretch by Speed

For the Render Graph of sprites: the sprite lies along its velocity and gets longer with the speed, for sparks and rain. Wire Right, Up and Size to Render Output. With Length per m/s 0.05, a sprite at 20 m/s is twice as long. Front End 0 puts its middle at the particle, 1 its front end; for that, wire Position too. Size, Position and Rotation without a wire are the particle's own.

- **Inputs:** Size, Position, Rotation, Length per m/s, Front End.
- **Outputs:** Right, Up, Size, Position.
- **Phase:** Render Graph
- **Units:** Length per m/s is a part of the sprite's own length; Front End 0 to 1; Rotation in radians.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Model Look At

For the Render Graph of models: the model's Z points at Target and its Y stays up. Wire the three axes to Render Output. Position without a wire is the particle's own.

- **Inputs:** Position, Target.
- **Outputs:** X Axis, Y Axis, Z Axis.
- **Phase:** Render Graph
- **Units:** Distances in metres; rates per second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Snow Crystal

Snow crystals that grow by calculation, for a Procedural Texture that repeats. Wire Color, Start and Next to the Result of the same names. Set there: Repeat on, Steps 100000, Cells 162, Mirror Six-fold, and Pictures as large as Crystals. The steps run at export.

- **Inputs:** None
- **Outputs:** Color, Start, Next
- **Phase:** At export
- **Units:** UV 0-1
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Seed:** Another number makes other crystals. 0 to 4095.
- **Kind:** Mixed: every crystal has its own weather. Or only plates, stars or ferns.
- **Changes of weather:** How often the weather changes while a crystal grows. More changes make more detail.
- **Crystals:** How many crystals stand side by side in the texture. Pictures of the Result is the same number.
- **Cells:** The same number as Cells of the Result. Fewer cells are quicker and coarser.

### Snow Crystal Look

Light and colour for the crystals of Snow Crystal, for a Procedural Material. Wire Color to the Result and the texture to the slot of the material. The Particle Seed chooses the crystal, its turn and its mirror image.

- **Inputs:** Texture 0 of the material, Particle Seed
- **Outputs:** Color
- **Phase:** Each pixel
- **Units:** UV 0-1
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Growth:** 0: nothing yet. 1: the whole crystal. Wire the age of the particle through a Curve to let it grow.
- **Turn:** Turns the crystal, in whole turns. The light stays in its place, which a turned sprite cannot do.
- **Light direction:** Where the light comes from in the picture: X right, Y up.
- **Colour:** The bright side of the ice. Its alpha is the opacity.
- **Fresh ice:** How bright the edge is where the crystal grows now.
- **Crystals:** The same number as Crystals of Snow Crystal.
- **Soft dot below:** A crystal smaller than so many pixels is drawn as a soft dot, because its thin arms would glitter. 0: never.

### Toon Shading

Flat tones of light and shadow, and a clean cut, for toon smoke. One node for a sprite and for a fluid: wire how thick the smoke is to Density, and Color to the Result.

- **Inputs:** Density, Light
- **Outputs:** Color; Light steps, 0 to 1, for a Color Ramp of your own
- **Phase:** Each pixel
- **Units:** UV 0-1
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Density:** How thick the smoke is at each place. A picture, or the blue of FieldOutput of a fluid (Channel 2). Without a wire it is full everywhere.
- **Light:** How much light falls on a place without relief: 0 shadow, 1 light. For a model, wire the Dot of Surface Normal and a direction.
- **Light angle:** Where the light comes from in the picture, in degrees: 0 right, 90 above, 180 left.
- **Light distance:** How far towards the light it looks for thicker smoke, as a part of the picture. More makes wider shadows.
- **Relief:** How strongly the Density makes light and shadow. 0: flat.
- **Steps:** How many tones there are from the shadow to the light.
- **Edge softness:** How soft the edges of the tones and of the cut are. 0: hard.
- **Cut out below:** Where the Density is lower, nothing is drawn.
- **Shadow color:** The darkest tone. Its alpha is the opacity.
- **Light color:** The brightest tone. Its alpha is the opacity.

### Stay on Water

Lets a particle float: it goes with the water of a Fluid 3D, and up or down to its surface. Wire the Velocity and the Density of a World Field that reads the water at the particle's Position. Add the Velocity of this module × the step to the Position.

- **Inputs:** Water Velocity, Density, Hold Speed.
- **Outputs:** Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocities in m/s. Density 0 to 1 (1 = all water, 0.5 = the surface). Hold Speed: how fast it goes to the surface.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
