---
title: Quaternion and seeded random nodes
---

# Quaternion and seeded random nodes

Use Quaternion nodes to rotate a direction or interpolate orientation. Use seeded Random nodes to vary particle positions and directions while keeping results repeatable.

These are portable CPU parameter nodes. They are separate from GPU shader nodes and engine-specific quaternion types. **Quaternion** and **Quaternion To Matrix** also work in GPU Render Graphs (they become ordinary vector math there); GPU particle programs do not carry quaternions.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Quaternion representation and rotation convention

Quaternions use **Vector4 in XYZW order**, Hamilton multiplication, with identity
`(0,0,0,1)`. Connecting a general
Vector4 does not guarantee a valid rotation. Use **Quaternion Compose XYZW**
or **Quaternion From Euler**, not a vector3-to-vector4 cast. The existing
**Break Vector4** has real named X/Y/Z/W outputs and reads these components
without changing representation. There is no implicit vector rotation:
use **Quaternion Rotate Vector**.

All authored angles here use **degrees, not radians**. Euler input/output is
`(RollX, PitchY, YawZ)`, the same convention as the **Transform** node's
Rotation and **Decompose Transform** (column vectors):

`R = Rz(Yaw) * Ry(-Pitch) * Rx(-Roll)`.

Thus Euler `(90,0,0)` maps `(0,1,0)` to `(0,0,-1)`; Euler `(0,90,0)` maps
`(1,0,0)` to `(0,0,1)`; Euler `(0,0,90)` maps `(1,0,0)` to `(0,1,0)`.
Axis Angle instead uses the usual **right-handed positive** axis rotation.
To reproduce positive Euler Roll/Pitch with Axis Angle, negate the angle
about +X/+Y. Positive Euler Yaw uses the same sign about +Z.

| Node | Inputs and defaults | Output / behavior |
|---|---|---|
| Quaternion Identity | None | `(0,0,0,1)` |
| Quaternion Compose XYZW | X/Y/Z = 0, W = 1; four Float inputs | Raw XYZW, no normalization |
| Quaternion Normalize | Quaternion = identity | Unit XYZW; scaled normalization also handles very large/small finite inputs |
| Quaternion Conjugate | Quaternion = identity | `(-X,-Y,-Z,W)`; no normalization |
| Quaternion Inverse | Quaternion = identity | `conjugate(q)/dot(q,q)`; supports non-unit quaternions |
| Quaternion Multiply | A/B = identity | Raw Hamilton `A*B`; apply **B first, A second**; no normalization |
| Quaternion From Euler | Roll/Pitch/Yaw = `(0,0,0)` degrees | XYZW with the matrix convention above |
| Quaternion To Euler | Quaternion = identity | Canonical Roll/Pitch/Yaw degrees, as Decompose Transform gives them; equivalent angles need not match the original numbers |
| Quaternion Axis Angle | Axis = `(0,0,1)`, Angle = 0 degrees | Normalizes axis; returns unit XYZW |
| Quaternion Slerp | From/To = identity, T = 0.5 | Normalizes endpoints; clamps T to `[0,1]`; shortest arc, including `q`/`-q`; normalized linear blend when dot >= 0.9995 |
| Quaternion Rotate Vector | Quaternion = identity, Vector = `(1,0,0)` | Normalizes quaternion; rotates Vector3 with no translation or scaling |
| Quaternion | Value = `(0,0,0,1)` | A fixed rotation you type as XYZW; normalized when the effect compiles. A zero value is a compile error |
| Quaternion To Matrix | Quaternion = identity | The 3x3 rotation matrix (normalized first; a zero quaternion gives the identity). Add **To Matrix 3x4** for a translation, or feed **Orient Axes**, **Matrix Multiply** and **Transform Direction** |

To rotate a vector by a **matrix** instead of a quaternion, use **Transform Direction**
(Matrices group): it applies the matrix's rotation and scale and ignores its translation
(w = 0). The scale applies too, so use a pure rotation matrix when you want rotation only.

Normalize, Inverse, To Euler, Slerp and Rotate Vector reject a zero quaternion
with an error; Axis Angle rejects a zero axis **even at angle zero**.
Compose, Conjugate and Multiply are raw algebra and can produce zero: that
does not make zero a valid rotation. Conjugate is inverse only for unit length.
At Euler gimbal lock, To Euler uses Roll = 0 and derives the equivalent Yaw,
as Decompose Transform does. Decompose Transform also has a **Rotation (Quaternion XYZW)** output: Quaternion From Euler
of its Rotation (identity when the matrix is not TRS), on CPU, in GPU kernels and in GPU Render Graphs. Quaternion sign is not canonical;
`q` and `-q` express the same rotation. Exactly 180-degree choices have
equally short arcs; endpoint representation can choose either direction.

All node inputs must be finite. Non-finite results
or an oversized inverse fail with an error rather than returning identity.
Floating-point underflow can produce zero. Large raw Multiply inputs may
overflow; normalize beforehand when the values represent rotations.

## Stateless seeded sampling

![Quaternion rotation/SLERP and seeded deterministic Random Unit Sphere vs In Sphere](images/diagrams/quaternion-random-visual.png)

Every Random node exposes **Seed** and **Sample Index**, both defaulting to 0.
They accept **whole numbers (`0` to `4294967295`) on Float pins**. Fractional, negative or out-of-range
identifiers report an error rather than truncating or wrapping.
Use **Int32 to Float** explicitly when starting with an Int32 value.

<a id="unconnected-seed"></a>
**Left unconnected**, the two pins fill themselves in, so a Random node works without wiring:

* **Seed**: in a CPU Particle's **Spawn** and **Update** stages and in a CPU renderer's **Render Graph**, an unconnected Seed is the **particle's Seed**, so every particle gets its own value. The node shows **Particle Seed** in place of the number. Elsewhere (the Effect Graph, Emission, Spawnable Groups, Custom Topology, Point Attributes) the typed Seed is used; in the Effect Graph, Emission and Spawnable Groups it is mixed with the effect instance's seed, so each placed or spawned copy gets its own values (the same instance seed repeats them, and the effect's **Fixed Seed** makes all copies alike).
* **Sample Index**: when Seed is unconnected, a Sample Index left at **0** becomes a number made from the node's own id, so two Random nodes in one graph give unrelated values. The id is saved with the effect, so the value stays the same after saving, loading and on every engine. A typed number other than 0 is used as it is.

A Random node whose **Seed is connected** is used exactly as wired: nothing is filled in. To give two nodes the same value per particle (for example a size picked in Spawn and read again in Update), type the **same non-zero Sample Index** on both. To give every particle one value, connect a constant to Seed.

GPU particles work the same way: their shapes and Render Particle **Seed** come from each particle's own Seed. GPU programs have no Random nodes to wire.

<a id="node-seed"></a>
**Node Seed** (whole number 0 to 65535, default 0, also an input pin) picks the node's own sequence. Two Random nodes that differ only in Node Seed give different values, and the same Node Seed gives the same values again. It does not replace Seed: an unconnected Seed is still the particle's Seed, so the particle's and the instance's seeds still apply (see [GPU random numbers](gpu-particles.md#random)). On the GPU, the same draw is `random(seed, sampleIndex, nodeSeed * 65536u)`. Use the effect's **Fixed Seed** when every instance should look the same.

| Node | Other inputs/defaults | Output |
|---|---|---|
| Random Float | Min = 0, Max = 1 | Float range sample |
| Random Integer (Float) | Min = 0, Max = 10 | Integer-valued Float; **both bounds inclusive**; 32-bit integer endpoints only |
| Random Vector3 | Min XYZ = `(0,0,0)`, Max XYZ = `(1,1,1)` | Box sample; three distinct component streams |
| Random Unit Sphere | None | Unit direction; equal-area Z/azimuth construction |
| Random In Sphere | None | Unit-ball position; cube-root radius for volume-weighted sampling |

Reversed bounds are swapped (per component for Vector3), and equal bounds give that value. Random Integer accepts only whole-number bounds; convert its output with **Float to Int32 (Truncate toward zero)** when an Int32 pin needs it. Random values are for visual effects, not security.

### Reproducibility and limits

The result depends only on **Seed** and **Sample Index**: there is no hidden random state, so the same inputs always give the same value, whatever the frame or evaluation order. A particle keeps its Seed for its whole life, so an unconnected Random node in Update gives that particle the same value every step; time passing alone does not give a new value. Do not connect a fractional Time directly as Sample Index.

Two Random nodes with the same Seed and Sample Index give the same value. Leave Sample Index at 0 (or type different numbers) for unrelated properties. Results can differ in the last bits between platforms.

## Small authoring tasks

- Turn `(1,0,0)` around Z by 90 degrees using Axis Angle and Rotate Vector.
  Expect approximately `(0,1,0)`, not an engine transform or a four-channel cast.
- Interpolate two authored Euler orientations through From Euler → Slerp →
  To Euler when the result feeds an Euler input, such as the **Transform**
  node's Rotation. Keep XYZW directly when
  rotating a direction; do not reconstruct low-level quaternion arithmetic.
- In a CPU Particle's Spawn stage, place Random In Sphere, leave Seed and
  Sample Index unconnected and connect its output to the particle's Position:
  every particle starts at its own point, the same each time the effect plays.
  A Random node only computes a value; it does not create particles by itself.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
