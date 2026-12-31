// #395: the one source of the VM's operations. Each formula is written here once; Tools/Write-VmFormulas.py makes from it
//   Core/Source/Vm/LbVmFormulas.generated.h                         for the CPU VM (Core)
//   Core/Source/Vm/LbVmFormulaNodes.generated.h                     the table of its nodes: a new node needs no other source of Core
//   Core/Shared/Shaders/GpuShared/VmFormulas.generated.lsl          for the GPU VM (every engine's shaders)
//   Converter/Gpu/VmFormulas.generated.cs                           for the nodes without a GPU instruction of their own
// Never edit those four. After a change here run the tool, then `LiberaFxConverter shaders`; the CI refuses old files.
//
// The language is the portable shader language (docs/design/shader-sdk.md). A function of floats is one lane: both VMs run it for
// each lane of a vector. A function of float4 (or float3) is for whole vectors; a node with fewer lanes gives 0 for the others.
// Above each function:
//   operation NAME: id of the CPU node (of a float function also the nodes that run it for 2, 3 and 4 lanes: `nodes 1, 35, 39, 43`; of float4:
//              the nodes for 2, 3 and 4 lanes); the GPU instruction has the same name in
//              Editor/Assets/Vm/Operations.json. `no node`: only the GPU has the operation as one. `table operation`: the CPU has it as
//              operations of its table (LbCpuParticleBatchKernels.cpp, LbVfxInstanceEvaluation.cpp), which call the function
//   gpu:       for a node without a GPU instruction. `formula`: the converter makes it of other instructions, so the function is one
//              expression. `none`: only the CPU has the node
//   rule:      `own`: the function LiberaGpuNAME around it is written by hand in GpuSupport.lsl, because its rule for errors is another one
//   packet:    the parameters in the order of the GPU instruction's operands, if it is another order. NAME = NUMBER: the
//              instruction has no such operand, and the GPU always calculates with that number. (LOW, HIGH): one operand, a float2
//   shared:    the last parameter, when the node has one number of it for all lanes of a vector
//   allowed:   the inputs that have a result, besides that every input is finite. Else the result is 0; the CPU also tells the author (#581)
//   error:     what the CPU then tells: InvalidArgument (also when this line is missing), DivideByZero or NonFinite
//   result:    `finite` when finite, allowed inputs can only give a finite number: the CPU's batch then does not look at it again
//   tolerance: how many float steps a graphics card may differ from the recorded result (Core/tests/Vm/FormulaReference.txt).
//              0 only where the graphics APIs promise the exact result. -0 and 0 are equal, and so are 0 and a denormal number.
//              A result so large that the tolerance reaches over the largest float may be 0, because the card's own may be infinite
//   precision: `double`: the CPU calculates this text in double and rounds once at the end, and LiberaMathNAME is then Core's own function NAME
//              (Core/Source/Math/LbDeterministicMath.h), the graphics card's is the one of LiberaMath.lsl. Two bodies of the same
//              function, so the tolerance is what tells how far they may be apart
//   terms:     for a sum: the size of its terms. The float steps are then those of this size, because two large terms can leave a
//              small result, and a card may round them once less (a fused multiply-add)
// The CPU gives the recorded bits exactly. A changed result is a changed operation: it needs a decision and a release note.

// The four operations that nearly every program has. The GPU does not look whether a sum or a product is finite.
// operation Add: table operation
// rule: own
// tolerance: 0
float LiberaFormulaAdd(float x, float y) { return x + y; }

// operation Sub: table operation
// rule: own
// tolerance: 0
float LiberaFormulaSub(float x, float y) { return x - y; }

// operation Mul: table operation
// rule: own
// tolerance: 0
float LiberaFormulaMul(float x, float y) { return x * y; }

// operation Div: table operation
// rule: own
// allowed: y != 0.0
// error: DivideByZero
// tolerance: 3
float LiberaFormulaDiv(float x, float y) { return x / y; }

// operation Abs: nodes 1, 35, 39, 43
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

// operation Min: nodes 18, 36, 40, 44
// result: finite
// tolerance: 0
float LiberaFormulaMin(float x, float y) { return y < x ? y : x; }

// operation Max: nodes 19, 37, 41, 45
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
// operation Lerp: nodes 21, 38, 42, 46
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

// Ease with chosen speeds (#448): from 0 to 1, and how fast it goes at both ends; 1 is the speed of a straight line. With 0 and 0 it is
// Smoothstep. Exactly 0 at 0 and exactly 1 at 1. Speeds above 3 can take it past an end.
// operation EaseSpeeds: node 66
// terms: 1.0 + abs(start) + abs(end)
// tolerance: 4
float LiberaFormulaEaseSpeeds(float t, float start, float end)
{
    t = t > 0.0 ? (t < 1.0 ? t : 1.0) : 0.0;
    float rest = 1.0 - t;
    return t * t * (3.0 - 2.0 * t) + start * (t * rest * rest) - end * (t * t * rest);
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

// The exact remainder, with the sign of x. A graphics card has only x - y * trunc(x / y), which is wrong by a whole y where the division
// rounds up. So this divides the whole numbers of the two floats: at most 8 bits of the quotient at a time, once for a quotient below 256.
// operation Mod: node 48
// allowed: y != 0.0
// error: DivideByZero
// result: finite
// tolerance: 0
float LiberaFormulaMod(float x, float y)
{
    uint size = asuint(x) & 0x7fffffffu;
    uint by = asuint(y) & 0x7fffffffu;
    if (size < by) return x;
    int exponent = int(size >> 23u);
    int last = int(by >> 23u);
    uint rest = size & 0x007fffffu;
    uint divisor = by & 0x007fffffu;
    if (exponent > 0) rest = rest | 0x00800000u;
    else exponent = 1;
    if (last > 0) divisor = divisor | 0x00800000u;
    else last = 1;
    rest = rest % divisor;
    LIBERA_LOOP for (int left = exponent - last; left > 0 && rest != 0u; left = left - 8)
        rest = (rest << uint(left < 8 ? left : 8)) % divisor;
    int power = last - 150;
    int part = power / 2;
    float value = float(rest) * asfloat(uint(part + 127) << 23u) * asfloat(uint(power - part + 127) << 23u);
    return (asuint(x) & 0x80000000u) != 0u ? -value : value;
}

// Of angles beyond 65536 a card takes 2 pi away with fewer digits (LiberaMathWrapTwoPi), so there the two sides have nothing in common but the range.
// operation Sin: node 9
// precision: double
// result: finite
// terms: abs(x) > 65536.0 ? 3.0e38 : 1.0
// tolerance: 4
float LiberaFormulaSin(float x) { return LiberaMathSin(x); }

// operation Cos: node 10
// precision: double
// result: finite
// terms: abs(x) > 65536.0 ? 3.0e38 : 1.0
// tolerance: 4
float LiberaFormulaCos(float x) { return LiberaMathCos(x); }

// operation Exp: node 51
// precision: double
// tolerance: 8
float LiberaFormulaExp(float x) { return LiberaMathExp(x); }

// operation Log: node 7
// precision: double
// allowed: x > 0.0
// error: NonFinite
// result: finite
// terms: 1.0
// tolerance: 8
float LiberaFormulaLog(float x) { return LiberaMathLog(x); }

// A negative x has a result when y is a whole number. The card's error grows with y * log(x).
// operation Pow: node 6
// precision: double
// tolerance: 256
float LiberaFormulaPow(float x, float y) { return LiberaMathPow(x, y); }

// The curves of Editor/Assets/Enums (Ease): 0 linear, then In, Out and InOut of 1 sine, 4 to 13 the powers 2 to 5, 16 exponential,
// 19 circle, 22 back, 25 elastic, 28 bounce, 31 speeds: as EaseSpeeds with the speeds 0 and 0
// (#448). Each kind of function stands here once, because a card's compiler writes out every call.
// operation Ease: node 58
// precision: double
// result: finite
// terms: 1.0
// tolerance: 32
float LiberaFormulaEase(float t, float type)
{
    float x = t;
    x = clamp(x, 0.0, 1.0);
    float kind = LiberaFormulaRound(type);
    kind = clamp(kind, 0.0, 32.0);
    int k = int(kind);
    float pi = 3.14159265358979323846;
    bool first = x < 0.5;
    float back = -2.0 * x + 2.0;
    if (k == 0 || k == 32) return x;
    if (k == 31) return x * x * (3.0 - 2.0 * x);
    if (k == 2) return LiberaMathSin((x * pi) * 0.5);
    if (k < 4)
    {
        float wave = LiberaMathCos(k == 1 ? (x * pi) * 0.5 : pi * x);
        return k == 1 ? 1.0 - wave : -(wave - 1.0) * 0.5;
    }
    if (k < 16)
    {
        int power = k < 7 ? 2 : (k < 10 ? 3 : (k < 13 ? 4 : 5));
        int side = k - (power * 3 - 2);
        float base = side == 0 ? x : (side == 1 ? 1.0 - x : (first ? x : back));
        float value = base * base;
        float size = 2.0;
        if (power > 2) { value = value * base; size = 4.0; }
        if (power > 3) { value = value * base; size = 8.0; }
        if (power > 4) { value = value * base; size = 16.0; }
        return side == 0 ? value : (side == 1 ? 1.0 - value : (first ? size * value : 1.0 - value * 0.5));
    }
    if (k < 19 || (k > 24 && k < 28))
    {
        if (x == 0.0 || x == 1.0) return x;
        int side = k < 19 ? k - 16 : k - 25;
        float value = LiberaMathPow(2.0, side == 0 ? 10.0 * x - 10.0 : (side == 1 ? -10.0 * x : (first ? 20.0 * x - 10.0 : -20.0 * x + 10.0)));
        if (k < 19) return side == 0 ? value : (side == 1 ? 1.0 - value : (first ? value * 0.5 : (2.0 - value) * 0.5));
        float turn = (2.0 * pi) / 3.0;
        float halfTurn = (2.0 * pi) / 4.5;
        value = value * LiberaMathSin(side == 0 ? (x * 10.0 - 10.75) * turn : (side == 1 ? (x * 10.0 - 0.75) * turn : (20.0 * x - 11.125) * halfTurn));
        return side == 0 ? -value : (side == 1 ? value + 1.0 : (first ? -value * 0.5 : value * 0.5 + 1.0));
    }
    if (k < 22)
    {
        // The square root of 1 - b * b, from the distance 1 - b: a float keeps all its digits near the end of the circle.
        float rest = k == 19 ? 1.0 - x : (k == 20 ? x : (first ? 1.0 - 2.0 * x : 2.0 * x - 1.0));
        float root = sqrt(rest * (2.0 - rest));
        return k == 19 ? 1.0 - root : (k == 20 ? root : (first ? (1.0 - root) * 0.5 : (root + 1.0) * 0.5));
    }
    if (k < 25)
    {
        float over = 1.70158;
        float more = over * 1.525;
        float base = k == 23 ? x - 1.0 : (first ? 2.0 * x : 2.0 * x - 2.0);
        if (k == 22) return (over + 1.0) * x * x * x - over * x * x;
        if (k == 23) return 1.0 + (over + 1.0) * (base * base * base) + over * (base * base);
        return first ? ((base * base) * ((more + 1.0) * 2.0 * x - more)) * 0.5
            : ((base * base) * ((more + 1.0) * (x * 2.0 - 2.0) + more) + 2.0) * 0.5;
    }
    float place = k == 28 ? 1.0 - x : (k == 29 ? x : (first ? 1.0 - 2.0 * x : 2.0 * x - 1.0));
    float rise = 0.0;
    if (place >= 2.5 / 2.75) { place = place - 2.625 / 2.75; rise = 0.984375; }
    else if (place >= 2.0 / 2.75) { place = place - 2.25 / 2.75; rise = 0.9375; }
    else if (place >= 1.0 / 2.75) { place = place - 1.5 / 2.75; rise = 0.75; }
    float value = 7.5625 * place * place + rise;
    return k == 28 ? 1.0 - value : (k == 29 ? value : (first ? (1.0 - value) * 0.5 : (1.0 + value) * 0.5));
}

// From one range to another, not limited to it. A range without width has no result.
// operation Remap: no node
// packet: x, (low, high), (toLow, toHigh)
// allowed: low != high
// error: DivideByZero
// terms: abs(toLow) + abs((x - low) / (high - low)) * (abs(toLow) + abs(toHigh))
// tolerance: 8
float LiberaFormulaRemap(float x, float low, float high, float toLow, float toHigh) { return toLow + (x - low) / (high - low) * (toHigh - toLow); }

// operation InverseLerp: node 54
// gpu: formula
// allowed: low != high && abs(high - low) <= 3.4028234e38
// error: DivideByZero
// tolerance: 4
float LiberaFormulaInverseLerp(float x, float low, float high) { return (x - low) / (high - low); }

// operation Step: node 56
// gpu: formula
// result: finite
// tolerance: 0
float LiberaFormulaStep(float x, float edge) { return x < edge ? 0.0 : 1.0; }

// operation Truncate: node 57
// gpu: formula
// result: finite
// tolerance: 0
float LiberaFormulaTruncate(float x) { return trunc(x); }

// operation Mad: node 22
// terms: abs(x * y) + abs(z)
// tolerance: 2
float LiberaFormulaMad(float x, float y, float z) { return x * y + z; }

// operation DegToRad: node 14
// gpu: formula
// result: finite
// tolerance: 1
float LiberaFormulaDegToRad(float x) { return x * 0.0174532924; }

// operation RadToDeg: node 15
// gpu: formula
// tolerance: 1
float LiberaFormulaRadToDeg(float x) { return x * 57.2957764; }

// Near its poles a tangent grows with its square, and so does the card's error.
// operation Tan: node 11
// gpu: formula
// precision: double
// terms: abs(x) > 65536.0 ? 3.0e38 : 1.0 + LiberaMathTan(x) * LiberaMathTan(x)
// tolerance: 16
float LiberaFormulaTan(float x) { return LiberaMathTan(x); }

// operation Exp2: node 52
// gpu: formula
// precision: double
// tolerance: 256
float LiberaFormulaExp2(float x) { return LiberaMathExp2(x); }

// operation Log10: node 8
// gpu: formula
// precision: double
// allowed: x > 0.0
// error: NonFinite
// result: finite
// terms: 1.0
// tolerance: 8
float LiberaFormulaLog10(float x) { return LiberaMathLog10(x); }

// operation ATan: node 12
// gpu: none
// precision: double
// result: finite
// tolerance: 0
float LiberaFormulaATan(float x) { return LiberaMathAtan(x); }

// operation ATan2: node 13
// gpu: none
// precision: double
// result: finite
// tolerance: 0
float LiberaFormulaATan2(float y, float x) { return LiberaMathAtan2(y, x); }

// From -pi (included) to pi.
// operation NormalizeRad: node 16
// gpu: none
// result: finite
// tolerance: 0
float LiberaFormulaNormalizeRad(float x)
{
    float rest = LiberaFormulaMod(x, 6.28318548);
    return rest >= 3.14159274 ? rest - 6.28318548 : (rest < -3.14159274 ? rest + 6.28318548 : rest);
}

// operation NormalizeDeg: node 17
// gpu: none
// result: finite
// tolerance: 0
float LiberaFormulaNormalizeDeg(float x)
{
    float rest = LiberaFormulaMod(x, 360.0);
    return rest >= 180.0 ? rest - 360.0 : (rest < -180.0 ? rest + 360.0 : rest);
}
