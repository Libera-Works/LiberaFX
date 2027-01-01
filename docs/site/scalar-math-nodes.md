---
title: Scalar math nodes
---

# Scalar math nodes

Use these Scalar nodes to turn time, distance or another value into an effect parameter. For a repeating 0–1 phase, connect time to **Fraction**. To map a range into a blend amount, use **Inverse Lerp → Saturate → Lerp**.

All of the nodes below work in Effect Graphs, Spawn and Update graphs (CPU and GPU), and [Render Graphs](render-graph.md) (CPU and GPU).

## Node list & response curves

| Node | Visual shape & designer tip | Result |
|---|---|---|
| Modulo | Sawtooth that keeps the input's sign (`-1.25` → `-0.25`) | Floating-point remainder `fmod(Value, Divisor)`, with the dividend's sign. A zero divisor fails. |
| Fraction | Repeating `0..1` sawtooth even for negative inputs (`-1.25` → `0.75`) | `Value - floor(Value)`. |
| Ceil | Staircase stepping up toward `+∞` (`-1.25` → `-1`) | Integer toward positive infinity. |
| Truncate | Staircase stepping toward `0` (`-1.25` → `-1`, `1.25` → `1`) | Integer toward zero. |
| Exponential / Power of Two (Exp / Exp2) | Slow start followed by rapid acceleration | `e^Value` / `2^Value`. |
| Smoothstep | Smooth S-curve with zero slope at both ends | With `t = clamp((Value - Low) / (High - Low), 0, 1)`, produces `t*t*(3-2*t)`; With Low above High, the curve falls from 1 to 0. Low and High must differ. |
| Inverse Lerp | Straight line passing through `0` at Start and `1` at End (unclamped) | `(Value - Start) / (End - Start)`. Equal endpoints fail; reversed endpoints are allowed. |
| Remap | Straight line through **To: lower** at **From: lower** and **To: upper** at **From: upper** (unclamped) | `To lower + (Value - From lower) / (From upper - From lower) * (To upper - To lower)`. Takes a vector too. |
| Saturate | Diagonal `y = x` clamped flat at `0` and `1` | Value clamped to `[0, 1]`. |
| Step | Instant hard switch from `0` to `1` at `Edge` | `0` below Edge, otherwise `1`, including at Edge. |
| Ease | 32 animation curves over `[0, 1]` | Applies one of 31 easing curves (Linear, plus In/Out/InOut for Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic and Bounce), or a curve with [speeds of your own](#ease-speeds), to **Time (0..1)** clamped to `[0, 1]`. |

![Scalar math node response curves: Modulo, Fraction, Ceil, Truncate, Exp, Exp2, Smoothstep, Inverse Lerp, Saturate, and Step](images/math/scalar-math-curves.png)

## Easing curves (`Ease`)

Choose one of the curves in **Type** to shape how an animation starts, accelerates, and settles. The card shows the curve.

![31 easing curves of the Ease node grouped by family](images/math/easing-curves.png)

- **In** (blue): starts slowly and accelerates into the end — good for impacts or objects launching away.
- **Out** (orange): starts fast and settles gently — most natural for UI, fades, and particles coming to rest.
- **InOut** (green): smooth at both ends — good for looping or camera/position transitions.
- **Back** and **Elastic** overshoot outside `[0, 1]` (pulling back before `0` or springing past `1`); **Bounce** rebounds at the end.

### Join two movements without a jerk {#ease-speeds}

The type **Speeds** asks for two more numbers: **Speed at the Start** and **Speed at the End**. 0 is at rest, 1 is as fast as Linear. Both can come in by a wire and may change while the effect plays.

![Left: three curves of the type Speeds. Right: two movements that go on smoothly at the join, and the same two that stop there](images/math/ease-speeds.png)

A particle that goes 1 m in half a second and then another metre in 1.5 seconds passes the join smoothly when both sides have the same speed there. Choose that speed in metres a second, then give each Ease

**speed × seconds of this movement ÷ metres of this movement**.

For 1 m/s that is 1 × 0.5 ÷ 1 = 0.5 at the end of the first, and 1 × 1.5 ÷ 1 = 1.5 at the start of the second. When the length of a movement changes while the effect plays, wire the same calculation: the join stays smooth.

- With 0 and 0 it is the same curve as **Smoothstep**.
- A speed above 3 can take the curve past 0 or 1, and a speed below 0 goes backwards first.
- The **Easing** of Arrive has this type too, without the two numbers: it starts and ends at rest.

## Wave {#wave}

**Wave** gives a value that swings over time: a blinking light, a pulse of the size, a sway. It is a [Graph Group](groups.md) that comes with LIBERA FX. Find it in the node search; it works in every graph, including [Particles on the GPU](gpu-particles.md#gpu-graph-groups). **Shape** picks the form:

| Shape | One wave, from −1 to 1 |
|---|---|
| Sine | Starts at 0 and rises, smooth all the way |
| Triangle | Starts at 0 and rises, in straight lines |
| Square | 1 in the first half, −1 in the second |
| Saw | Rises from −1 to 1, then jumps back |

The result is the shape × **Amplitude** + **Offset**. For a value between 0 and 1, set both to 0.5.

- **Frequency** is the number of waves per second. A negative one runs the wave backwards.
- **Phase** moves the start, in turns: 0.25 starts a quarter into the wave, and 1 is a whole wave. Wire a random number from 0 to 1 to give every particle its own start.
- **Time** is the time of the effect while nothing is wired to it, so all particles swing together. Wire the **Age** of **Particle Stage Input** for a wave over each particle's life, or a distance for a wave along it.

Only the chosen shape is in the finished effect, so the others cost nothing. To make a shape of your own, copy the group to your project library and change the copy.

**When the frequency changes while the effect plays, the wave jumps**, because the new frequency counts for the whole time so far. For a smooth change, add up *frequency × delta time* yourself, wire that to **Time** and leave **Frequency** at 1.

After a long time, a Scalar holds the time less exactly: in steps of about 1/4,000 second after one hour and 1/128 second after a day. A wave of a few turns per second still looks smooth after an hour. For an effect that plays for days, use the particle's age.

## Precision of Sin, Cos, Tan, ATan2, Pow, Exponential and Log {#precision}

These seven nodes have two formulas, **Fast** and **Exact**. A project starts with Fast. Choose under **Settings ▸ Project ▸ Projects and Folders**, *Precision of Sin, Pow and the like*; the choice is in the Project settings file, so everyone in the project has it, and a change reaches finished effects at their next conversion.

A node can say otherwise: open its **Advanced** settings and set **Precision**. Its card says which formula it uses, with a dot (●) when the node itself decides.

| Node | How far Fast is off | Speed of Fast on the CPU |
|---|---|---|
| Sin, Cos | about 1e-6 (Sin), 3e-7 (Cos) | 2.5 to 3 times |
| Tan | about 3e-6 (relative) | about 2 times |
| Exponential, Log | about 2e-7 (relative) | 1.6 to 2.3 times |
| ATan2 | about 5e-7 | about 2.4 times |
| Pow | about 2e-6 (relative) for results from 0.0001 to 10,000, at most 2e-5 | about 2.2 times |

- An effect file does not hold the project's choice: when you copy only the `.lfxproj` to another project, it follows the choice there. A node with a **Precision** of its own keeps it.
- Nobody sees a difference of 1e-6 in motion, wobble or a shape. Set a node to Exact when its value adds up over many frames, or when your game compares it with a number of its own.
- Both formulas give the same bits on every CPU (x64 and ARM64) and in every graph.
- Fast angles go up to 65,536 radians. Beyond that they are less accurate, but still the same everywhere.
- With **Fast**, the CPU and the GPU calculate the same number to the last digit. With **Exact**, their last digits can differ, most for Pow. Sin and Cos of angles beyond about 65,536 radians (some 10,000 turns) are less accurate on the GPU, and wrong for extremely large angles.
- On the GPU, ATan2 is always Fast.
- **ATan2** takes Y first, then X.
- **Sqrt** needs no such choice: it is exact and fast.

A node inside a [Graph Group](groups.md) follows the project too. The command line converter reads the choice with [`--project`](batch-conversion.md); without it, it uses Fast.

## Range remapping & error rules {#remap}

**Remap** moves a value from one range to another. For example, with From 0 to 2 and To 10 to 20, an age of 1 second gives 15.

- The four ends are numbers on the card, or wires.
- **Value** takes a number or a vector. A vector is moved number by number, with the same ranges.
- A value outside the first range goes outside the second. Add a **Clamp** to stop it.
- An end may be the larger one: To 1 to 0 turns the value around.
- A first range without width gives **To: lower**.

A calculation without a result does not end the effect. It gives 0, on the CPU and the GPU: a division by 0, also in Modulo and Inverse Lerp, equal edges in Smoothstep, the square root of a number below 0, and a result that is too large. A [message names the card](troubleshooting.md#value-replaced).

## Color ramp {#color-ramp}

**Color Ramp** gives the color at **Position** in a row of colors. Use it for fire that goes from white over orange to dark red, or for a color that follows a speed or a distance.

| Setting | What it does |
| --- | --- |
| **First Color**, **Last Color** | The colors at 0 and at 1. Both can come over a wire. |
| **Keys** | The strip shows all colors. Click it to add a key between the two ends, and drag a key to move it. |
| **Between keys** | **Linear** changes evenly, **Smooth** slowly near each key, **Step** keeps a color until the next key. |

- Up to 14 keys go between the two ends. First Color and Last Color always stay at 0 and 1.
- Before 0 and after 1 the color of that end holds.
- Two keys at one position make a hard edge.
- Each key costs a few steps of calculation for each particle. For many keys on very many particles, a Texture with a gradient can be cheaper.
- The module [Color over Life](cpu-particles.md#standard-modules) has the same strip for the life of a particle.

## Even directions {#even-directions}

**Even Directions** gives direction **Number** of **Count**, with a length of 1. All of them together are spread evenly. Use it for a round burst without gaps: multiply the direction by a speed and wire it into **Velocity**.

| Shape | Directions |
| --- | --- |
| **Sphere** | All around. |
| **Half Sphere (up)** | The upper half, for a burst on the ground. |
| **Circle (level)** | A ring in the level plane. |

- **Number** counts from 0. In a [burst for an event](point-sets.md#burst-per-event) it is **Number in its burst**; in a single burst it is **Spawn Index**. **Count** is the number of particles in the burst.
- A Number above Count begins at the top again, turned a little. A Count below 1 counts as 1.
- Two neighbours on a sphere are at least 52° apart with 12 directions, 15° with 140, and 5.5° with 1000. That is about 80 % of the best possible distance.
- Up is +Y of the effect. That is +Y in Unity and Godot, and +Z in Unreal ([axes](engine-integration.md)). It does not turn with the owner by itself.
- To turn it with the owner, use **Transform Direction** with **Owner Matrix**. To point the half sphere away from a surface, give **Transform Between Points** the normal of **Read Point Attributes** as **End**, and use its matrix in **Transform Direction**.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
