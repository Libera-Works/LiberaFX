---
title: Scalar math nodes
---

# Scalar math nodes

Use these Float nodes to turn time, distance or another value into an effect parameter. For a repeating 0–1 phase, connect time to **Fraction**. To map a range into a blend amount, use **Inverse Lerp → Saturate → Lerp**.

These nodes are evaluated on the CPU, in CPU graphs and CPU Render Graphs. When you edit a GPU particle kernel, add the GPU versions with the kernel's node search. A GPU [Render Graph](render-graph.md) accepts Modulo, Fraction, Ceil, Exp, Exp2 and Saturate from this list.

| Node | Result |
|---|---|
| Modulo | Floating-point remainder `fmod(Value, Divisor)`, with the dividend's sign. A zero divisor fails. |
| Fraction | `Value - floor(Value)`; `-1.25` produces `0.75`. |
| Ceil | Integer toward positive infinity: `-1.25` produces `-1`. |
| Truncate | Integer toward zero: `-1.25` produces `-1`. |
| Exponential / Power of Two (Exp / Exp2) | `e^Value` / `2^Value`. |
| Smoothstep | With `t = clamp((Value - Low) / (High - Low), 0, 1)`, produces `t*t*(3-2*t)`; Low must be strictly less than High. |
| Inverse Lerp | `(Value - Start) / (End - Start)`, without clamping. Equal endpoints fail; reversed endpoints are allowed. |
| Saturate | Value clamped to `[0, 1]`. |
| Step | `0` below Edge, otherwise `1`, including at Edge. |
| Ease | Applies one of 31 easing curves (Linear, In/Out/InOut Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic and Bounce, as on easings.net) to **Time (0..1)**, which is clamped to `[0, 1]`. Choose the curve in **Type**. Back and Elastic overshoot outside `[0, 1]`. |

Use Inverse Lerp followed by Lerp to map an input range to an output range;
add Saturate between them for a clamped remap. All inputs must be finite.
Non-finite calculations, including overflow, fail with `NonFinite`; Modulo
and Inverse Lerp report `DivideByZero` for a zero divisor. Smoothstep reports
`InvalidArgument` for equal or reversed bounds. Underflow may produce zero.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
