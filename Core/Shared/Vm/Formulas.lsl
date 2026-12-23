// #395: the one source of the VM's operations. Each formula is written here once; Tools/Write-VmFormulas.py makes from it
//   Core/Source/Vm/LbVmFormulas.generated.h                         for the CPU VM (Core)
//   Core/Shared/Shaders/GpuShared/VmFormulas.generated.lsl          for the GPU VM (every engine's shaders)
// Never edit those two. After a change here run the tool, then `LiberaFxConverter shaders`; the CI refuses old files.
//
// The language is the portable shader language (docs/design/shader-sdk.md), numbers of one lane only. Above each function:
//   operation NAME: id of the CPU node; the GPU instruction has the same name in Editor/Assets/Vm/Operations.json
//   packet:    the parameters in the order of the GPU instruction's operands, if it is another order
//   allowed:   the inputs that have a result, besides that every input is finite. Else the CPU stops with an error and the GPU gives 0
//   result:    `finite` when finite, allowed inputs can only give a finite number: the CPU's batch then does not look at it again
//   tolerance: how many float steps a graphics card may differ from the recorded result (Core/tests/Vm/FormulaReference.txt).
//              0 only where the graphics APIs promise the exact result. -0 and 0 are equal, and so are 0 and a denormal number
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
