---
title: Scalar math nodes
---

# Scalar math nodes

Use these Float nodes to turn time, distance or another value into an effect parameter. For a repeating 0–1 phase, connect time to **Fraction**. To map a range into a blend amount, use **Inverse Lerp → Saturate → Lerp**.

All of the nodes below work in CPU graphs, CPU [Render Graphs](render-graph.md), and GPU [Render Graphs](render-graph.md). When you edit a GPU particle kernel directly, add the GPU kernel operations (`mod`, `frac`, `ceil`, `exp`, `smoothstep`, `remap`, `saturate`, `ease`) from the kernel's node search.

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
| Saturate | Diagonal `y = x` clamped flat at `0` and `1` | Value clamped to `[0, 1]`. |
| Step | Instant hard switch from `0` to `1` at `Edge` | `0` below Edge, otherwise `1`, including at Edge. |
| Ease | 31 animation curves over `[0, 1]` | Applies one of 31 easing curves (Linear, plus In/Out/InOut for Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic and Bounce) to **Time (0..1)** clamped to `[0, 1]`. |

![Scalar math node response curves: Modulo, Fraction, Ceil, Truncate, Exp, Exp2, Smoothstep, Inverse Lerp, Saturate, and Step](images/math/scalar-math-curves.png)

## Easing curves (`Ease`)

Choose one of the 31 curves in **Type** to shape how an animation starts, accelerates, and settles:

![31 easing curves of the Ease node grouped by family](images/math/easing-curves.png)

- **In** (blue): starts slowly and accelerates into the end — good for impacts or objects launching away.
- **Out** (orange): starts fast and settles gently — most natural for UI, fades, and particles coming to rest.
- **InOut** (green): smooth at both ends — good for looping or camera/position transitions.
- **Back** and **Elastic** overshoot outside `[0, 1]` (pulling back before `0` or springing past `1`); **Bounce** rebounds at the end.

## Wave {#wave}

**Wave** gives a value that swings over time: a blinking light, a pulse of the size, a sway. It is a [Graph Group](groups.md) that comes with LIBERA FX. Find it in the node search; it works in every graph, also in the [kernels of a GPU particle](gpu-particles.md#gpu-graph-groups). **Shape** picks the form:

| Shape | One wave, from −1 to 1 |
|---|---|
| Sine | Starts at 0 and rises, smooth all the way |
| Triangle | Starts at 0 and rises, in straight lines |
| Square | 1 in the first half, −1 in the second |
| Saw | Rises from −1 to 1, then jumps back |

The result is the shape × **Amplitude** + **Offset**. For a value between 0 and 1, set both to 0.5.

- **Frequency** is the number of waves per second. A negative one runs the wave backwards.
- **Phase** moves the start, in turns: 0.25 starts a quarter into the wave, and 1 is a whole wave. Wire a random number from 0 to 1 to give every particle its own start.
- **Time** is the time of the effect while nothing is wired to it, so all particles swing together. Wire **Particle Age** for a wave over each particle's life, or a distance for a wave along it.

Only the chosen shape is in the finished effect, so the others cost nothing. To make a shape of your own, copy the group to your project library and change the copy.

**When the frequency changes while the effect plays, the wave jumps**, because the new frequency counts for the whole time so far. For a smooth change, add up *frequency × delta time* yourself, wire that to **Time** and leave **Frequency** at 1.

After a long time, a Float holds the time less exactly: in steps of about 1/4,000 second after one hour and 1/128 second after a day. A wave of a few turns per second still looks smooth after an hour. For an effect that plays for days, use the particle's age.

## Fast math nodes (FSin, FCos, FTan, FExp, FLog, FAtan2, FPow)

The **F** in these names means **Fast**: less accurate, still deterministic, and faster than the node without the F. Each one computes the same thing as Sin, Cos, Tan, Exponential, Log, ATan2 or Pow.

| Node | Error | Speed on the CPU |
|---|---|---|
| FSin, FCos | about 1e-6 (FSin), 3e-7 (FCos), absolute | about 7x faster than Sin, Cos |
| FTan | about 3e-6 (relative) | about 4x faster than Tan |
| FExp, FLog | 2–3 ulp | 1.6–2.3x faster |
| FAtan2 | about 5e-7 | about 1.4x faster |
| FPow | about 6e-6, more for large exponents | about 2.3x faster |

- Use them for motion, wobble and noise-like shapes where 1e-6 makes no visible difference.
- Use the accurate nodes for values that accumulate over many frames.
- The F nodes give the same bits on every CPU (x64 and ARM64) and in every graph kind that offers Sin.
- Angles beyond 65,536 radians are still deterministic, but less accurate.
- There is no FSqrt: **Sqrt** is already exact and fast.

## Range remapping & error rules

Use **Inverse Lerp** followed by **Lerp** to map an input range to an output range; add **Saturate** between them for a clamped remap. All inputs must be finite: overflow/non-finite calculations, division by zero in Modulo or Inverse Lerp, and equal bounds in Smoothstep report an error. Underflow may produce zero.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
