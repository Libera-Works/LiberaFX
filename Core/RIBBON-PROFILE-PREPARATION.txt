# Ribbon profile preparation (independent groundwork)

This is a standalone, caller-buffer CPU path preparation API in
`LbRibbonProfile.h` / `LbRibbonProfile.cpp`. The runtime and focused test
source `tests/Renderer/Ribbon/RibbonProfileTests.cpp` are registered in CMake, and an Unreal
Core source forwarding unit is provided. The explicit `buildRibbon` profile
overload uses this preparation with separate per-path scratch; existing
overloads remain profile-free. The CPU Ribbon owner has explicit profile support with owned keys and bounded
preparation scratch; see CPU-RIBBON-OWNER.txt. Experimental authoring, GPU and
engine paths are documented separately and are not evidence of verified
end-to-end behavior.

## Existing curve investigation

`Editor/Models/Graph/FCurve.cs` stores ordered keys with a time, value, incoming and
outgoing slopes and weights, and the left key's Constant (0), Linear (1), or
Cubic (2) interpolation. Values outside the key domain clamp to the endpoint.
An exact internal Constant right key yields that right key's value. Cubic with
default weights uses Hermite; other weights use a weighted Bezier with the
editor's bounded eight-iteration Newton/bisection solve. It is not an exact
analytic inversion. The existing editor/compiler expands weighted cubics into
16 segments when compiling ordinary VFX curves. The current native VFX
evaluator uses unweighted Hermite and has different exact-internal-key step
behavior. These paths are not this Ribbon evaluator.

The current `GpuCurveData` has different numeric interpolation labels and no
weights. `RegisterBytecode` samples 17 points.
Their interpolated LUTs can smear steps or miss narrow features and are not
equivalent to the editor's cubic or Constant curve. Do not reuse them as an
exact implementation of this profile.

## Profile representation and sampling

The new semantic key fields preserve value, slopes, tangent weights, and the
editor interpolation labels. Key domain is normalized *distance*, not seconds:
an eventual editor conversion must explicitly interpret this axis and slopes
in multiplier per normalized distance. This in-memory C++ struct is neither a
binary interchange format nor a GPU ABI. An eventual versioned transport must
specify fields, precision, ordering, limits and interpretation explicitly;
never memcpy a C++ struct into a shader or existing VFX bytecode.

1..10000 strictly increasing keys are accepted in [0,1], with finite values
in [0,1e6], finite slopes in [-1e6,1e6] and weights in [0.01,0.99]. The
profile follows the editor's segment and endpoint rules, including weighted
solver and exact-key Constant behavior, then clamps the evaluated multiplier
to >= 0. Thus a cubic overshoot below zero produces width zero; negative key
values are rejected rather than silently repaired. A multiplier above one is
allowed. Zero input width and zero resulting width are valid. There is no
implicit default curve: an empty profile is invalid.

Each call handles one ordered open path. Normalized distance is cumulative
Euclidean arc length of its piecewise-linear input centerline, divided by total
path length. A branch or merge is a separate path and restarts at zero; a
junction may therefore get different multipliers in different paths. The
caller supplies full particle size/width and RGBA at each node. Inserted
centers, base widths and linear unpremultiplied RGBA are linearly interpolated
per edge, then the interpolated base width is multiplied by the evaluated
profile. Original endpoint centers and attributes are preserved except for
the intentional profile width multiplication. There is no UV, mesh or cross
plane in the preparation API. The profile `buildRibbon` overload uses these
same prepared points for both planes and preserves per-path ranges and global
indices; it remains a portable CPU geometry step, not renderer integration.

`minimumSegmentsPerEdge` sets at least that many linear subdivisions per
original edge; `maxNormalizedStep` (0,1] also limits normalized arc distance
between samples. They are combined by taking the larger segment count.
The calculation uses double arithmetic and `ceil`; floating-point rounding
near an integer boundary can produce one more segment than the ideal exact
arithmetic result. The limit is a sampling bound, not a promise of the
minimum mathematically possible segment count.
The path has at most 4096 output points, including original nodes. Capacity
shortage returns the required point count; other failures return zero. Output
is untouched on any failure. Inputs, output, written count and diagnostic are
non-overlapping and inputs immutable; array overlap is checked and scalar
reference separation is a caller precondition. Inputs and generated float centers at
distance <= 1e-6 are rejected, including collapse caused by float rounding;
negative widths, NaNs, invalid curves and overflow fail explicitly.

Subdivision improves sampling resolution, not the shape of the centerline:
segments remain straight. The normalized-step bound is not a bound on width
error: a narrow peak or discontinuity can lie between samples, and geometry
interpolates between sampled widths. Callers must choose adequate resolution
for their curve; there is no adaptive error guarantee, automatic key insertion,
or exact representation of a step discontinuity. A path exceeding the cap is
rejected instead of silently lowering resolution. Very dense subdivisions may
also fail the float-position distinctness check.

## Animation and parity

The static 1D distance-curve overload does not use `effectTime`. A separate
explicit `RibbonWidthWave` overload multiplies that curve by a sinusoidal
factor based on normalized path distance and finite effect time; the result
changes width, not the centerline. This is not a general keyframed 2D
distance/time profile. See `LbRibbonProfile.h` for its bounds and formula.

Experimental GPU paths are separate implementations. Their float precision,
compiler contraction, step boundaries, workload limits and key-buffer packing
need an explicit cross-platform parity contract
and measured error tests; bit-identical results or parity across CPU, GPU and
all engines are not claimed. Adapters must share the same coordinate, distance,
branch and time semantics. Engine integration, curve persistence/conversion,
GPU execution and observed visual behavior have not been verified end to end.

GPU paths must bound and check arithmetic, allocation and dispatch capacity
before consuming output, and report errors without publishing partial output.
Their synchronization and completion limits are documented in the relevant
private integration specifications.

The CPU compares distances computed in double from float input and output
centers to the absolute `1e-6` cutoff; a float-only GPU calculation, squared
distance, flush-to-zero, or contraction can classify near-threshold positions
differently. Normalized-distance accumulation and `ceil` near an integer can
likewise change segment counts and thus capacity and offsets. Near an exact
Constant key, precision can select opposite sides of its discontinuity.
Future GPU work must explicitly define precision, threshold and boundary
policies, compare CPU/GPU behavior around these cases, and surface unsupported
or mismatched outcomes rather than claiming parity from matching formulas.
