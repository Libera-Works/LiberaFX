// #395: the one source of the VM's operations. Each formula is written here once; Tools/Write-VmFormulas.py makes from it
//   Core/Source/Vm/LbVmFormulas.generated.h                         for the CPU VM (Core)
//   Core/Shared/Shaders/GpuShared/VmFormulas.generated.lsl          for the GPU VM (every engine's shaders)
// Never edit those two. After a change here run the tool, then `LiberaFxConverter shaders`; the CI refuses old files.
//
// The language is the portable shader language (docs/design/shader-sdk.md). A function of floats is one lane: both VMs run it for
// each lane of a vector. A function of float4 (or float3) is for whole vectors; a node with fewer lanes gives 0 for the others.
// Above each function:
//   operation NAME: id of the CPU node (of float4: the nodes for 2, 3 and 4 lanes); the GPU instruction has the same name in
//              Editor/Assets/Vm/Operations.json
//   packet:    the parameters in the order of the GPU instruction's operands, if it is another order. NAME = NUMBER: the
//              instruction has no such operand, and the GPU always calculates with that number
//   shared:    the last parameter, when the node has one number of it for all lanes of a vector
//   allowed:   the inputs that have a result, besides that every input is finite. Else the CPU stops with an error and the GPU gives 0
//   error:     which error the CPU then gives: InvalidArgument (also when this line is missing), DivideByZero or NonFinite
//   result:    `finite` when finite, allowed inputs can only give a finite number: the CPU's batch then does not look at it again
//   tolerance: how many float steps a graphics card may differ from the recorded result (Core/tests/Vm/FormulaReference.txt).
//              0 only where the graphics APIs promise the exact result. -0 and 0 are equal, and so are 0 and a denormal number
//   terms:     for a sum: the size of its terms. The float steps are then those of this size, because two large terms can leave a
//              small result, and a card may round them once less (a fused multiply-add)
// The CPU gives the recorded bits exactly. A changed result is a changed operation: it needs a decision and a release note.

// operation Abs: node 1
// result: finite
// tolerance: 0
float LiberaFormulaAbs(float x) { return abs(x); }

// Two single choices, not one inside the other: MSVC vectorises only this form.
// operation Sign: node 4
// result: finite
// tolerance: 0
float LiberaFormulaSign(float x) { return (x > 0.0 ? 1.0 : 0.0) - (x < 0.0 ? 1.0 : 0.0); }

// The largest whole number of steps that is not above x. The GPU instruction has whole numbers only.
// operation Floor: node 2
// packet: x, size = 1.0
// allowed: size != 0.0
// error: DivideByZero
// tolerance: 0
float LiberaFormulaFloor(float x, float size) { return floor(x / size) * size; }

// A half goes away from 0. Every step is exact. This form, without a choice, is the one that MSVC vectorises.
// operation Round: node 3
// result: finite
// tolerance: 0
float LiberaFormulaRound(float x)
{
    float whole = trunc(x);
    float rest = x - whole;
    return whole + trunc(rest + rest);
}

// operation Sqrt: node 5
// allowed: x >= 0.0
// error: NonFinite
// result: finite
// tolerance: 4
float LiberaFormulaSqrt(float x) { return sqrt(x); }

// operation Min: node 18
// result: finite
// tolerance: 0
float LiberaFormulaMin(float x, float y) { return y < x ? y : x; }

// operation Max: node 19
// result: finite
// tolerance: 0
float LiberaFormulaMax(float x, float y) { return x < y ? y : x; }

// With the limits the other way round the upper one wins.
// operation Clamp: node 20
// result: finite
// tolerance: 0
float LiberaFormulaClamp(float x, float low, float high)
{
    x = low < x ? x : low;
    return high < x ? high : x;
}

// Exactly x at 0 and exactly y at 1.
// operation Lerp: node 21
// shared: t
// terms: abs(x * (1.0 - t)) + abs(y * t)
// tolerance: 4
float LiberaFormulaLerp(float x, float y, float t) { return x * (1.0 - t) + y * t; }

// Just below a whole number the difference rounds up to 1. A graphics card may use its own instruction instead, which stays
// one step below 1.
// operation Frac: node 49
// result: finite
// tolerance: 1
float LiberaFormulaFrac(float x) { return x - floor(x); }

// operation Ceil: node 50
// result: finite
// tolerance: 0
float LiberaFormulaCeil(float x) { return ceil(x); }

// The edges may be the other way round: the curve then falls from 1 to 0. A distance x - low that is too large for a float
// is limited to 0 or 1 like every other x outside the edges. A graphics card divides by multiplying with 1 / (high - low), and
// above 8.5e37 that is too small for it and becomes 0: edges that far apart are not allowed.
// operation Smoothstep: node 53
// packet: low, high, x
// allowed: low != high && abs(high - low) <= 8.0e37
// result: finite
// tolerance: 8
float LiberaFormulaSmoothstep(float x, float low, float high)
{
    float t = (x - low) / (high - low);
    t = t > 0.0 ? (t < 1.0 ? t : 1.0) : 0.0;
    return t * t * (3.0 - 2.0 * t);
}

// operation Saturate: node 55
// result: finite
// tolerance: 0
float LiberaFormulaSaturate(float x) { return x > 0.0 ? (x < 1.0 ? x : 1.0) : 0.0; }

// operation Dot: nodes 26, 29, 32
// terms: dot(abs(x), abs(y))
// tolerance: 4
float LiberaFormulaDot(float4 x, float4 y) { return dot(x, y); }

// operation Cross: node 34
// terms: dot(abs(x), float3(1.0, 1.0, 1.0)) * dot(abs(y), float3(1.0, 1.0, 1.0))
// tolerance: 4
float3 LiberaFormulaCross(float3 x, float3 y) { return cross(x, y); }

// Divided by the largest lane first: the squares of large and of small numbers do not fit a float.
// operation Length: nodes 25, 28, 31
// tolerance: 8
float LiberaFormulaLength(float4 v)
{
    float size = max(max(abs(v.x), abs(v.y)), max(abs(v.z), abs(v.w)));
    float4 part = v / (size > 0.0 ? size : 1.0);
    return size * sqrt(dot(part, part));
}

// The vector 0 stays 0.
// operation Normalize: nodes 27, 30, 33
// result: finite
// tolerance: 12
float4 LiberaFormulaNormalize(float4 v)
{
    float size = max(max(abs(v.x), abs(v.y)), max(abs(v.z), abs(v.w)));
    float4 part = v / (size > 0.0 ? size : 1.0);
    float root = sqrt(dot(part, part));
    return part / (root > 0.0 ? root : 1.0);
}
