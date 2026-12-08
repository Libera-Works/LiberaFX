---
title: Built-in Node Reference
---

[Home](index.md) · [Editor reference](editor-reference.md) · [Graph authoring](authoring.md)

# Built-in Node Reference

See the [graph glossary](glossary.md#graphs) for pins, types, and defaults.

**The signal node in a new project is [On Start](#node-onstart).** If deleted, add it again from the node list. It is listed under Spawnable Group but also works in the effect root. It is separate from the ordinary [Signal](#node-signal) node.

See [scalar math recipes](scalar-math-nodes.md) for the ten new operations and examples. These require the updated runtime/SDK.

See [CPU particles](cpu-particles.md) and [Ribbon Draw](ribbon-draw.md) for their dedicated workflows and support boundaries.

See [quaternions and random values](quaternion-random.md) for rotation conventions and reproducible sampling.

This reference covers 339 built-in authoring definitions. Some typed variants are selected by connections rather than listed separately in search. Pins and defaults come from the base definitions. Inclusion does not guarantee playback on every engine.

- [Flow and lifecycle](#category-control)
  - [Signal nodes (2)](#family-15)
  - [Lifecycle (15)](#family-7)
  - [Spawnable Group (17)](#family-16)
    - [Instance events and age (3)](#family-16-scope)
    - [Spawnable inputs (7)](#family-16-inputs)
    - [Spawnable outputs (7)](#family-16-outputs)
  - [Logic (6)](#family-8)
  - [Emission (5)](#family-group-emission)
- [Values and math](#category-values)
  - [Parameter nodes (9)](#family-13)
  - [Math (47)](#family-9)
    - [Scalar operations (29)](#family-9-scalars)
    - [Angles and trigonometry (11)](#family-9-angles)
    - [Integers and conversions (6)](#family-9-integers)
    - [Time (1)](#family-9-time)
  - [Vectors (52)](#family-18)
    - [Vector arithmetic (24)](#family-18-arithmetic)
    - [Components and conversions (18)](#family-18-components)
    - [Geometry (10)](#family-18-geometry)
  - [Matrices / Transforms (12)](#family-10)
  - [Orientation (1)](#family-12)
  - [Quaternion (11)](#family-group-quaternion)
  - [Random (5)](#family-group-random)
  - [Curve nodes (1)](#family-0)
- [Groups and host I/O](#category-composition)
  - [Graph nodes (2)](#family-4)
  - [Group boundary (18)](#family-5)
  - [Game I/O (4)](#family-3)
  - [Instance Game I/O (4)](#family-6)
  - [Host transforms (2)](#family-11)
- [Rendering and particles](#category-visuals)
  - [Rendering (10)](#family-14)
  - [Ribbon (2)](#family-group-ribbon)
  - [Emitters (15)](#family-group-emitters)
  - [CPU Particles (58)](#family-group-cpu-particles)
  - [GPU (7)](#family-2)
- [Authoring and preview](#category-tools)
  - [Utilities (1)](#family-17)
  - [Debug (Preview Only) (2)](#family-1)
- [Other definitions](#category-other)
  - [Custom Topology (3)](#family-group-custom-topology)
  - [Field (5)](#family-group-field)
  - [Flow (3)](#family-group-flow)
  - [Procedural (3)](#family-group-procedural)
  - [Render Graph (5)](#family-group-render-graph)
  - [Topology (12)](#family-group-topology)
- [Standard Group Modules (25)](#standard-modules)

<span id="category-control"></span>
## Flow and lifecycle

<span id="family-15"></span>
### Signal nodes

<span id="node-sequence"></span>
#### Sequence

`Sequence` — On each received Signal, execute outputs from top to bottom. Each output has one destination. Delay continuations and spawned instances are not awaited.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** 1 `then_0`: `Signal`, 2 `then_1`: `Signal`
- **Settings and defaults:**
  - Output count `outputs` (`int`): `2`

<span id="node-signal"></span>
#### Signal

`Signal` — Author a signal entry used by the graph and its timeline.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Implicit definition port: `Signal`

<span id="family-7"></span>
### Lifecycle

<span id="node-currentphase"></span>
#### Current Phase

`CurrentPhase` — One phase per instance. Entering even the same phase restarts its clock at the request time; selection changes at the next evaluation boundary. State, random streams, children and Life Time are preserved. End does not destroy the instance. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** None
- **Outputs:** Phase `phase`: `enum:4a94e882-39e8-4efb-92c7-180000000030`

<span id="node-delay"></span>
#### Delay

`Delay` — Delays a signal in its effect or Spawnable's local time. Pending signals and their subsequent work keep the owner alive. Manual Stop cancels them.

- **Inputs:** Signal `signal`: `Signal`, Seconds `seconds`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Seconds `seconds` (`float`): `1`

<span id="node-deltatime"></span>
#### Delta Time

`DeltaTime` — Read the current evaluation's time step.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`

<span id="node-effectage"></span>
#### Effect Age

`EffectAge` — Read elapsed time for the whole effect, with separate scaled-time and real-time outputs.

- **Inputs:** None
- **Outputs:** Scaled Time `value`: `Float`, Real Time `real`: `Float`

<span id="node-enterend"></span>
#### Enter End

`EnterEnd` — One phase per instance. Entering even the same phase restarts its clock at the request time; selection changes at the next evaluation boundary. State, random streams, children and Life Time are preserved. End does not destroy the instance. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None

<span id="node-enterloop"></span>
#### Enter Loop

`EnterLoop` — One phase per instance. Entering even the same phase restarts its clock at the request time; selection changes at the next evaluation boundary. State, random streams, children and Life Time are preserved. End does not destroy the instance. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None

<span id="node-enterstart"></span>
#### Enter Start

`EnterStart` — One phase per instance. Entering even the same phase restarts its clock at the request time; selection changes at the next evaluation boundary. State, random streams, children and Life Time are preserved. End does not destroy the instance. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None

<span id="node-forcecurrent"></span>
#### Force Current

`ForceCurrent` — Interrupt this Spawnable instance, or the whole effect at its root. Discards pending signals and rendering without End or natural Destroy.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None

<span id="node-forceeffect"></span>
#### Force Effect

`ForceEffect` — Interrupt the whole effect and all its generated instances. Does not run End or natural Destroy; the host releases rendering at the completed job boundary.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None

<span id="node-instancenormalizedage"></span>
#### Instance Normalized Age

`InstanceNormalizedAge` — Read the current instance's age relative to its lifetime.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`

<span id="node-instanceremaining"></span>
#### Instance Remaining

`InstanceRemaining` — Read the current instance's remaining lifetime.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`

<span id="node-lifetime"></span>
#### Life Time

`LifeTime` — Place directly inside a Spawnable Group. Seconds are captured once when that instance starts. Without this node, the instance is infinite; the effect root has no Life Time.

- **Inputs:** Seconds `seconds`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Seconds `seconds` (`float`): `2`

<span id="node-loopclock"></span>
#### Loop Clock

`LoopClock` — Connect Phase Time for a phase-local loop, or leave Time at -1 for instance age. Break the Vector4 into interval time, zero-based index, cumulative boundaries and completion. Long jumps emit one boundary signal with the cumulative count. Arm waits for a strictly later boundary; a completed clock cannot arm. Reset captures the interval/count inputs again. No Life Time or destruction is inferred.

- **Inputs:** Time (-1: instance age) `time`: `Float`, Interval `length`: `Float`, Count `count`: `Float`, Limit count (0/1) `bounded`: `Float`, Arm next boundary `arm`: `Signal`, Reset `reset`: `Signal`
- **Outputs:** Time / Index / Boundaries / Complete `value`: `FloatX4`, Boundary `boundary`: `Signal`, Complete `complete`: `Signal`, Next boundary after request `armedBoundary`: `Signal`
- **Settings and defaults:**
  - Interval `length` (`float`): `1`
  - Count `count` (`float`): `0`
  - Limit count (0/1) `bounded` (`float`): `0`

<span id="node-ondestroy"></span>
#### On Destroy

`OnDestroy` — Place at the effect root. Fires once after the root ends naturally and all Spawnable instances and scheduled work have drained. Manual stop does not fire it.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`

<span id="node-phasetime"></span>
#### Phase Time

`PhaseTime` — One phase per instance. Entering even the same phase restarts its clock at the request time; selection changes at the next evaluation boundary. State, random streams, children and Life Time are preserved. End does not destroy the instance. Use the LifecyclePhase Enum Select to skip inactive parameter and Signal branches.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`

<span id="family-16"></span>
### Spawnable Group

<span id="family-16-scope"></span>
#### Instance events and age

<span id="node-instanceage"></span>
##### Instance Age

`InstanceAge` — Read elapsed time for the current spawned instance, with separate scaled-time and real-time outputs.

- **Inputs:** None
- **Outputs:** Scaled Age `value`: `Float`, Real Age `real`: `Float`

<span id="node-onstart"></span>
##### On Start

`OnStart` — The On Start node placed in a new project sends Then once when the effect starts. Inside a Spawnable, it runs once when that instance starts. If deleted, undo or search for On Start in the node list and add it again, then reconnect Then. Its identity is not tied to the original node ID. Only one direct On Start is supported per scope.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`

<span id="node-ownerdestroy"></span>
##### Owner Destroy (request)

`OwnerDestroy` — Place directly inside a Spawnable Group. The owner sends this once when it naturally ends or is explicitly ended; it does not force the instance to stop.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`

<span id="family-16-inputs"></span>
#### Spawnable inputs

<span id="node-spawninputbool"></span>
##### Spawn Input (Bool)

`SpawnInputBool` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Bool`
- **Settings and defaults:**
  - Default `value` (`bool`): `false`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputcolor"></span>
##### Spawn Input (Color)

`SpawnInputColor` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Color`
- **Settings and defaults:**
  - Default `value` (`color`): `[1, 1, 1, 1]`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputfloat"></span>
##### Spawn Input (Float)

`SpawnInputFloat` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Default `value` (`float`): `0`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputsignal"></span>
##### Spawn Input (Signal)

`SpawnInputSignal` — Adds a local signal input to this Spawnable. Each signal is broadcast to every currently active child instance. Spawn still creates a new instance, and Destroy remains a per-instance lifecycle event.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Then `then`: `Signal`

<span id="node-spawninputvector2"></span>
##### Spawn Input (Vector2)

`SpawnInputVector2` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX2`
- **Settings and defaults:**
  - Default `value` (`vector2`): `[0, 0]`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputvector3"></span>
##### Spawn Input (Vector3)

`SpawnInputVector3` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`
  - Binding mode `bindingMode` (`SpawnInputMode`): Capture at spawn (0) — Options: Capture at spawn / Live

<span id="node-spawninputvector4"></span>
##### Spawn Input (Vector4)

`SpawnInputVector4` — Adds an input pin to this Spawnable. Capture at spawn freezes its initial value; Live reads the parent's value before each update and OnStart. Life Time is still captured only once.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX4`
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
- **Settings and defaults:**
  - Value `value` (`bool`): `false`

<span id="node-spawnoutputcolor"></span>
##### Group Output (Color)

`SpawnOutputColor` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `Color`
- **Outputs:** Implicit definition port: `Color`
- **Settings and defaults:**
  - Value `value` (`color`): `[1, 1, 1, 1]`

<span id="node-spawnoutputfloat"></span>
##### Group Output (Float)

`SpawnOutputFloat` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Value `value` (`float`): `0`

<span id="node-spawnoutputsignal"></span>
##### Group Output (Signal)

`SpawnOutputSignal` — Emits a local signal event for the instance that reaches this node. The host routes one event per emitting instance; this is separate from the natural Destroy output.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None

<span id="node-spawnoutputvector2"></span>
##### Group Output (Vector2)

`SpawnOutputVector2` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Settings and defaults:**
  - Value `value` (`vector2`): `[0, 0]`

<span id="node-spawnoutputvector3"></span>
##### Group Output (Vector3)

`SpawnOutputVector3` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - Value `value` (`vector3`): `[0, 0, 0]`

<span id="node-spawnoutputvector4"></span>
##### Group Output (Vector4)

`SpawnOutputVector4` — Define a value output at the boundary of the Spawnable template.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - Value `value` (`vector4`): `[0, 0, 0, 0]`

<span id="family-8"></span>
### Logic

<span id="node-compare"></span>
#### Compare

`Compare` — Compares two scalar values exactly. Condition is a numeric 0/1 value; Event is a separate Signal emitted according to Mode.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Condition `condition`: `Float`, Event `event`: `Signal`
- **Settings and defaults:**
  - Operation `operation` (`CompareOperator`): < (0) — Options: < / <= / == / != / >= / >
  - Mode `mode` (`CompareMode`): False to True (0) — Options: False to True / True Each Update

<span id="node-qualitybranch"></span>
#### Quality Branch

`QualityBranch` — Compares the immutable Host quality snapshot for this game tick only when a Signal arrives. Exactly one branch executes. Missing quality returns NotReady; unknown or unsupported quality is an explicit error. No default tier is inferred.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** Last comparison (0/1) `condition`: `Float`, True `whenTrue`: `Signal`, False `whenFalse`: `Signal`
- **Settings and defaults:**
  - Comparison `comparison` (`HostQualityComparison`): GreaterOrEqual (5) — Options: Equal / NotEqual / Less / LessOrEqual / Greater / GreaterOrEqual
  - Quality tier `tier` (`HostQualityTier`): High (2) — Options: Low / Medium / High / Ultra / Cinematic

<span id="node-signaland"></span>
#### Signal AND

`SignalAnd` — Accepts one event on each input. Same Update requires both during one effect update; Accumulate Until Both keeps the first arrival across updates. Emits at most once per update.

- **Inputs:** A `a`: `Signal`, B `b`: `Signal`, Reset `reset`: `Signal`
- **Outputs:** Pulse `pulse`: `Float`, Signal `signal`: `Signal`
- **Settings and defaults:**
  - Mode `mode` (`SignalAndMode`): Same Update (0) — Options: Same Update / Accumulate Until Both

<span id="node-signalcapturevector4"></span>
#### Capture Signal Value (Vector4)

`SignalCaptureVector4` — Captures four finite, unitless user-defined numbers on each arrival. Wire its value to downstream inputs and its Signal to their execution path. Per-arrival owned snapshots survive FIFO branches; no engine object or pointer is retained. Use explicit conversions/Break for scalar, normal or color semantics. This is same-instance Signal context, not a cross-instance or asynchronous message.

- **Inputs:** Value `value`: `FloatX4`, Capture `signal`: `Signal`
- **Outputs:** Captured value `value`: `FloatX4`, Signal with value `signal`: `Signal`

<span id="node-signalor"></span>
#### Signal OR

`SignalOr` — Emits one Signal when either input arrives, at most once per effect update. Pulse is a numeric 0/1 value for that update only.

- **Inputs:** A `a`: `Signal`, B `b`: `Signal`, Reset `reset`: `Signal`
- **Outputs:** Pulse `pulse`: `Float`, Signal `signal`: `Signal`

<span id="node-signaltonumber"></span>
#### Signal To Number

`SignalToNumber` — Converts incoming Signal events to a number as a same-update Pulse, a Latch held until Reset, or an exact event Counter cleared by Reset.

- **Inputs:** Signal `signal`: `Signal`, Reset `reset`: `Signal`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Mode `mode` (`SignalToNumberMode`): Pulse (0) — Options: Pulse / Latch / Counter

<span id="family-group-emission"></span>
### Emission

<span id="node-emissionburst"></span>
#### Burst

`EmissionBurst` — Each Emit samples Count and adds it to Requested total. Then is sent once for each incoming Emit. Add Requested total to the Emission graph output.

- **Inputs:** Emit `signal`: `Signal`, Count `value`: `Float`
- **Outputs:** Requested total `value`: `Float`, Then `signal`: `Signal`
- **Settings and defaults:**
  - Count `value` (`float`): `0`

<span id="node-emissionstart"></span>
#### Emission Start

`EmissionStart` — Sends Then once when the emitter scope starts, including when the requested particle count is zero.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`

<span id="node-emittercontext"></span>
#### Emitter Context

`EmitterContext` — Available inside CPU or GPU Emission. Matrix is the exact snapshot sent to the particle backend. Previous matrix and previous time come from the preceding completed simulation update. First update has zero delta time. Reset clears both histories. Multiple Context nodes in one emitter share history.

- **Inputs:** Reset history `reset`: `Signal`
- **Outputs:** Matrix `matrix`: `Matrix`, Previous matrix `previousMatrix`: `Matrix`, Time `time`: `Float`, Previous time `previousTime`: `Float`, Delta time `deltaTime`: `Float`, Has previous `hasPrevious`: `Bool`

<span id="node-particleemission"></span>
#### Emission

`ParticleEmission` — A host-side graph shared by CPU and GPU particles. Combine cumulative counts into Spawn requests. Group Input nodes expose inputs on the Particle node.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`

<span id="node-previousvalue"></span>
#### Previous Value

`PreviousValue` — Snapshots Value once per simulation time. First update: Previous equals Current and Has previous is false. The next completed update supplies Previous. Reset samples the current input and clears history. State belongs to this graph instance. Feedback cycles are not supported. Host graphs only; this is not per-particle GPU storage.

- **Inputs:** Value `value`: `Float`, Reset `reset`: `Signal`
- **Outputs:** Previous `value`: `Float`, Current snapshot `current`: `Float`, Has previous `hasPrevious`: `Bool`
- **Settings and defaults:**
  - Value type `valueType` (`PreviousValueType`): Float (0) — Options: Float / Vector2 / Vector3 / Vector4 / Matrix


<span id="category-values"></span>
## Values and math

<span id="family-13"></span>
### Parameter nodes

<span id="node-bool"></span>
#### Bool

`Bool` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `Bool`
- **Outputs:** Implicit definition port: `Bool`
- **Settings and defaults:**
  - Value `value` (`bool`): `false`

<span id="node-color"></span>
#### Color

`Color` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `Color`
- **Outputs:** Implicit definition port: `Color`
- **Settings and defaults:**
  - Value `value` (`color`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-float"></span>
#### Scalar

`Float` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Value `value` (`float`): `0.0`

<span id="node-floatx2"></span>
#### Vector2

`FloatX2` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Settings and defaults:**
  - Value `value` (`vector2`): `[0.0, 0.0]`

<span id="node-floatx3"></span>
#### Vector3

`FloatX3` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - Value `value` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-floatx4"></span>
#### Vector4

`FloatX4` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - Value `value` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-int32"></span>
#### Int

`Int32` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Settings and defaults:**
  - Value `value` (`int`): `0`

<span id="node-interpolationmode"></span>
#### Interpolation Mode

`InterpolationMode` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `enum:c0bb0566-0892-4c0f-b8eb-ce5a38d3f0b2`
- **Outputs:** Implicit definition port: `enum:c0bb0566-0892-4c0f-b8eb-ce5a38d3f0b2`
- **Settings and defaults:**
  - Value `value` (`Interpolation`): Linear (1) — Options: Constant / Linear / Smooth

<span id="node-string"></span>
#### String

`String` — Supply a value configured in the inspector.

- **Inputs:** Implicit definition port: `String`
- **Outputs:** Implicit definition port: `String`
- **Settings and defaults:**
  - Value `value` (`string`): `""`

<span id="family-9"></span>
### Math

<span id="family-9-scalars"></span>
#### Scalar operations

<span id="node-abs"></span>
##### Absolute value

`Abs` — Absolute value.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-add"></span>
##### Add

`Add` — Add A and B.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-booltofloat"></span>
##### Bool to Float

`BoolToFloat` — Convert false to 0 and true to 1 for numeric inputs.

- **Inputs:** Value `a`: `Bool`
- **Outputs:** Implicit definition port: `Float`

<span id="node-ceil"></span>
##### Ceil

`Ceil` — Round toward positive infinity to an integer.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-clamp"></span>
##### Clamp

`Clamp` — Limit a value to the supplied range.

- **Inputs:** Value `a`: `Float`, Min `b`: `Float`, Max `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Min `b` (`float`): `0.0`
  - Max `c` (`float`): `1.0`

<span id="node-divide"></span>
##### Divide

`Divide` — Divide A by B.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`

<span id="node-ease"></span>
##### Ease

`Ease` — Apply an easings.net easing curve to a 0..1 progress value.

- **Inputs:** Time (0..1) `t`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Time (0..1) `t` (`float`): `0.0`
  - Type `type` (`EasingType`): Linear (0) — Options: Linear / InSine / OutSine / InOutSine / InQuad / OutQuad / InOutQuad / InCubic / OutCubic / InOutCubic / InQuart / OutQuart / InOutQuart / InQuint / OutQuint / InOutQuint / InExpo / OutExpo / InOutExpo / InCirc / OutCirc / InOutCirc / InBack / OutBack / InOutBack / InElastic / OutElastic / InOutElastic / InBounce / OutBounce / InOutBounce

<span id="node-exp"></span>
##### Exponential

`Exp` — Calculate e raised to Value.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-exp2"></span>
##### Power of Two

`Exp2` — Calculate 2 raised to Value.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-floor"></span>
##### Floor

`Floor` — Round toward negative infinity.

- **Inputs:** Src `a`: `Float`, Multiple `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Src `a` (`float`): `0.0`
  - Multiple `b` (`float`): `1.0`

<span id="node-fraction"></span>
##### Fraction

`Fraction` — Value minus floor(Value); for example, -1.25 becomes 0.75.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-inverselerp"></span>
##### Inverse Lerp

`InverseLerp` — Return (Value - Start) / (End - Start), without clamping; equal endpoints fail.

- **Inputs:** Value `a`: `Float`, Start `b`: `Float`, End `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Start `b` (`float`): `0.0`
  - End `c` (`float`): `1.0`

<span id="node-lerp"></span>
##### Linear interpolation

`Lerp` — Linearly interpolate from A to B using the weight input.

- **Inputs:** A `a`: `Float`, B `b`: `Float`, T `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`
  - T `c` (`float`): `0.5`

<span id="node-log"></span>
##### Log

`Log` — Natural logarithm.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `1.0`

<span id="node-log10"></span>
##### Log10

`Log10` — Base-10 logarithm.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `1.0`

<span id="node-mad"></span>
##### Mad

`Mad` — Multiply, then add: A × B + C.

- **Inputs:** A `a`: `Float`, B `b`: `Float`, C `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`
  - C `c` (`float`): `0.0`

<span id="node-max"></span>
##### Maximum

`Max` — Return the larger value.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-min"></span>
##### Minimum

`Min` — Return the smaller value.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-modulo"></span>
##### Modulo

`Modulo` — Remainder after division; the result has the dividend's sign. A zero divisor fails.

- **Inputs:** Value `a`: `Float`, Divisor `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Divisor `b` (`float`): `1.0`

<span id="node-multiply"></span>
##### Multiply

`Multiply` — Multiply A by B.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `1.0`
  - B `b` (`float`): `1.0`

<span id="node-pow"></span>
##### Pow

`Pow` — Raise a base to the supplied exponent.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`

<span id="node-round"></span>
##### Round

`Round` — Round to the nearest integer value.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-saturate"></span>
##### Saturate

`Saturate` — Clamp Value to the range 0 to 1.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="node-sign"></span>
##### Sign

`Sign` — Return the sign of a value.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-smoothstep"></span>
##### Smoothstep

`Smoothstep` — Smoothly transition from 0 at Low to 1 at High; Low must be less than High.

- **Inputs:** Value `a`: `Float`, Low `b`: `Float`, High `c`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Low `b` (`float`): `0.0`
  - High `c` (`float`): `1.0`

<span id="node-sqrt"></span>
##### Sqrt

`Sqrt` — Square root.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-step"></span>
##### Step

`Step` — Return 0 below Edge and 1 at or above Edge.

- **Inputs:** Value `a`: `Float`, Edge `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`
  - Edge `b` (`float`): `0.0`

<span id="node-subtract"></span>
##### Subtract

`Subtract` — Subtract B from A.

- **Inputs:** A `a`: `Float`, B `b`: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-truncate"></span>
##### Truncate

`Truncate` — Round toward zero to an integer.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Value `a` (`float`): `0.0`

<span id="family-9-angles"></span>
#### Angles and trigonometry

<span id="node-atan"></span>
##### ATan

`ATan` — Inverse tangent in radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-atan2"></span>
##### ATan2

`ATan2` — Angle of the supplied Y and X coordinates in radians.

- **Inputs:** Y `a`: `Float`, X `b`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Y `a` (`float`): `0.0`
  - X `b` (`float`): `0.0`

<span id="node-cos"></span>
##### Cos

`Cos` — Cosine of an angle in radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-degtorad"></span>
##### DegToRad

`DegToRad` — Convert degrees to radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-normalizedeg"></span>
##### NormalizeDeg

`NormalizeDeg` — Wrap an angle expressed in degrees.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-normalizerad"></span>
##### NormalizeRad

`NormalizeRad` — Wrap an angle expressed in radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-pi"></span>
##### PI

`PI` — Output π.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`

<span id="node-radtodeg"></span>
##### RadToDeg

`RadToDeg` — Convert radians to degrees.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-sin"></span>
##### Sin

`Sin` — Sine of an angle in radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-tan"></span>
##### Tan

`Tan` — Tangent of an angle in radians.

- **Inputs:** A `a`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`float`): `0.0`

<span id="node-twopi"></span>
##### TwoPI

`TwoPI` — Output 2π.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`

<span id="family-9-integers"></span>
#### Integers and conversions

<span id="node-floattoint32"></span>
##### Float to Int32 (Truncate toward zero)

`FloatToInt32` — Explicitly convert a floating-point value to a signed 32-bit integer.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `Int32`

<span id="node-int32add"></span>
##### Int32 Add

`Int32Add` — Add A and B.

- **Inputs:** A `a`: `Int32`, B `b`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Settings and defaults:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32divide"></span>
##### Int32 Divide

`Int32Divide` — Divide A by B.

- **Inputs:** A `a`: `Int32`, B `b`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Settings and defaults:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `1`

<span id="node-int32multiply"></span>
##### Int32 Multiply

`Int32Multiply` — Multiply A by B.

- **Inputs:** A `a`: `Int32`, B `b`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Settings and defaults:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32subtract"></span>
##### Int32 Subtract

`Int32Subtract` — Subtract B from A.

- **Inputs:** A `a`: `Int32`, B `b`: `Int32`
- **Outputs:** Implicit definition port: `Int32`
- **Settings and defaults:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32tofloat"></span>
##### Int32 to Float

`Int32ToFloat` — Explicitly convert a signed 32-bit integer to a floating-point value.

- **Inputs:** Value `a`: `Int32`
- **Outputs:** Implicit definition port: `Float`

<span id="family-9-time"></span>
#### Time

<span id="node-time"></span>
##### Time

`Time` — Read time in the current evaluation scope.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`

<span id="family-18"></span>
### Vectors

<span id="family-18-arithmetic"></span>
#### Vector arithmetic

<span id="node-absvector2"></span>
##### AbsVector2

`AbsVector2` — Absolute value. Operates component by component.

- **Inputs:** A `a`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-absvector3"></span>
##### AbsVector3

`AbsVector3` — Absolute value. Operates component by component.

- **Inputs:** A `a`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-absvector4"></span>
##### AbsVector4

`AbsVector4` — Absolute value. Operates component by component.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-addvector2"></span>
##### Add Vector2

`AddVector2` — Add A and B. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-addvector3"></span>
##### Add Vector3

`AddVector3` — Add A and B. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-addvector4"></span>
##### Add Vector4

`AddVector4` — Add A and B. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-dividevector2"></span>
##### Divide Vector2

`DivideVector2` — Divide A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[1.0, 1.0]`
  - B `b` (`vector2`): `[1.0, 1.0]`

<span id="node-dividevector3"></span>
##### Divide Vector3

`DivideVector3` — Divide A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[1.0, 1.0, 1.0]`
  - B `b` (`vector3`): `[1.0, 1.0, 1.0]`

<span id="node-dividevector4"></span>
##### Divide Vector4

`DivideVector4` — Divide A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - A `a` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`
  - B `b` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-lerpvector2"></span>
##### LerpVector2

`LerpVector2` — Linearly interpolate from A to B using the weight input. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`, T `c`: `Float`
- **Outputs:** Value `value`: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-lerpvector3"></span>
##### LerpVector3

`LerpVector3` — Linearly interpolate from A to B using the weight input. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`, T `c`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-lerpvector4"></span>
##### LerpVector4

`LerpVector4` — Linearly interpolate from A to B using the weight input. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`, T `c`: `Float`
- **Outputs:** Value `value`: `FloatX4`
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-maxvector2"></span>
##### MaxVector2

`MaxVector2` — Return the larger value. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-maxvector3"></span>
##### MaxVector3

`MaxVector3` — Return the larger value. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-maxvector4"></span>
##### MaxVector4

`MaxVector4` — Return the larger value. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-minvector2"></span>
##### MinVector2

`MinVector2` — Return the smaller value. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-minvector3"></span>
##### MinVector3

`MinVector3` — Return the smaller value. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-minvector4"></span>
##### MinVector4

`MinVector4` — Return the smaller value. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-multiplyvector2"></span>
##### Multiply Vector2

`MultiplyVector2` — Multiply A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[1.0, 1.0]`
  - B `b` (`vector2`): `[1.0, 1.0]`

<span id="node-multiplyvector3"></span>
##### Multiply Vector3

`MultiplyVector3` — Multiply A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[1.0, 1.0, 1.0]`
  - B `b` (`vector3`): `[1.0, 1.0, 1.0]`

<span id="node-multiplyvector4"></span>
##### Multiply Vector4

`MultiplyVector4` — Multiply A by B. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - A `a` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`
  - B `b` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-subtractvector2"></span>
##### Subtract Vector2

`SubtractVector2` — Subtract B from A. Operates component by component.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-subtractvector3"></span>
##### Subtract Vector3

`SubtractVector3` — Subtract B from A. Operates component by component.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-subtractvector4"></span>
##### Subtract Vector4

`SubtractVector4` — Subtract B from A. Operates component by component.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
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

<span id="node-breakvector3"></span>
##### Break Vector3

`BreakVector3` — Expose the vector components on separate output pins.

- **Inputs:** Value `a`: `FloatX3`
- **Outputs:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`

<span id="node-breakvector4"></span>
##### Break Vector4

`BreakVector4` — Expose the vector components on separate output pins.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`

<span id="node-colortovector4"></span>
##### Color to Vector4

`ColorToVector4` — Represent the RGBA lanes as a Vector4.

- **Inputs:** Color `a`: `Color`
- **Outputs:** Implicit definition port: `FloatX4`

<span id="node-composevector4"></span>
##### Compose Vector4

`ComposeVector4` — Assemble four scalar inputs into a Vector4.

- **Inputs:** R `r`: `Float`, G `g`: `Float`, B `b`: `Float`, A `a`: `Float`
- **Outputs:** Value `value`: `FloatX4`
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
- **Settings and defaults:**
  - Channels (x, y, z, w) `channels` (`string`): `"xy"`

<span id="node-maskvector3"></span>
##### Mask Vector3

`MaskVector3` — Select components using the node's component settings.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - Channels (x, y, z, w) `channels` (`string`): `"xyz"`

<span id="node-maskvector4"></span>
##### Mask Vector4

`MaskVector4` — Select components using the node's component settings.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - Channels (x, y, z, w) `channels` (`string`): `"xyzw"`

<span id="node-scalartovector2"></span>
##### Scalar to Vector2

`ScalarToVector2` — Copy a scalar into the vector's components.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `FloatX2`

<span id="node-scalartovector3"></span>
##### Scalar to Vector3

`ScalarToVector3` — Copy a scalar into the vector's components.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `FloatX3`

<span id="node-scalartovector4"></span>
##### Scalar to Vector4

`ScalarToVector4` — Copy a scalar into the vector's components.

- **Inputs:** Value `a`: `Float`
- **Outputs:** Implicit definition port: `FloatX4`

<span id="node-vector2tovector3"></span>
##### Vector2 to Vector3

`Vector2ToVector3` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - Added component fill `fill` (`float`): `0.0`

<span id="node-vector2tovector4"></span>
##### Vector2 to Vector4

`Vector2ToVector4` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX2`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - Added component fill `fill` (`float`): `0.0`

<span id="node-vector3tovector2"></span>
##### Vector3 to Vector2

`Vector3ToVector2` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX2`

<span id="node-vector3tovector4"></span>
##### Vector3 to Vector4

`Vector3ToVector4` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - Added component fill `fill` (`float`): `0.0`

<span id="node-vector4tocolor"></span>
##### Vector4 to Color

`Vector4ToColor` — Represent the four lanes as RGBA.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `Color`

<span id="node-vector4tovector2"></span>
##### Vector4 to Vector2

`Vector4ToVector2` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX2`

<span id="node-vector4tovector3"></span>
##### Vector4 to Vector3

`Vector4ToVector3` — Explicitly convert between vector widths; see the input pins for any added components.

- **Inputs:** Value `a`: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX3`

<span id="family-18-geometry"></span>
#### Geometry

<span id="node-crossvector3"></span>
##### CrossVector3

`CrossVector3` — Return the cross product of two 3D vectors.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-dotvector2"></span>
##### DotVector2

`DotVector2` — Return the dot product as a scalar.

- **Inputs:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-dotvector3"></span>
##### DotVector3

`DotVector3` — Return the dot product as a scalar.

- **Inputs:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-dotvector4"></span>
##### DotVector4

`DotVector4` — Return the dot product as a scalar.

- **Inputs:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-lengthvector2"></span>
##### LengthVector2

`LengthVector2` — Return the Euclidean length as a scalar.

- **Inputs:** A `a`: `FloatX2`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-lengthvector3"></span>
##### LengthVector3

`LengthVector3` — Return the Euclidean length as a scalar.

- **Inputs:** A `a`: `FloatX3`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-lengthvector4"></span>
##### LengthVector4

`LengthVector4` — Return the Euclidean length as a scalar.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-normalizevector2"></span>
##### NormalizeVector2

`NormalizeVector2` — Normalize the vector's direction.

- **Inputs:** A `a`: `FloatX2`
- **Outputs:** Value `value`: `FloatX2`
- **Settings and defaults:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-normalizevector3"></span>
##### NormalizeVector3

`NormalizeVector3` — Normalize the vector's direction.

- **Inputs:** A `a`: `FloatX3`
- **Outputs:** Value `value`: `FloatX3`
- **Settings and defaults:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-normalizevector4"></span>
##### NormalizeVector4

`NormalizeVector4` — Normalize the vector's direction.

- **Inputs:** A `a`: `FloatX4`
- **Outputs:** Value `value`: `FloatX4`
- **Settings and defaults:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="family-10"></span>
### Matrices / Transforms

<span id="node-decomposetransform"></span>
#### Decompose Transform

`DecomposeTransform` — Read position, rotation and scale from a transform matrix.

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** Position `position`: `FloatX3`, Rotation (degrees: X roll, Y pitch, Z yaw) `rotation`: `FloatX3`, Scale (reflection sign on X) `scale`: `FloatX3`, Valid (1=TRS, 0=failure; outputs zero) `valid`: `Float`

<span id="node-extracttrmatrix"></span>
#### Extract TR Matrix (No Scale)

`ExtractTRMatrix` — Extract Translation + Rotation from a Matrix with Scale reset to (1, 1, 1).

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** TR Matrix `value`: `Matrix`

<span id="node-matrixaxes"></span>
#### Matrix Axes

`MatrixAxes` — Splits a transform Matrix into its X, Y and Z axis columns and its translation. For a camera: X = Right, Y = Up, Z = Forward.

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** X Axis `xAxis`: `FloatX3`, Y Axis `yAxis`: `FloatX3`, Z Axis `zAxis`: `FloatX3`, Translation `translation`: `FloatX3`

<span id="node-matrixbreak"></span>
#### Break Matrix

`MatrixBreak` — Expose matrix rows individually.

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** Row 0 `row0`: `FloatX4`, Row 1 `row1`: `FloatX4`, Row 2 `row2`: `FloatX4`, Row 3 `row3`: `FloatX4`

<span id="node-matrixcompose"></span>
#### Compose Matrix

`MatrixCompose` — Assemble a matrix from its rows.

- **Inputs:** Row 0 `row0`: `FloatX4`, Row 1 `row1`: `FloatX4`, Row 2 `row2`: `FloatX4`, Row 3 `row3`: `FloatX4`
- **Outputs:** Matrix `value`: `Matrix`
- **Settings and defaults:**
  - Row 0 `row0` (`vector4`): `[1, 0, 0, 0]`
  - Row 1 `row1` (`vector4`): `[0, 1, 0, 0]`
  - Row 2 `row2` (`vector4`): `[0, 0, 1, 0]`
  - Row 3 `row3` (`vector4`): `[0, 0, 0, 1]`

<span id="node-matrixinverse"></span>
#### Inverse Matrix

`MatrixInverse` — Compute a matrix inverse and check whether it is valid.

- **Inputs:** Matrix `matrix`: `Matrix`
- **Outputs:** Inverse (zero on failure) `value`: `Matrix`, Valid (1=success, 0=failure) `valid`: `Float`

<span id="node-matrixmultiply"></span>
#### Matrix Multiply (Parent x Local)

`MatrixMultiply` — Multiply two matrices in input order.

- **Inputs:** Parent `parent`: `Matrix`, Local `local`: `Matrix`
- **Outputs:** Matrix `value`: `Matrix`

<span id="node-rotatepoint"></span>
#### Rotate Point

`RotatePoint` — Rotate a point about the origin.

- **Inputs:** Point `point`: `FloatX3`, Rotation `rotation`: `FloatX3`
- **Outputs:** Point `value`: `FloatX3`
- **Settings and defaults:**
  - Point `point` (`vector3`): `[0, 0, 0]`
  - Rotation (degrees: X roll, Y pitch, Z yaw) `rotation` (`vector3`): `[0, 0, 0]`

<span id="node-transform"></span>
#### Transform

`Transform` — Build a local matrix from position, rotation and scale. Optional Parent produces Parent × Local (rightmost acts first); disconnected leaves Local unchanged.

- **Inputs:** Position `position`: `FloatX3`, Rotation `rotation`: `FloatX3`, Scale `scale`: `FloatX3`, Parent `parent`: `Matrix`
- **Outputs:** Matrix `value`: `Matrix`
- **Settings and defaults:**
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Rotation (degrees: X roll, Y pitch, Z yaw) `rotation` (`vector3`): `[0, 0, 0]`
  - Scale `scale` (`vector3`): `[1, 1, 1]`
  - Product order (rightmost acts first) `order` (`TransformOrder`): TRS (0) — Options: TRS / TSR / RTS / RST / STR / SRT

<span id="node-transformdirection"></span>
#### Transform Direction

`TransformDirection` — Transform a direction without translation.

- **Inputs:** Matrix `matrix`: `Matrix`, Direction `direction`: `FloatX3`
- **Outputs:** Direction `value`: `FloatX3`, W `w`: `Float`
- **Settings and defaults:**
  - Direction `direction` (`vector3`): `[0, 0, 1]`

<span id="node-transformpoint"></span>
#### Transform Point

`TransformPoint` — Transform a point, including translation.

- **Inputs:** Matrix `matrix`: `Matrix`, Point (W=1) `point`: `FloatX3`
- **Outputs:** Point `value`: `FloatX3`, W `w`: `Float`
- **Settings and defaults:**
  - Point `point` (`vector3`): `[0, 0, 0]`

<span id="node-translatepoint"></span>
#### Translate Point

`TranslatePoint` — Offset a point by a translation.

- **Inputs:** Point `point`: `FloatX3`, Offset `translation`: `FloatX3`
- **Outputs:** Point `value`: `FloatX3`
- **Settings and defaults:**
  - Point `point` (`vector3`): `[0, 0, 0]`
  - Translation `translation` (`vector3`): `[0, 0, 0]`

<span id="family-12"></span>
### Orientation

<span id="node-currentcamera"></span>
#### Current Camera

`CurrentCamera` — The effect camera supplied by the game for simulation, as a world Matrix in effect space (columns: Right, Up, Forward, Position) and Valid. Use Matrix Axes or Decompose Transform to read position and axes. Per-view drawing uses Render View in a Render Graph.

- **Inputs:** None
- **Outputs:** Camera Matrix `matrix`: `Matrix`, Valid `valid`: `Float`

<span id="family-group-quaternion"></span>
### Quaternion

<span id="node-quaternionaxisangle"></span>
#### Quaternion Axis Angle

`QuaternionAxisAngle` — Normalize Axis and rotate right-handed by Angle in degrees. Zero axis fails, even for zero angle. Euler X/Y use the opposite angle sign.

- **Inputs:** Axis `axis`: `FloatX3`, Angle (degrees) `angle`: `Float`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Settings and defaults:**
  - Axis `axis` (`vector3`): `[0, 0, 1]`
  - Angle (degrees) `angle` (`float`): `0`

<span id="node-quaternioncompose"></span>
#### Quaternion Compose XYZW

`QuaternionCompose` — Construct raw FloatX4 XYZW from four scalars, without normalization. W defaults to 1; zero is not a valid rotation.

- **Inputs:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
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
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionfromeuler"></span>
#### Quaternion From Euler

`QuaternionFromEuler` — Degrees, matching LIBERA matrices: Rz(Yaw)*Ry(-Pitch)*Rx(-Roll). Produces XYZW, not Euler vector components.

- **Inputs:** Roll Pitch Yaw (degrees) `euler`: `FloatX3`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Settings and defaults:**
  - Roll X / Pitch Y / Yaw Z (degrees) `euler` (`vector3`): `[0, 0, 0]`

<span id="node-quaternionidentity"></span>
#### Quaternion Identity

`QuaternionIdentity` — No rotation: FloatX4 XYZW = (0,0,0,1). Use Break Vector4 to read individual X/Y/Z/W pins.

- **Inputs:** None
- **Outputs:** Quaternion XYZW `value`: `FloatX4`

<span id="node-quaternioninverse"></span>
#### Quaternion Inverse

`QuaternionInverse` — Return conjugate(q)/length(q)^2, including non-unit inputs. Zero fails.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionmultiply"></span>
#### Quaternion Multiply

`QuaternionMultiply` — Hamilton product A*B: apply B first, then A. No automatic normalization or vector rotation.

- **Inputs:** A (applied second) `a`: `FloatX4`, B (applied first) `b`: `FloatX4`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Settings and defaults:**
  - A (applied second) `a` (`vector4`): `[0, 0, 0, 1]`
  - B (applied first) `b` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionnormalize"></span>
#### Quaternion Normalize

`QuaternionNormalize` — Normalize XYZW robustly; a zero quaternion fails instead of becoming identity.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionrotatevector"></span>
#### Quaternion Rotate Vector

`QuaternionRotateVector` — Explicitly rotate a vector by normalized XYZW, without translation or scale. Zero quaternion fails.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`, Vector `vector`: `FloatX3`
- **Outputs:** Rotated Vector `value`: `FloatX3`
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`
  - Vector `vector` (`vector3`): `[1, 0, 0]`

<span id="node-quaternionslerp"></span>
#### Quaternion Slerp

`QuaternionSlerp` — Normalize both endpoints and use the shortest rotation arc. Clamp T to 0..1; handle q/-q and nearly identical endpoints. Zero endpoints fail.

- **Inputs:** From XYZW `a`: `FloatX4`, To XYZW `b`: `FloatX4`, T (0..1) `t`: `Float`
- **Outputs:** Quaternion XYZW `value`: `FloatX4`
- **Settings and defaults:**
  - From (XYZW) `a` (`vector4`): `[0, 0, 0, 1]`
  - To (XYZW) `b` (`vector4`): `[0, 0, 0, 1]`
  - T (0..1) `t` (`float`): `0.5`

<span id="node-quaterniontoeuler"></span>
#### Quaternion To Euler

`QuaternionToEuler` — Normalize XYZW and return matrix-compatible Roll/Pitch/Yaw degrees. At gimbal lock Roll is zero; zero quaternion fails.

- **Inputs:** Quaternion XYZW `q`: `FloatX4`
- **Outputs:** Roll Pitch Yaw (degrees) `value`: `FloatX3`
- **Settings and defaults:**
  - Quaternion (XYZW) `q` (`vector4`): `[0, 0, 0, 1]`

<span id="family-group-random"></span>
### Random

<span id="node-randomfloat"></span>
#### Random Float

`RandomFloat` — Stateless Seed/SampleIndex sampling between Min and Max; reversed bounds swap. Both identifiers must be integers 0..4294967295, carried on Float pins.

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min `min`: `Float`, Max `max`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`
  - Min `min` (`float`): `0`
  - Max `max` (`float`): `1`

<span id="node-randominsphere"></span>
#### Random In Sphere

`RandomInSphere` — Stateless point in the unit ball with volume-weighted cube-root radius. Seed/SampleIndex are unsigned 32-bit integer-valued Floats.

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`
- **Outputs:** Point `value`: `FloatX3`
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`

<span id="node-randomint"></span>
#### Random Integer (Float)

`RandomInt` — Integer-valued Float in inclusive Min..Max; reversed bounds swap. Bounds must be signed 32-bit integers. Rejection removes modulo mapping bias. Use Float To Int32 explicitly.

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min (inclusive integer) `min`: `Float`, Max (inclusive integer) `max`: `Float`
- **Outputs:** Integer (Float) `value`: `Float`
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`
  - Min (inclusive integer) `min` (`float`): `0`
  - Max (inclusive integer) `max` (`float`): `10`

<span id="node-randomunitsphere"></span>
#### Random Unit Sphere

`RandomUnitSphere` — Stateless direction on the unit sphere, using equal-area Z/azimuth sampling. Seed/SampleIndex are unsigned 32-bit integer-valued Floats.

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`
- **Outputs:** Unit Direction `value`: `FloatX3`
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`

<span id="node-randomvector3"></span>
#### Random Vector3

`RandomVector3` — Stateless XYZ box sampling with distinct component streams. Reversed Min/Max components swap independently. Seed/SampleIndex are unsigned 32-bit integer-valued Floats.

- **Inputs:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min XYZ `min`: `FloatX3`, Max XYZ `max`: `FloatX3`
- **Outputs:** Vector `value`: `FloatX3`
- **Settings and defaults:**
  - Seed (integer 0..4294967295) `seed` (`float`): `0`
  - Sample Index (integer 0..4294967295) `sampleIndex` (`float`): `0`
  - Min XYZ `min` (`vector3`): `[0, 0, 0]`
  - Max XYZ `max` (`vector3`): `[1, 1, 1]`

<span id="family-0"></span>
### Curve nodes

<span id="node-floatfcurve"></span>
#### Float F-Curve

`FloatFCurve` — Sample an editable curve to produce a numeric value.

- **Inputs:** Time `time`: `Float`
- **Outputs:** Implicit definition port: `Float`


<span id="category-composition"></span>
## Groups and host I/O

<span id="family-4"></span>
### Graph nodes

<span id="node-graphgroup"></span>
#### Graph Group

`GraphGroup` — Organize graph contents and expose a group boundary.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`

<span id="node-spawnablegroup"></span>
#### Spawnable Group

`SpawnableGroup` — Double-click to edit the spawned instance. Then fires immediately on Spawn; Destroy fires only on natural expiry, not manual stop.

- **Inputs:** Spawn `spawn`: `Signal`
- **Outputs:** Then (immediate) `then`: `Signal`, Destroy (natural) `destroy`: `Signal`

<span id="family-5"></span>
### Group boundary

<span id="node-groupinputbool"></span>
#### Group Input (Bool)

`GroupInputBool` — Define a value input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Bool`
- **Settings and defaults:**
  - Default `value` (`bool`): `false`

<span id="node-groupinputcolor"></span>
#### Group Input (Color)

`GroupInputColor` — Define a value input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Color`
- **Settings and defaults:**
  - Default `value` (`color`): `[0, 0, 0, 1]`

<span id="node-groupinputfloat"></span>
#### Group Input (Float)

`GroupInputFloat` — Define a value input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Default `value` (`float`): `0`

<span id="node-groupinputint32"></span>
#### Group Input (Int32)

`GroupInputInt32` — Define a value input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Int32`
- **Settings and defaults:**
  - Default `value` (`int`): `0`

<span id="node-groupinputmatrix"></span>
#### Group Input (Matrix)

`GroupInputMatrix` — Define a value input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Matrix`

<span id="node-groupinputsignal"></span>
#### Group Input (Signal)

`GroupInputSignal` — Define a signal input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Signal`

<span id="node-groupinputvector2"></span>
#### Group Input (Vector2)

`GroupInputVector2` — Define a value input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX2`
- **Settings and defaults:**
  - Default `value` (`vector2`): `[0, 0]`

<span id="node-groupinputvector3"></span>
#### Group Input (Vector3)

`GroupInputVector3` — Define a value input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-groupinputvector4"></span>
#### Group Input (Vector4)

`GroupInputVector4` — Define a value input at the boundary of the containing Group.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-groupoutputbool"></span>
#### Group Output (Bool)

`GroupOutputBool` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Bool`
- **Outputs:** None
- **Settings and defaults:**
  - Default `value` (`bool`): `false`

<span id="node-groupoutputcolor"></span>
#### Group Output (Color)

`GroupOutputColor` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Color`
- **Outputs:** None
- **Settings and defaults:**
  - Default `value` (`color`): `[0, 0, 0, 1]`

<span id="node-groupoutputfloat"></span>
#### Group Output (Float)

`GroupOutputFloat` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** None
- **Settings and defaults:**
  - Default `value` (`float`): `0`

<span id="node-groupoutputint32"></span>
#### Group Output (Int32)

`GroupOutputInt32` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Int32`
- **Outputs:** None
- **Settings and defaults:**
  - Default `value` (`int`): `0`

<span id="node-groupoutputmatrix"></span>
#### Group Output (Matrix)

`GroupOutputMatrix` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Matrix`
- **Outputs:** None

<span id="node-groupoutputsignal"></span>
#### Group Output (Signal)

`GroupOutputSignal` — Define a signal output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** None

<span id="node-groupoutputvector2"></span>
#### Group Output (Vector2)

`GroupOutputVector2` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `FloatX2`
- **Outputs:** None
- **Settings and defaults:**
  - Default `value` (`vector2`): `[0, 0]`

<span id="node-groupoutputvector3"></span>
#### Group Output (Vector3)

`GroupOutputVector3` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `FloatX3`
- **Outputs:** None
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-groupoutputvector4"></span>
#### Group Output (Vector4)

`GroupOutputVector4` — Define a value output at the boundary of the containing Group.

- **Inputs:** Implicit definition port: `FloatX4`
- **Outputs:** None
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="family-3"></span>
### Game I/O

<span id="node-inputproperty"></span>
#### Input Property

`InputProperty` — Define a value input at the boundary of the effect root and host.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Type `valueType` (`PropertyValueType`): Float (0) — Options: Float / Vector2 / Vector3 / Vector4 / Color / Matrix / Bool

<span id="node-inputsignal"></span>
#### Input Signal

`InputSignal` — Define a signal input at the boundary of the effect root and host.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Name `name` (`string`): `""`

<span id="node-outputproperty"></span>
#### Output Property

`OutputProperty` — Define a value output at the boundary of the effect root and host.

- **Inputs:** Value `value`: `Float`
- **Outputs:** None
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Type `valueType` (`PropertyValueType`): Float (0) — Options: Float / Vector2 / Vector3 / Vector4 / Color / Matrix / Bool

<span id="node-outputsignal"></span>
#### Output Signal

`OutputSignal` — Define a signal output at the boundary of the effect root and host.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Settings and defaults:**
  - Name `name` (`string`): `""`

<span id="family-6"></span>
### Instance Game I/O

<span id="node-instanceinputproperty"></span>
#### Instance Input Property

`InstanceInputProperty` — Define a value input at the boundary of a spawned instance and host.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Type `valueType` (`PropertyValueType`): Float (0) — Options: Float / Vector2 / Vector3 / Vector4 / Color / Matrix / Bool

<span id="node-instanceinputsignal"></span>
#### Instance Input Signal

`InstanceInputSignal` — Define a signal input at the boundary of a spawned instance and host.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Name `name` (`string`): `""`

<span id="node-instanceoutputproperty"></span>
#### Instance Output Property

`InstanceOutputProperty` — Define a value output at the boundary of a spawned instance and host.

- **Inputs:** Value `value`: `Float`
- **Outputs:** None
- **Settings and defaults:**
  - Name `name` (`string`): `""`
  - Type `valueType` (`PropertyValueType`): Float (0) — Options: Float / Vector2 / Vector3 / Vector4 / Color / Matrix / Bool

<span id="node-instanceoutputsignal"></span>
#### Instance Output Signal

`InstanceOutputSignal` — Define a signal output at the boundary of a spawned instance and host.

- **Inputs:** Signal `signal`: `Signal`
- **Outputs:** None
- **Settings and defaults:**
  - Name `name` (`string`): `""`

<span id="family-11"></span>
### Host transforms

<span id="node-ownermatrix"></span>
#### Owner Matrix

`OwnerMatrix` — Read the owner transform supplied by the host.

- **Inputs:** Implicit definition port: `Matrix`
- **Outputs:** Matrix `value`: `Matrix`

<span id="node-source"></span>
#### Source

`Source` — Reads one bone from the current animated pose. Target is the effect owner or an explicitly registered key; no scene-wide search is performed. Bone Local is relative to the parent bone, Component is relative to the target component, and World is the engine world transform. Check Valid before using Matrix.

- **Inputs:** Implicit definition port: `Matrix`
- **Outputs:** Matrix `value`: `Matrix`, Valid `valid`: `Float`
- **Settings and defaults:**
  - Target `target` (`SourceTarget`): Owner (0) — Options: Owner / Registered key
  - Registered key `key` (`string`): `""`
  - Bone path `bone` (`string`): `""`
  - Space `space` (`SourceSpace`): Bone Local (parent-relative) (0) — Options: Bone Local (parent-relative) / Component / World


<span id="category-visuals"></span>
## Rendering and particles

<span id="family-14"></span>
### Rendering

<span id="node-cpuparticlemodeldraw"></span>
#### CPU Model Renderer

`CpuParticleModelDraw` — Draws a model at each live CPU particle. Pick the model and its materials in the Inspector. Its Render Graph sets position, axes, scale and color. The color reaches the material as per-instance custom data (Unreal PerInstanceCustomData 0-3, Godot INSTANCE_CUSTOM, Unity _LiberaCustomData).

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Model `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"[]"`

<span id="node-cpuparticlespriteanimationdraw"></span>
#### CPU Sprite Animation Renderer

`CpuParticleSpriteAnimationDraw` — Draws all live CPU particles in a batch. Connect a Material and set blend mode and positive draw scale. Use FlipbookUV in Procedural Material for atlas animation.

- **Inputs:** Material `material`: `Material`
- **Outputs:** None
- **Settings and defaults:**
  - Sprite animation data `spriteData` (`spriteData`): `{}`
  - Sprite composition data `compositionData` (`string`): `""`
  - Blend mode `blendMode` (`string`): `"Alpha"`
  - Draw scale `drawScale` (`float`): `1`

<span id="node-cpuparticlespritedraw"></span>
#### CPU Sprite Renderer

`CpuParticleSpriteDraw` — Draws all live CPU particles in a batch. Connect a Material and set blend mode and positive draw scale. Use FlipbookUV in Procedural Material for atlas animation.

- **Inputs:** Material `material`: `Material`
- **Outputs:** None
- **Settings and defaults:**
  - Blend mode `blendMode` (`string`): `"Alpha"`
  - Draw scale `drawScale` (`float`): `1`

<span id="node-directdraw"></span>
#### Direct Draw

`DirectDraw` — Draws once at its Draw Matrix with renderer cards. Each renderer has a Render Graph. Open it to see its renderers.

- **Inputs:** Draw Matrix `drawMatrix`: `Matrix`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Write to World Field `fieldWrite` (`bool`): `false`

<span id="node-enginematerial"></span>
#### Engine Material

`EngineMaterial` — Bind an engine material asset and its dynamic parameters to a renderer Material input.

- **Inputs:** None
- **Outputs:** Material `value`: `Material`
- **Settings and defaults:**
  - Material schema `materialSchema` (`string`): `"[]"`

<span id="node-modeldraw"></span>
#### Model Draw

`ModelDraw` — Submit a model draw using resources bound in the host engine.

- **Inputs:** Procedural Model `proceduralModel`: `ProceduralModel`, Material `proceduralMaterial`: `Material`, Position `position`: `FloatX3`, Rotation `rotation`: `FloatX3`, Scale `scale`: `FloatX3`, Tint `tint`: `FloatX4`
- **Outputs:** Implicit definition port: `RenderInstance`
- **Settings and defaults:**
  - Model `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"[]"`
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Rotation (degrees) `rotation` (`vector3`): `[0, 0, 0]`
  - Scale `scale` (`vector3`): `[1, 1, 1]`
  - Tint `tint` (`vector4`): `[1, 1, 1, 1]`

<span id="node-ribbondraw"></span>
#### Ribbon Draw

`RibbonDraw` — Draws a textured ribbon from a connected point list or position history, with width, tint, facing, single/cross and UV controls.

- **Inputs:** Points `points`: `RibbonPoints`, Procedural Material `proceduralMaterial`: `Material`, Width multiplier `width`: `Float`, Tint `tint`: `FloatX4`, Draw Matrix `drawMatrix`: `Matrix`
- **Outputs:** Implicit definition port: `RenderInstance`
- **Settings and defaults:**
  - Topology `topology` (`string`): `""`
  - Texture `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"[]"`
  - Width multiplier `width` (`float`): `1`
  - Tint `tint` (`vector4`): `[1, 1, 1, 1]`
  - Camera facing `cameraFacing` (`bool`): `true`
  - Cross ribbon (2 planes) `crossRibbon` (`bool`): `false`
  - Fixed up `up` (`vector3`): `[0, 1, 0]`
  - Repeat UV `repeat` (`bool`): `false`
  - Repeat length `repeatLength` (`float`): `1`
  - Additive (GPU particles) `additive` (`bool`): `false`

<span id="node-spriteanimation"></span>
#### Sprite Animation

`SpriteAnimation` — Select a frame from an authored sprite animation.

- **Inputs:** Position `position`: `FloatX3`, Rotation `rotation`: `FloatX3`, Scale `scale`: `FloatX3`, Tint `tint`: `FloatX4`, Frame `frame`: `Float`
- **Outputs:** Implicit definition port: `RenderInstance`
- **Settings and defaults:**
  - Texture `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"[]"`
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Rotation (degrees) `rotation` (`vector3`): `[0, 0, 0]`
  - Scale `scale` (`vector3`): `[1, 1, 1]`
  - Tint `tint` (`vector4`): `[1, 1, 1, 1]`
  - Frame (-1 = time) `frame` (`float`): `-1`
  - Columns `columns` (`int`): `1`
  - Rows `rows` (`int`): `1`
  - Frames / second `fps` (`float`): `12`
  - Animate `playing` (`bool`): `true`
  - Billboard `billboard` (`bool`): `true`
  - Sprite animation data `spriteData` (`spriteData`): `{}`

<span id="node-spritecomposition"></span>
#### Sprite Composition

`SpriteComposition` — Use an authored multi-part sprite composition.

- **Inputs:** Tint `tint`: `FloatX4`
- **Outputs:** Implicit definition port: `RenderInstance`
- **Settings and defaults:**
  - Texture `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"[]"`
  - Composition data `compositionData` (`string`): `""`
  - Tint `tint` (`vector4`): `[1, 1, 1, 1]`

<span id="node-spritedraw"></span>
#### Sprite Draw

`SpriteDraw` — Submit a sprite draw using host-engine resources.

- **Inputs:** Position `position`: `FloatX3`, Rotation `rotation`: `FloatX3`, Scale `scale`: `FloatX3`, Tint `tint`: `FloatX4`, Frame `frame`: `Float`
- **Outputs:** Implicit definition port: `RenderInstance`
- **Settings and defaults:**
  - Texture `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"[]"`
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Rotation (degrees) `rotation` (`vector3`): `[0, 0, 0]`
  - Scale `scale` (`vector3`): `[1, 1, 1]`
  - Tint `tint` (`vector4`): `[1, 1, 1, 1]`
  - Frame (-1 = time) `frame` (`float`): `0`
  - Columns `columns` (`int`): `1`
  - Rows `rows` (`int`): `1`
  - Frames / second `fps` (`float`): `12`
  - Animate `playing` (`bool`): `false`
  - Billboard `billboard` (`bool`): `true`
  - Sprite animation data `spriteData` (`spriteData`): `{}`

<span id="family-group-ribbon"></span>
### Ribbon

<span id="node-ribbonpointhistory"></span>
#### Ribbon Point History

`RibbonPointHistory` — Samples position, width and color over time to provide a capacity- and age-bounded trail to a Ribbon Draw.

- **Inputs:** Position `position`: `FloatX3`, Width `width`: `Float`, Color `color`: `FloatX4`
- **Outputs:** Implicit definition port: `RibbonPoints`
- **Settings and defaults:**
  - Source name `sourceName` (`string`): `""`
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Width `width` (`float`): `1`
  - Color `color` (`vector4`): `[1, 1, 1, 1]`
  - Capacity `capacity` (`int`): `64`
  - Maximum age (seconds) `maxAge` (`float`): `1`

<span id="node-ribbonpointlist"></span>
#### Ribbon Point List

`RibbonPointList` — Provides an ordered list of positions for a Ribbon Draw; add or remove Position pins (2-64) on the node or inspector to connect them dynamically.

- **Inputs:** Position 0–63 `position0..63`: `FloatX3` (dynamic 2–64, default 2)
- **Outputs:** Implicit definition port: `RibbonPoints`
- **Settings and defaults:**
  - Source name `sourceName` (`string`): `""`

<span id="family-group-emitters"></span>
### Emitters

<span id="node-cpuparticleemitterbox"></span>
#### Emitter Box Position

`CpuParticleEmitterBox` — Samples an emitter position deterministically from the system Seed and the current particle ID. Connect to Set Particle Position in Spawn. Box uses half extents, Sphere samples volume, Circle samples its XY circumference.

- **Inputs:** Center `center`: `FloatX3`, Half extent `extent`: `FloatX3`
- **Outputs:** Position `value`: `FloatX3`, Normal `normal`: `FloatX3`
- **Settings and defaults:**
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Half extent `extent` (`vector3`): `[1, 1, 1]`

<span id="node-cpuparticleemittercircle"></span>
#### Emitter Circle Position

`CpuParticleEmitterCircle` — Samples an emitter position deterministically from the system Seed and the current particle ID. Connect to Set Particle Position in Spawn. Box uses half extents, Sphere samples volume, Circle samples its XY circumference.

- **Inputs:** Center `center`: `FloatX3`, Radius (XY) `radius`: `Float`
- **Outputs:** Position `value`: `FloatX3`, Normal `normal`: `FloatX3`
- **Settings and defaults:**
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Radius `radius` (`float`): `1`

<span id="node-cpuparticleemittersphere"></span>
#### Emitter Sphere Position

`CpuParticleEmitterSphere` — Samples an emitter position deterministically from the system Seed and the current particle ID. Connect to Set Particle Position in Spawn. Box uses half extents, Sphere samples volume, Circle samples its XY circumference.

- **Inputs:** Center `center`: `FloatX3`, Radius `radius`: `Float`
- **Outputs:** Position `value`: `FloatX3`, Normal `normal`: `FloatX3`
- **Settings and defaults:**
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Radius `radius` (`float`): `1`

<span id="node-cpuparticlemeshcolor"></span>
#### Mesh Surface Color

`CpuParticleMeshColor` — Read the interpolated linear vertex color at the sampled mesh surface point. This does not sample a texture.

- **Inputs:** Triangle `triangle`: `Float`
- **Outputs:** Color `value`: `Color`
- **Settings and defaults:**
  - Triangle `triangle` (`float`): `-1`

<span id="node-cpuparticlemeshnormal"></span>
#### Mesh Surface Normal

`CpuParticleMeshNormal` — Read the interpolated source-space normal at the sampled mesh surface point.

- **Inputs:** Triangle `triangle`: `Float`
- **Outputs:** Normal `value`: `FloatX3`
- **Settings and defaults:**
  - Triangle `triangle` (`float`): `-1`

<span id="node-cpuparticlemeshposition"></span>
#### Mesh Surface Position

`CpuParticleMeshPosition` — Sample a mesh surface position (weighted by triangle area, or a specific Triangle index when >= 0). Connect a Procedural Model to the CPU Particle's Emitter Mesh input.

- **Inputs:** Triangle `triangle`: `Float`
- **Outputs:** Position `value`: `FloatX3`
- **Settings and defaults:**
  - Triangle `triangle` (`float`): `-1`

<span id="node-cpuparticlemeshtrianglecount"></span>
#### Mesh Triangle Count

`CpuParticleMeshTriangleCount` — Return the triangle count of the connected Emitter Mesh (0 when unconnected).

- **Inputs:** None
- **Outputs:** Triangle Count `value`: `Float`

<span id="node-cpuparticlemeshuv"></span>
#### Mesh Surface UV

`CpuParticleMeshUV` — Read interpolated UV coordinates at the sampled mesh surface point.

- **Inputs:** Triangle `triangle`: `Float`
- **Outputs:** UV `value`: `FloatX2`
- **Settings and defaults:**
  - Triangle `triangle` (`float`): `-1`

<span id="node-cpuparticlemeshvertexcolor"></span>
#### Mesh Vertex Color

`CpuParticleMeshVertexColor` — Read the linear vertex color at the sampled or specified Vertex index.

- **Inputs:** Vertex `vertex`: `Float`
- **Outputs:** Color `value`: `Color`
- **Settings and defaults:**
  - Vertex `vertex` (`float`): `-1`

<span id="node-cpuparticlemeshvertexcount"></span>
#### Mesh Vertex Count

`CpuParticleMeshVertexCount` — Return the vertex count of the connected Emitter Mesh (0 when unconnected).

- **Inputs:** None
- **Outputs:** Vertex Count `value`: `Float`

<span id="node-cpuparticlemeshvertexnormal"></span>
#### Mesh Vertex Normal

`CpuParticleMeshVertexNormal` — Read the source-space vertex normal at the sampled or specified Vertex index.

- **Inputs:** Vertex `vertex`: `Float`
- **Outputs:** Normal `value`: `FloatX3`
- **Settings and defaults:**
  - Vertex `vertex` (`float`): `-1`

<span id="node-cpuparticlemeshvertexposition"></span>
#### Mesh Vertex Position

`CpuParticleMeshVertexPosition` — Sample a mesh vertex position (random when Vertex < 0, or a specific Vertex index when >= 0) from the connected Emitter Mesh.

- **Inputs:** Vertex `vertex`: `Float`
- **Outputs:** Position `value`: `FloatX3`
- **Settings and defaults:**
  - Vertex `vertex` (`float`): `-1`

<span id="node-cpuparticlemeshvertexuv"></span>
#### Mesh Vertex UV

`CpuParticleMeshVertexUV` — Read the vertex UV coordinates at the sampled or specified Vertex index.

- **Inputs:** Vertex `vertex`: `Float`
- **Outputs:** UV `value`: `FloatX2`
- **Settings and defaults:**
  - Vertex `vertex` (`float`): `-1`

<span id="node-emitterburst"></span>
#### Emitter Burst

`EmitterBurst` — Each incoming Signal adds a fixed particle count to this legacy node's cumulative output. Add the output to Spawn requests inside Emission. Use the Emission Burst node for a dynamically connected Count.

- **Inputs:** Emit `trigger`: `Signal`
- **Outputs:** Emitted total `value`: `Float`
- **Settings and defaults:**
  - Particles per arrival `count` (`float`): `10`

<span id="node-emitterrate"></span>
#### Emitter Rate

`EmitterRate` — Integrates particles per second into a cumulative requested count. Fractional counts accumulate per emitter instance; repeated evaluation at the same time does not emit twice. Add the output to Spawn requests inside Emission. No update Signal is required.

- **Inputs:** Particles / second `rate`: `Float`
- **Outputs:** Emitted total `value`: `Float`
- **Settings and defaults:**
  - Particles / second `rate` (`float`): `30`

<span id="family-group-cpu-particles"></span>
### CPU Particles

<span id="node-cpuparticle"></span>
#### CPU Particle

`CpuParticle` — Simulates a bounded CPU particle pool. Open Spawn and Update child graphs; ordinary CPU values and Signals run separately for each particle. Requires the matching updated SDK.

- **Inputs:** Emitter Matrix `emitterMatrix`: `Matrix`, Draw Matrix `drawMatrix`: `Matrix`
- **Outputs:** None
- **Settings and defaults:**
  - Source name `sourceName` (`string`): `""`
  - Write to World Field `fieldWrite` (`bool`): `false`
  - Particle capacity `capacity` (`int`): `1024`
  - Seed `seed` (`float`): `1`
  - Event queue size `queueCapacity` (`int`): `4096`

<span id="node-cpuparticleage"></span>
#### Particle Age

`CpuParticleAge` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Age `value`: `Float`

<span id="node-cpuparticleattributesinput"></span>
#### Particle Stage Input

`CpuParticleAttributesInput` — Reads the current particle's attributes at the start of a CPU Spawn/Update stage.

- **Inputs:** None
- **Outputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`, Step Delta `stepDelta`: `Float`, ID `id`: `Float`, Seed `seed`: `Float`, Custom 0–∞ `custom0..∞`: `Float` (dynamic 0–∞, default 0)

<span id="node-cpuparticleattributesoutput"></span>
#### Particle Stage Output

`CpuParticleAttributesOutput` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`, Custom 0–∞ `custom0..∞`: `Float` (dynamic 0–∞, default 0)
- **Outputs:** Then `then`: `Signal`

<span id="node-cpuparticleburst"></span>
#### Burst

`CpuParticleBurst` — Burst

- **Inputs:** Burst `signal`: `Signal`, Burst count `burstCount`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Burst count `burstCount` (`float`): `0`

<span id="node-cpuparticlecolor"></span>
#### Particle Color

`CpuParticleColor` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Color `value`: `Color`

<span id="node-cpuparticlecustomread"></span>
#### Particle Custom Attribute

`CpuParticleCustomRead` — Reads the current particle's attributes at the start of a CPU Spawn/Update stage.

- **Inputs:** Slot `slot`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Slot `slot` (`int`): `0`

<span id="node-cpuparticlecustomwrite"></span>
#### Set Particle Custom Attribute

`CpuParticleCustomWrite` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Slot `slot`: `Float`, Value `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Slot `slot` (`int`): `0`
  - Value `value` (`float`): `0`

<span id="node-cpuparticledeltaposition"></span>
#### Emitter Delta Position

`CpuParticleDeltaPosition` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Delta Position `value`: `FloatX3`

<span id="node-cpuparticledeltarow0"></span>
#### Emitter Delta Row 0 (Legacy)

`CpuParticleDeltaRow0` — Legacy emitter delta row, retained for existing graphs. For new wiring, use Emitter Input → Delta Matrix. If individual rows are needed, connect it to Break Matrix and use the matching Row output. Existing connections are not changed automatically.

- **Inputs:** None
- **Outputs:** Row 0 `value`: `FloatX4`

<span id="node-cpuparticledeltarow1"></span>
#### Emitter Delta Row 1 (Legacy)

`CpuParticleDeltaRow1` — Legacy emitter delta row, retained for existing graphs. For new wiring, use Emitter Input → Delta Matrix. If individual rows are needed, connect it to Break Matrix and use the matching Row output. Existing connections are not changed automatically.

- **Inputs:** None
- **Outputs:** Row 1 `value`: `FloatX4`

<span id="node-cpuparticledeltarow2"></span>
#### Emitter Delta Row 2 (Legacy)

`CpuParticleDeltaRow2` — Legacy emitter delta row, retained for existing graphs. For new wiring, use Emitter Input → Delta Matrix. If individual rows are needed, connect it to Break Matrix and use the matching Row output. Existing connections are not changed automatically.

- **Inputs:** None
- **Outputs:** Row 2 `value`: `FloatX4`

<span id="node-cpuparticledeltarow3"></span>
#### Emitter Delta Row 3 (Legacy)

`CpuParticleDeltaRow3` — Legacy emitter delta row, retained for existing graphs. For new wiring, use Emitter Input → Delta Matrix. If individual rows are needed, connect it to Break Matrix and use the matching Row output. Existing connections are not changed automatically.

- **Inputs:** None
- **Outputs:** Row 3 `value`: `FloatX4`

<span id="node-cpuparticleemitterinput"></span>
#### Emitter Input

`CpuParticleEmitterInput` — Reads emitter-level attributes in a CPU Spawn/Update stage. Delta Matrix is the emitter's transform change since the preceding simulation step; connect it directly to a Matrix input.

- **Inputs:** None
- **Outputs:** Emitter Matrix `matrix`: `Matrix`, Delta Matrix `deltaMatrix`: `Matrix`, Effect Time `time`: `Float`, Seed `seed`: `Float`, Rate `rate`: `Float`, Capacity `capacity`: `Float`

<span id="node-cpuparticlegetmeshinfo"></span>
#### Get Mesh Info

`CpuParticleGetMeshInfo` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** Mesh `mesh`: `ProceduralModel`
- **Outputs:** Vertex Count `vertexCount`: `Float`, Triangle Count `triangleCount`: `Float`, Surface Position `surfacePosition`: `FloatX3`, Surface Normal `surfaceNormal`: `FloatX3`, Surface UV `surfaceUv`: `FloatX2`, Vertex Position `vertexPosition`: `FloatX3`, Vertex Normal `vertexNormal`: `FloatX3`

<span id="node-cpuparticleid"></span>
#### Particle ID

`CpuParticleId` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** ID (UInt32 sample index) `value`: `Float`

<span id="node-cpuparticleinputbool"></span>
#### Particle Input Bool

`CpuParticleInputBool` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Bool`
- **Settings and defaults:**
  - Default `value` (`bool`): `false`

<span id="node-cpuparticleinputfloat"></span>
#### Particle Input Float

`CpuParticleInputFloat` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Default `value` (`float`): `0`

<span id="node-cpuparticleinputmaterial"></span>
#### Particle Input Material

`CpuParticleInputMaterial` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Material `value`: `Material`

<span id="node-cpuparticleinputmesh"></span>
#### Particle Input Mesh

`CpuParticleInputMesh` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Mesh `value`: `ProceduralModel`

<span id="node-cpuparticleinputsignal"></span>
#### Particle Input Signal

`CpuParticleInputSignal` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `Signal`

<span id="node-cpuparticleinputvector3"></span>
#### Particle Input Vector3

`CpuParticleInputVector3` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleinputvector4"></span>
#### Particle Input Vector4

`CpuParticleInputVector4` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** None
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-cpuparticleintegratemotion"></span>
#### Integrate Motion

`CpuParticleIntegrateMotion` — Pure data-flow motion integration: computes Velocity + Acceleration * Delta and Position + NewVelocity * Delta, then outputs Position and Velocity for Particle Stage Output.

- **Inputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Acceleration `acceleration`: `FloatX3`, Delta `delta`: `Float`
- **Outputs:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`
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

<span id="node-cpuparticlemove"></span>
#### Move Particle

`CpuParticleMove` — On Signal arrival, applies velocity += acceleration * stepDelta, then position += velocity * stepDelta. Connect the CPU Stage Event in Update.

- **Inputs:** Update `signal`: `Signal`, Acceleration `acceleration`: `FloatX3`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Acceleration `acceleration` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleneighbors"></span>
#### Nearby Particles

`CpuParticleNeighbors` — Finds other live particles of this CPU Particle within Radius of this particle's current position (strictly closer than Radius, excluding itself), using the step-start snapshot. Count, Found, Nearest ID (0 if none; usable with Read Particle By ID), Nearest Distance (Radius if none) and Center (average neighbor position; this particle's position if none). Search Limit (1-65536) bounds the cells and particles examined per particle; when it is reached, Complete is false and results cover only the examined particles. Costs nothing unless placed in a stage.

- **Inputs:** Radius `radius`: `Float`
- **Outputs:** Count `count`: `Float`, Found `found`: `Bool`, Nearest ID `nearestId`: `Float`, Nearest Distance `nearestDistance`: `Float`, Center `center`: `FloatX3`, Complete `complete`: `Bool`
- **Settings and defaults:**
  - Radius `radius` (`float`): `1`
  - Search Limit `searchLimit` (`int`): `256`

<span id="node-cpuparticleoutputbool"></span>
#### Particle Output Bool

`CpuParticleOutputBool` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `Bool`
- **Outputs:** Implicit definition port: `Bool`
- **Settings and defaults:**
  - Default `value` (`bool`): `false`

<span id="node-cpuparticleoutputfloat"></span>
#### Particle Output Float

`CpuParticleOutputFloat` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Default `value` (`float`): `0`

<span id="node-cpuparticleoutputsignal"></span>
#### Particle Output Signal

`CpuParticleOutputSignal` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `Signal`
- **Outputs:** Implicit definition port: `Signal`

<span id="node-cpuparticleoutputvector3"></span>
#### Particle Output Vector3

`CpuParticleOutputVector3` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `FloatX3`
- **Outputs:** Implicit definition port: `FloatX3`
- **Settings and defaults:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleoutputvector4"></span>
#### Particle Output Vector4

`CpuParticleOutputVector4` — Adds a named ordinary CPU Property or Signal boundary to the container. Inputs are sampled consistently per step; outputs are bounded queued messages retaining system, node and particle identity. Input Signal belongs in Update; when many particles write one outer Property, the newest particle's value is kept.

- **Inputs:** Implicit definition port: `FloatX4`
- **Outputs:** Implicit definition port: `FloatX4`
- **Settings and defaults:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-cpuparticleposition"></span>
#### Particle Position

`CpuParticlePosition` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Position `value`: `FloatX3`

<span id="node-cpuparticlereadbyid"></span>
#### Read Particle By ID

`CpuParticleReadById` — Reads another active particle's attributes by its ID (from the step-start snapshot). Useful for following ID - 1 or targeting particle ID 1.

- **Inputs:** ID `id`: `Float`
- **Outputs:** Found `found`: `Bool`, Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`, Custom 0–∞ `custom0..∞`: `Float` (dynamic 0–∞, default 0)
- **Settings and defaults:**
  - ID `id` (`float`): `1`

<span id="node-cpuparticlereadbyidcolor"></span>
#### Read Particle By ID (Color)

`CpuParticleReadByIdColor` — Reads another active particle's attributes by its ID (from the step-start snapshot). Useful for following ID - 1 or targeting particle ID 1.

- **Inputs:** ID `id`: `Float`, Attribute `attr`: `Float`, Slot `slot`: `Float`
- **Outputs:** Value `value`: `Color`
- **Settings and defaults:**
  - ID `id` (`float`): `1`
  - Attribute `attr` (`int`): `3`
  - Slot `slot` (`int`): `0`

<span id="node-cpuparticlereadbyidscalar"></span>
#### Read Particle By ID (Scalar)

`CpuParticleReadByIdScalar` — Reads another active particle's attributes by its ID (from the step-start snapshot). Useful for following ID - 1 or targeting particle ID 1.

- **Inputs:** ID `id`: `Float`, Attribute `attr`: `Float`, Slot `slot`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - ID `id` (`float`): `1`
  - Attribute `attr` (`int`): `0`
  - Slot `slot` (`int`): `0`

<span id="node-cpuparticlereadbyidvec2"></span>
#### Read Particle By ID (Vector2)

`CpuParticleReadByIdVec2` — Reads another active particle's attributes by its ID (from the step-start snapshot). Useful for following ID - 1 or targeting particle ID 1.

- **Inputs:** ID `id`: `Float`, Attribute `attr`: `Float`, Slot `slot`: `Float`
- **Outputs:** Value `value`: `FloatX2`
- **Settings and defaults:**
  - ID `id` (`float`): `1`
  - Attribute `attr` (`int`): `4`
  - Slot `slot` (`int`): `0`

<span id="node-cpuparticlereadbyidvec3"></span>
#### Read Particle By ID (Vector3)

`CpuParticleReadByIdVec3` — Reads another active particle's attributes by its ID (from the step-start snapshot). Useful for following ID - 1 or targeting particle ID 1.

- **Inputs:** ID `id`: `Float`, Attribute `attr`: `Float`, Slot `slot`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Settings and defaults:**
  - ID `id` (`float`): `1`
  - Attribute `attr` (`int`): `1`
  - Slot `slot` (`int`): `0`

<span id="node-cpuparticleseed"></span>
#### Particle Seed

`CpuParticleSeed` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Seed `value`: `Float`

<span id="node-cpuparticlesetage"></span>
#### Set Particle Age

`CpuParticleSetAge` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Age `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Age `value` (`float`): `0`

<span id="node-cpuparticlesetcolor"></span>
#### Set Particle Color

`CpuParticleSetColor` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Color `value`: `Color`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Color `value` (`color`): `[1, 1, 1, 1]`

<span id="node-cpuparticlesetlife"></span>
#### Set Particle Life

`CpuParticleSetLife` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Life `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Life `value` (`float`): `2`

<span id="node-cpuparticlesetmaterialscalar"></span>
#### Set Material Param (Scalar)

`CpuParticleSetMaterialScalar` — Write a per-particle scalar value to a named material parameter.

- **Inputs:** Set `signal`: `Signal`, Value `value`: `Float`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Parameter name `parameterName` (`string`): `"Parameter"`
  - Value `value` (`float`): `0`

<span id="node-cpuparticlesetmaterialvector2"></span>
#### Set Material Param (Vector2)

`CpuParticleSetMaterialVector2` — Write a per-particle Vector2 value to a named material parameter.

- **Inputs:** Set `signal`: `Signal`, Value `value`: `FloatX2`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Parameter name `parameterName` (`string`): `"Parameter"`
  - Value `value` (`vector2`): `[0, 0]`

<span id="node-cpuparticlesetmaterialvector3"></span>
#### Set Material Param (Vector3)

`CpuParticleSetMaterialVector3` — Write a per-particle Vector3 value to a named material parameter.

- **Inputs:** Set `signal`: `Signal`, Value `value`: `FloatX3`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Parameter name `parameterName` (`string`): `"Parameter"`
  - Value `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticlesetmaterialvector4"></span>
#### Set Material Param (Vector4)

`CpuParticleSetMaterialVector4` — Write a per-particle Vector4 value to a named material parameter.

- **Inputs:** Set `signal`: `Signal`, Value `value`: `FloatX4`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Parameter name `parameterName` (`string`): `"Parameter"`
  - Value `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-cpuparticlesetposition"></span>
#### Set Particle Position

`CpuParticleSetPosition` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Position `value`: `FloatX3`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Position `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticlesetsize"></span>
#### Set Particle Size

`CpuParticleSetSize` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Size `value`: `FloatX2`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Size `value` (`vector2`): `[1, 1]`

<span id="node-cpuparticlesetvelocity"></span>
#### Set Particle Velocity

`CpuParticleSetVelocity` — On Signal arrival, writes the current particle attribute and continues through Then. Valid only in CPU Spawn/Update graphs.

- **Inputs:** Set `signal`: `Signal`, Velocity `value`: `FloatX3`
- **Outputs:** Then `then`: `Signal`
- **Settings and defaults:**
  - Velocity `value` (`vector3`): `[0, 1, 0]`

<span id="node-cpuparticlesize"></span>
#### Particle Size

`CpuParticleSize` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Size `value`: `FloatX2`

<span id="node-cpuparticlespawn"></span>
#### Spawn

`CpuParticleSpawn` — Edit this CPU particle stage as an ordinary graph. Spawn runs once at birth; Update runs once per simulation step. Attribute readers sample the stage input state; chain Signal setters to change attributes.

- **Inputs:** None
- **Outputs:** None

<span id="node-cpuparticlestageevent"></span>
#### CPU Stage Event

`CpuParticleStageEvent` — Edit this CPU particle stage as an ordinary graph. Spawn runs once at birth; Update runs once per simulation step. Attribute readers sample the stage input state; chain Signal setters to change attributes.

- **Inputs:** None
- **Outputs:** Then `then`: `Signal`

<span id="node-cpuparticlestepdelta"></span>
#### Particle Step Delta

`CpuParticleStepDelta` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Step delta `value`: `Float`

<span id="node-cpuparticleupdate"></span>
#### Update

`CpuParticleUpdate` — Edit this CPU particle stage as an ordinary graph. Spawn runs once at birth; Update runs once per simulation step. Attribute readers sample the stage input state; chain Signal setters to change attributes.

- **Inputs:** None
- **Outputs:** None

<span id="node-cpuparticlevelocity"></span>
#### Particle Velocity

`CpuParticleVelocity` — Reads the current particle's attribute in a CPU Spawn/Update graph. Values belong to this particle, not a system-global sequence.

- **Inputs:** None
- **Outputs:** Velocity `value`: `FloatX3`

<span id="node-cpuparticleworldfield"></span>
#### World Field

`CpuParticleWorldField` — Reads a Field from this effect's World Field graph by its name. Fields see every Libera effect in the world as it was at the start of the frame. Influence is 1 at the nearest source and 0 at Radius; Direction points to the nearest source; Force is the combined push of collected Fields. With a ribbon-shaped Field, Along is 0 to 1 along the ribbons and Tangent is their direction. With a Field that remembers, Captured is 1 when the nearest particle is captured, Time Since Captured is the seconds since then and Capture Order its place in the order (0 first). With external shapes, Distance is signed, Direction is the surface normal and Velocity the nearest shape's velocity. An effect played on its own (such as the preview) sees only itself, so turn off Exclude this effect to read its own particles. Example: add Force to Velocity to pull particles toward another effect.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Influence `influence`: `Float`, Inside `inside`: `Float`, Distance `distance`: `Float`, Direction `direction`: `FloatX3`, Force `force`: `FloatX3`, Count `count`: `Float`, Nearest Point `nearest`: `FloatX3`, Along `along`: `Float`, Tangent `tangent`: `FloatX3`, Captured `captured`: `Float`, Time Since Captured `sinceCaptured`: `Float`, Capture Order `captureOrder`: `Float`, Velocity `velocity`: `FloatX3`
- **Settings and defaults:**
  - Field `field` (`string`): `""`

<span id="node-cpuparticleworldfieldscalar"></span>
#### World Field (Scalar)

`CpuParticleWorldFieldScalar` — Reads a Field from this effect's World Field graph by its name. Fields see every Libera effect in the world as it was at the start of the frame. Influence is 1 at the nearest source and 0 at Radius; Direction points to the nearest source; Force is the combined push of collected Fields. With a ribbon-shaped Field, Along is 0 to 1 along the ribbons and Tangent is their direction. With a Field that remembers, Captured is 1 when the nearest particle is captured, Time Since Captured is the seconds since then and Capture Order its place in the order (0 first). With external shapes, Distance is signed, Direction is the surface normal and Velocity the nearest shape's velocity. An effect played on its own (such as the preview) sees only itself, so turn off Exclude this effect to read its own particles. Example: add Force to Velocity to pull particles toward another effect.

- **Inputs:** Result `kind`: `Float`, Field `field`: `Float`
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Result `kind` (`int`): `0`
  - Field `field` (`int`): `0`

<span id="node-cpuparticleworldfieldvec3"></span>
#### World Field (Vector3)

`CpuParticleWorldFieldVec3` — Reads a Field from this effect's World Field graph by its name. Fields see every Libera effect in the world as it was at the start of the frame. Influence is 1 at the nearest source and 0 at Radius; Direction points to the nearest source; Force is the combined push of collected Fields. With a ribbon-shaped Field, Along is 0 to 1 along the ribbons and Tangent is their direction. With a Field that remembers, Captured is 1 when the nearest particle is captured, Time Since Captured is the seconds since then and Capture Order its place in the order (0 first). With external shapes, Distance is signed, Direction is the surface normal and Velocity the nearest shape's velocity. An effect played on its own (such as the preview) sees only itself, so turn off Exclude this effect to read its own particles. Example: add Force to Velocity to pull particles toward another effect.

- **Inputs:** Result `kind`: `Float`, Field `field`: `Float`
- **Outputs:** Value `value`: `FloatX3`
- **Settings and defaults:**
  - Result `kind` (`int`): `0`
  - Field `field` (`int`): `0`

<span id="family-2"></span>
### GPU

<span id="node-flowmapfield"></span>
#### Flow Map Field

`FlowMapField` — Provide a flow texture as a Local Field that GPU particles read with Sample Field; see Local Field.

- **Inputs:** None
- **Outputs:** None
- **Settings and defaults:**
  - Texture `assetPath` (`string`): `""`
  - U axis (0 X, 1 Y, 2 Z) `axisU` (`int`): `0`
  - V axis (0 X, 1 Y, 2 Z) `axisV` (`int`): `2`
  - World minimum (U, V) `worldMinimum` (`vector2`): `[-1, -1]`
  - World maximum (U, V) `worldMaximum` (`vector2`): `[1, 1]`

<span id="node-fluid2d"></span>
#### Fluid 2D

`Fluid2D` — Simulate smoke, water or fire on a 2D grid. Double-click to open its Fluid Flow; see Fluid2D.

- **Inputs:** Draw Matrix `drawMatrix`: `Matrix`
- **Outputs:** None
- **Settings and defaults:**
  - Fluid workspace `gpuState` (`gpuState`): `{}`

<span id="node-fluid3d"></span>
#### Fluid 3D

`Fluid3D` — Simulate a smoke, fire or water volume on a 3D grid; see Fluid 3D.

- **Inputs:** Draw Matrix `drawMatrix`: `Matrix`
- **Outputs:** None
- **Settings and defaults:**
  - Write to World Field `fieldWrite` (`bool`): `false`
  - Field readback cell `fieldCell` (`float`): `0.5`
  - Fluid workspace `gpuState` (`gpuState`): `{}`

<span id="node-gpuparticle"></span>
#### GPU Particle

`GpuParticle` — Author GPU particle work for a supported backend; consult the engine compatibility guide.

- **Inputs:** Emitter Position (default) `emitterPosition`: `FloatX3`, Emitter Matrix `emitterMatrix`: `Matrix`, Draw Matrix `drawMatrix`: `Matrix`, Material `proceduralMaterial`: `Material`
- **Outputs:** None
- **Settings and defaults:**
  - Source name `sourceName` (`string`): `""`
  - Write to World Field `fieldWrite` (`bool`): `false`
  - Field readback cell `fieldCell` (`float`): `0.5`
  - GPU workspace `gpuState` (`gpuState`): `{}`

<span id="node-gpuparticlemodelrenderer"></span>
#### GPU Model Renderer

`GpuParticleModelRenderer` — Draws an engine model at each live GPU particle with engine instancing (no readback). Pick the model and its materials in the Inspector. Its Render Graph, evaluated on the GPU, sets position, axes, scale and color. The color reaches the material as per-instance custom data (Unreal PerInstanceCustomData 0-3, Godot INSTANCE_CUSTOM, Unity LiberaGpuModelCustomData(): a Unity shader draws GPU models through LiberaGpuModel.hlsl, or use Libera/GPU Model Unlit).

- **Inputs:** None
- **Outputs:** None
- **Settings and defaults:**
  - Model `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"[]"`

<span id="node-gpuparticlespriteanimationrenderer"></span>
#### GPU Sprite Animation Renderer

`GpuParticleSpriteAnimationRenderer` — Draws the GPU Particle's sprite flow step with the sprite animation created in the Sprite editor. Its Render Graph places each quad in each view, like the GPU Sprite Renderer; the animation frame and layers are applied within that quad.

- **Inputs:** None
- **Outputs:** None

<span id="node-gpuparticlespriterenderer"></span>
#### GPU Sprite Renderer

`GpuParticleSpriteRenderer` — Draws the GPU Particle's sprite flow step. Its Render Graph is compiled to GPU bytecode and evaluated for every live particle in each view; the default graph faces the camera.

- **Inputs:** None
- **Outputs:** None


<span id="category-tools"></span>
## Authoring and preview

<span id="family-17"></span>
### Utilities

<span id="node-comment"></span>
#### Comment

`Comment` — Annotate the graph without contributing to runtime execution.

- **Inputs:** None
- **Outputs:** None
- **Settings and defaults:**
  - Text `text` (`string`): `""`
  - Comment format `format` (`CommentFormat`): Plain text (0) — Options: Plain text / Markdown / HTML
  - Width `width` (`float`): `360`
  - Height `height` (`float`): `200`
  - Font (empty = default) `fontFamily` (`string`): `""`
  - Font size (0 = default) `fontSize` (`float`): `0`
  - Image `image` (`commentImage`): `""`

<span id="family-1"></span>
### Debug (Preview Only)

<span id="node-debugmodel"></span>
#### Debug Model [PREVIEW ONLY]

`DebugModel` — World-space Matrix observers only (unconnected Matrix = identity). Distribution export always strips debug draws, text and debug-only assets. Disabled nodes remain visible in the graph.

- **Inputs:** World Matrix `matrix`: `Matrix`, Visible (0/1) `visible`: `Float`
- **Outputs:** None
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
- **Settings and defaults:**
  - Enabled (live transfer only) `enabled` (`bool`): `true`
  - Text `text` (`string`): `"Debug"`
  - World size `size` (`float`): `1`
  - Visible (0/1) `visible` (`float`): `1`


<span id="category-other"></span>
## Other definitions

<span id="family-group-custom-topology"></span>
### Custom Topology

<span id="node-topologybirthoffset"></span>
#### Point By Birth Offset

`TopologyBirthOffset` — The index of the point born Offset places later (-1: the previous point), or -1 when there is none.

- **Inputs:** None
- **Outputs:** Point `point`: `Float`
- **Settings and defaults:**
  - Offset (-1 the previous point) `offset` (`int`): `-1`

<span id="node-topologynearestpoint"></span>
#### Nearest Point

`TopologyNearestPoint` — The index of the nearest other point within the radius, or -1 when there is none. Pick limits it to older or younger points.

- **Inputs:** None
- **Outputs:** Point `point`: `Float`, Distance `distance`: `Float`
- **Settings and defaults:**
  - Neighbour radius `radius` (`float`): `100`
  - Pick `direction` (`string`): `"any"`

<span id="node-topologypoint"></span>
#### Topology Point

`TopologyPoint` — The point the rule runs for. Index counts the live points in birth order (0 is the oldest); Count is how many are alive.

- **Inputs:** None
- **Outputs:** Index `index`: `Float`, Count `count`: `Float`, Position `position`: `FloatX3`, Color `color`: `Color`, Size `size`: `Float`, ID `id`: `Float`

<span id="family-group-field"></span>
### Field

<span id="node-worldfieldcollectexternal"></span>
#### Collect External Shapes

`WorldFieldCollectExternal` — Collects the shapes the game registers with a Libera Field Source component (spheres, capsules and boxes, with tags and velocity), each frame. In a World Field node, Distance is the signed distance to the nearest surface (negative inside), Inside is 1 inside a shape, Direction is the surface normal, Nearest Point the surface point, Velocity the shape's velocity, and Force pushes out with Push strength, fading to 0 at Reach outside the surface. Example: a hand component tagged Hand pushes plasma particles away.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Shapes"`
  - Match `queryMode` (`WorldFieldMatch`): Any tag (0) — Options: Any tag / All tags / No tag
  - Reach outside the surface `radius` (`float`): `1`
  - Push strength `strength` (`float`): `1`
  - Combine `combine` (`WorldFieldCombine`): Add (0) — Options: Add / Strongest / Weakest
  - Max shapes `maxSources` (`int`): `64`

<span id="node-worldfieldcollectfields"></span>
#### Collect Libera Fields

`WorldFieldCollectFields` — Collects the Fields other Libera effects publish whose tags match, each frame. Combine: Add sums their forces (Influence is the strongest), Strongest keeps only the strongest and Weakest only the weakest, so the result never depends on who published first. Example: every Field tagged Wind together is the world's wind.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"World"`
  - Match `queryMode` (`WorldFieldMatch`): Any tag (0) — Options: Any tag / All tags / No tag
  - Exclude this effect `excludeSelf` (`bool`): `true`
  - Combine `combine` (`WorldFieldCombine`): Add (0) — Options: Add / Strongest / Weakest
  - Max fields `maxSources` (`int`): `64`

<span id="node-worldfieldcollectparticles"></span>
#### Collect Libera Particles

`WorldFieldCollectParticles` — Collects the particles of every Libera effect in the world whose tags match, each frame. Choose tags with the Tags button; Match picks any tag, all tags or none of them. Use the Field name in a World Field node of the Effect Graph. Shape Ribbon joins consecutive particles of each system into ribbons (like a trail) for Along and Tangent. With Remember what comes in, the Field remembers each particle that came within Radius of its center (Offset): when and in which order. It forgets a particle that has been outside for Forget after seconds. World Field reads this as Captured and more, and a World Topology graph Source can use the Field by name. Example: a crystal collects particles tagged Ki within Radius 5 and glows by Count.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Nearby"`
  - Match `queryMode` (`WorldFieldMatch`): Any tag (0) — Options: Any tag / All tags / No tag
  - Radius `radius` (`float`): `1`
  - Exclude this effect `excludeSelf` (`bool`): `true`
  - Shape `shape` (`WorldFieldParticleShape`): Points (0) — Options: Points / Ribbon
  - Max particles `maxSources` (`int`): `4096`
  - Remember what comes in `memory` (`bool`): `false`
  - Center (offset) `offset` (`vector3`): `[0, 0, 0]`
  - Forget after (seconds outside) `forget` (`float`): `0.5`

<span id="node-worldfieldpublishattractor"></span>
#### Publish Field

`WorldFieldPublishAttractor` — Publishes a Field that pushes nearby things, tagged with the tags you choose; other effects read it with Collect Libera Fields. Shape is a Point or a Box (Box half size, turned with the effect). The push falls from Strength at the core to 0 at Radius outside it. Push: Pull in draws things to the center, Wind blows along Direction, Swirl turns around Direction. Time: Always keeps it, Burst lasts Duration seconds and Fade weakens to 0 over Duration, counted from the start of the effect. With Also push engine physics, rigid bodies in reach get the same push (a burst is one impulse). Linger (seconds) leaves the push in the air: while the Field blows it fills the world's shared wind grid (1 m cells), and after it passes the push fades over Linger seconds and spreads, so Collect Libera Fields and engine receivers still feel it. Offset moves the core from the effect's origin. Example: an explosion is a Point with negative Strength, Time Burst and engine physics.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Pull"`
  - Radius `radius` (`float`): `10`
  - Strength `strength` (`float`): `1`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - Shape `coreShape` (`WorldFieldShape`): Point (0) — Options: Point / Box
  - Box half size `extent` (`vector3`): `[0.5, 0.5, 0.5]`
  - Push `forceMode` (`WorldFieldPush`): Pull in (0) — Options: Pull in / Wind / Swirl
  - Direction `direction` (`vector3`): `[1, 0, 0]`
  - Time `timeShape` (`WorldFieldTime`): Always (0) — Options: Always / Burst / Fade
  - Duration (seconds) `duration` (`float`): `1`
  - Also push engine physics `physics` (`bool`): `false`
  - Linger (seconds) `linger` (`float`): `0`

<span id="node-worldfieldscenedepth"></span>
#### Scene Depth

`WorldFieldSceneDepth` — The depth of what the camera sees, for GPU particles to collide with. Read it in a GPU kernel with World Field (Inside, Distance, Direction = surface normal, Nearest Point = surface point) or with Collide. Thickness is how far behind a surface still counts as inside it. Only what is on screen collides; CPU particles cannot read it.

- **Inputs:** Implicit definition port: `Float`
- **Outputs:** Implicit definition port: `Float`
- **Settings and defaults:**
  - Field name `fieldName` (`string`): `"Scene"`
  - Thickness `thickness` (`float`): `0.5`

<span id="family-group-flow"></span>
### Flow

<span id="node-namedreroutedeclaration"></span>
#### Named Reroute Declaration

`NamedRerouteDeclaration` — Declare a named reroute value from an input wire (with optional passthrough) so Usage nodes can read it without long wires.

- **Inputs:** In `in`: `Float`
- **Outputs:** Out `out`: `Float`
- **Settings and defaults:**
  - Name `name` (`string`): `"Var"`

<span id="node-namedrerouteusage"></span>
#### Named Reroute Usage

`NamedRerouteUsage` — Read the value of the Named Reroute Declaration with the same Name in the current graph.

- **Inputs:** None
- **Outputs:** Out `out`: `Float`
- **Settings and defaults:**
  - Name `name` (`string`): `""`

<span id="node-reroute"></span>
#### Reroute

`Reroute` — Pass a wire through a compact waypoint without changing its value.

- **Inputs:** In `in`: `Float`
- **Outputs:** Out `out`: `Float`

<span id="family-group-procedural"></span>
### Procedural

<span id="node-proceduralmaterial"></span>
#### Procedural Material

`ProceduralMaterial` — Combine procedural textures, color and opacity. Connect to Model Draw together with a Procedural Model.

- **Inputs:** Texture 0 `texture0`: `ProceduralTexture`, Texture 1 `texture1`: `ProceduralTexture`, Texture 2 `texture2`: `ProceduralTexture`, Texture 3 `texture3`: `ProceduralTexture`
- **Outputs:** Output `value`: `Material`

<span id="node-proceduralmodel"></span>
#### Procedural Model

`ProceduralModel` — Choose a shape, stack modifiers and set its pivot. Double-click to edit the Flow, then connect to Model Draw.

- **Inputs:** None
- **Outputs:** Output `value`: `ProceduralModel`

<span id="node-proceduraltexture"></span>
#### Procedural Texture

`ProceduralTexture` — Build a texture with noise, gradients and masks. Double-click to edit the Flow. Identical static outputs are shared across effects.

- **Inputs:** None
- **Outputs:** Output `value`: `ProceduralTexture`

<span id="family-group-render-graph"></span>
### Render Graph

<span id="node-rendercontext"></span>
#### Render Context

`RenderContext` — The renderer's draw transform from simulation space to world effect space.

- **Inputs:** None
- **Outputs:** Draw Matrix `drawMatrix`: `Matrix`

<span id="node-renderoutput"></span>
#### Render Output

`RenderOutput` — The values this renderer draws. Its pins come from the renderer's Render Graph contract; unconnected pins use the stated default.

- **Inputs:** None
- **Outputs:** None

<span id="node-renderparticle"></span>
#### Render Particle

`RenderParticle` — Read-only attributes of the particle being drawn. Position and Velocity are in world effect space; Size includes the draw scale. Drawing never changes simulation attributes.

- **Inputs:** None
- **Outputs:** Position `position`: `FloatX3`, Local Position `localPosition`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Age `age`: `Float`, Life `life`: `Float`, Normalized Age `normalizedAge`: `Float`, ID `id`: `Float`, Seed `seed`: `Float`

<span id="node-renderparticlecustom"></span>
#### Render Particle Custom

`RenderParticleCustom` — Reads one CPU particle custom attribute slot for drawing.

- **Inputs:** None
- **Outputs:** Value `value`: `Float`
- **Settings and defaults:**
  - Slot `slot` (`int`): `0`

<span id="node-renderview"></span>
#### Render View

`RenderView` — The camera of the view being drawn, as a world Matrix in effect space (columns: Right, Up, Forward, Position). Evaluated once per view; use Matrix Axes to get its axes and position.

- **Inputs:** None
- **Outputs:** View Matrix `matrix`: `Matrix`

<span id="family-group-topology"></span>
### Topology

<span id="node-topologychain"></span>
#### Chain

`TopologyChain` — Joins the live particles in the order they were born, like a string of beads. Break longer than splits the line where neighbours are farther apart (0 never splits). Use with a CPU particle system or a Field that remembers as the Source (a Field joins in capture order).

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Break longer than `maxSegment` (`float`): `0`
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`
  - Smoothing `smoothing` (`int`): `1`

<span id="node-topologycustom"></span>
#### Custom Topology

`TopologyCustom` — Connects points with your own rule. Edit Graph opens a graph that runs once for every point and outputs Link To (the index of the point to connect to, -1 for none), Width and Color.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Wrap Link To around `wrap` (`bool`): `false`

<span id="node-topologyfilter"></span>
#### Filter

`TopologyFilter` — Removes segments longer than a length from the topology above it.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Drop segments longer than `maxLength` (`float`): `100`

<span id="node-topologymerge"></span>
#### Merge

`TopologyMerge` — Draws two topologies as one: connect each into A and B.

- **Inputs:** A `a`: `Topology`, B `b`: `Topology`
- **Outputs:** Implicit definition port: `Topology`

<span id="node-topologyoutput"></span>
#### Topology Output

`TopologyOutput` — Names a topology. In the Effect Graph, a Ribbon Draw draws it when you pick this name (Add Node ▸ Topology ▸ ◆ name). Example: Source "Sword" → Topology Output "Trail".

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `TopologyOutput`
- **Settings and defaults:**
  - Topology name `name` (`string`): `"Trail"`

<span id="node-topologypropagation"></span>
#### Neighbor Propagation

`TopologyPropagation` — Spreads particle colours to their neighbours over a few passes, then draws the neighbour links in the spread colours.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Neighbour radius `radius` (`float`): `100`
  - Neighbours per particle (1-64) `maxNeighbors` (`int`): `4`
  - Combine neighbours by `aggregate` (`TopologyAggregate`): Average (0) — Options: Average / Maximum / Minimum / Sum
  - Passes (1-4) `passes` (`int`): `1`
  - Blend (0-1) `blendWeight` (`float`): `0.5`
  - Include the particle itself `includeSelf` (`bool`): `true`
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`
  - Smoothing `smoothing` (`int`): `1`

<span id="node-topologyradial"></span>
#### Radial

`TopologyRadial` — Draws a line from a center to each point. With a Field as the Source the center is the Field's center and Center offsets it; otherwise Center is a position in effect space. Example: connection lines from a force field to everything it captured.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Width at the center `tailWidth` (`float`): `1`
  - Opacity at the center `tailAlpha` (`float`): `1`
  - Smoothing `smoothing` (`int`): `1`

<span id="node-topologysequential"></span>
#### Sequential

`TopologySequential` — Joins every live particle in the order it was born, coloured red (oldest) to blue (newest). Use it to check the spawn order.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`
  - Smoothing `smoothing` (`int`): `1`

<span id="node-topologyshortestpath"></span>
#### Shortest Path

`TopologyShortestPath` — From the oldest particle, follows neighbour links to every particle it can reach and draws the shortest routes, like branching lightning. Reach limits how far it goes; Fade with distance dims the far ends.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Neighbour radius `radius` (`float`): `100`
  - Neighbours per particle (1-64) `maxNeighbors` (`int`): `4`
  - Reach (0 unlimited) `maxDistance` (`float`): `0`
  - Distance by `metric` (`TopologyMetric`): Length (0) — Options: Length / Steps
  - Fade with distance `falloff` (`TopologyFalloff`): None (0) — Options: None / Linear / Smooth
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`
  - Smoothing `smoothing` (`int`): `1`

<span id="node-topologysource"></span>
#### Source

`TopologySource` — Points from the Effect Graph: enter the Source name of a Ribbon Point List, Ribbon Point History or CPU particle system there, or the name of a Field that remembers (what it captured). Connect it to a Topology Output; particles and Fields need a Trail, Chain or Radial in between.

- **Inputs:** Implicit definition port: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Source name `source` (`string`): `""`

<span id="node-topologyspatial"></span>
#### Spatial

`TopologySpatial` — Connects particles that are close: each particle links to its nearest neighbours within the radius. Good for webs, nets and lightning between sparks.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Neighbour radius `radius` (`float`): `100`
  - Neighbours per particle (1-64) `maxNeighbors` (`int`): `4`
  - Width at the tail `tailWidth` (`float`): `1`
  - Opacity at the tail `tailAlpha` (`float`): `1`
  - Smoothing `smoothing` (`int`): `1`

<span id="node-topologytrail"></span>
#### Trail

`TopologyTrail` — Each particle leaves a trail of its recent positions; it gets thinner and fainter toward the tail (Width / Opacity at the tail, 1 keeps it constant). When a particle dies its trail shrinks until it is gone. Point spacing adds a point only after the particle moved that far; Smoothing curves the trail. Use with a CPU particle system as the Source.

- **Inputs:** Points `points`: `Topology`
- **Outputs:** Implicit definition port: `Topology`
- **Settings and defaults:**
  - Points per trail `points` (`int`): `32`
  - Length (seconds) `maxAge` (`float`): `0.5`
  - Width at the tail `tailWidth` (`float`): `0`
  - Opacity at the tail `tailAlpha` (`float`): `0`
  - Point spacing `minDistance` (`float`): `0`
  - Smoothing `smoothing` (`int`): `1`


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

- **Inputs:** Previous Position (Vector3), Velocity (Vector3), Delta Time (Float seconds).
- **Outputs:** Next Position (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Position units are caller-defined; velocity is position-units/second; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Time Scale:** Multiplies the supplied delta time. This does not create or retain simulation state.

### Euler Velocity Step

Pure update-step kernel: velocityNext = velocityPrevious + acceleration * deltaTime. The caller must pass and retain particle state.

- **Inputs:** Previous Velocity (Vector3), Acceleration (Vector3), Delta Time (Float seconds).
- **Outputs:** Next Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity is position-units/second; acceleration is position-units/second²; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Time Scale:** Multiplies the supplied delta time. This does not create or retain simulation state.

### Initial Velocity from Direction and Speed

Normalizes a caller-supplied direction and scales it by speed. No random direction or hidden spawn state is introduced.

- **Inputs:** Direction (Vector3) and Speed (Float).
- **Outputs:** Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Direction is dimensionless; speed and output velocity use caller-defined position-units/second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.
- **Speed Scale:** Multiplies the supplied speed.

### Effect-Time F-Curve

Exposes a scalar F-Curve sampled by the runtime's effect-time clock. Curve key times are seconds; they are not normalized particle age.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Curve Value (Float).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode; Unity / Unreal rendering integration is not certified by this module.
- **Effect-Time Curve:** Authored in seconds and sampled against effect time, not particle normalized age.

### F-Curve Vec2

Animate each vector component independently over effect time.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Animated value (Vector2).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode; Unity / Unreal rendering integration is not certified by this module.

### F-Curve Vec3

Animate each vector component independently over effect time.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Animated value (Vector3).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode; Unity / Unreal rendering integration is not certified by this module.

### F-Curve Vec4

Animate each vector component independently over effect time.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Animated value (Vector4).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode; Unity / Unreal rendering integration is not certified by this module.

### F-Curve Color

Animate red, green, blue and alpha independently over effect time.

- **Inputs:** No graph input. Samples the public F-Curve using runtime effect time.
- **Outputs:** Animated RGBA value (Color).
- **Phase:** Effect-time evaluation
- **Units:** F-Curve key time and runtime effect time are seconds; output units are caller-defined.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Portable C++ Core and converter curve bytecode; Unity / Unreal rendering integration is not certified by this module.

### Billboard

Builds a world-facing transform. Connect an explicit world point, or the Translation of Current Camera via Matrix Axes, to Target. Axis Locked preserves World Up.

- **Inputs:** Position, Target, World Up, Local Forward, Local Up, Scale, Pivot, and Tolerance. Target is explicit (use camera position for a camera-facing effect); no engine camera singleton is read.
- **Outputs:** World Matrix (Matrix) and Valid (Float: 1 for a valid orientation, 0 for a degenerate frame; invalid matrix is zero).
- **Phase:** Caller-invoked orientation / render-transform preparation
- **Units:** Position and Target are world positions in the caller's coordinate units; Pivot is mesh-local. World Up and local axes are dimensionless directions; Scale is dimensionless. Tolerance is the caller-selected degeneracy threshold. World Matrix maps mesh-local coordinates into world space.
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
- **Degeneracy Tolerance:** Positive minimum distance/axis threshold, clamped to at least 1e-12. Invalid orientation returns a zero matrix.

### Sphere Glow Texture

A simple radial sphere glow built with a Procedural Texture node.

- **Inputs:** None
- **Outputs:** Procedural Texture (Radial sphere glow)
- **Phase:** Effect-time evaluation
- **Units:** Normalized UV (0–1)
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Normalize Age

Divides particle Age by Life and clamps to [0, 1]. Connect to a Float F-Curve Time pin for lifetime animation.

- **Inputs:** Age (Float) and Life (Float).
- **Outputs:** Normalized Age (Float in [0, 1]).
- **Phase:** Update step (caller invoked)
- **Units:** Dimensionless [0, 1].
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Drag

Applies linear velocity damping: Velocity * max(0, 1 - Drag * Delta). Useful for slowing or stopping particles naturally.

- **Inputs:** Velocity (Vector3), Drag (Float), Delta (Float).
- **Outputs:** Next Velocity (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Velocity is position-units/second; acceleration is position-units/second²; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Gravity Force

Adds gravitational acceleration to Velocity: Velocity + Gravity * Delta.

- **Inputs:** Velocity (Vector3), Gravity (Vector3), Delta (Float).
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

- **Inputs:** Position (Vector3), Center (Vector3), Speed (Float).
- **Outputs:** Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Direction is dimensionless; speed and output velocity use caller-defined position-units/second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Transform Spawn

Transforms local spawn Position and Velocity into world space using Emitter Input (with Apply Scale 0..1).

- **Inputs:** Local Position (Vector3), Local Velocity (Vector3), Apply Scale (Float 0..1).
- **Outputs:** Position (Vector3), Velocity (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Direction is dimensionless; speed and output velocity use caller-defined position-units/second.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Follow Emitter

Moves world-space particles along with the emitter's per-frame Delta Matrix (Follow Weight 0..1).

- **Inputs:** Position (Vector3), Follow Weight (Float 0..1).
- **Outputs:** Next Position (Vector3).
- **Phase:** Update step (caller invoked)
- **Units:** Position units are caller-defined; velocity is position-units/second; delta time is seconds.
- **State:** Stateless math only. Caller owns previous values, invocation cadence, and integration order.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Sphere Location

Generates a local-space sphere volume or shell position (Inner Radius Ratio 0..1) and outward Normal.

- **Inputs:** Radius (Float), Inner Radius Ratio (Float 0..1).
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

- **Inputs:** Major Radius (Float), Minor Radius (Float), Inner Ratio (Float 0..1).
- **Outputs:** Position (Vector3), Normal (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Cone Location

Generates a local-space cone volume or shell position and outward Direction.

- **Inputs:** Angle deg (Float), Length (Float), Inner Ratio (Float 0..1).
- **Outputs:** Position (Vector3), Direction (Vector3).
- **Phase:** Initialization / caller-selected phase
- **Units:** Position and radius/size parameters use caller-defined position units; Normal and Direction are dimensionless unit vectors.
- **State:** Stateless. No hidden particle state, scheduler, or random seed.
- **Backend:** Generic graph bytecode / portable C++ Core. Host rendering is separate.

### Mesh Shell

Offsets a mesh surface position along its normal between Thickness Min and Thickness Max.

- **Inputs:** Surface Position (Vector3), Surface Normal (Vector3), Thickness Min (Float), Thickness Max (Float).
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
