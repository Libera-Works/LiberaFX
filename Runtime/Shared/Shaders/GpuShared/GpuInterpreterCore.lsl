// The GPU particle register interpreter shared by the simulation (GpuParticle) and the Render
// Graph (GpuRenderGraph) modules. Programs are packets of 64-byte instructions (Instructions[4 + n * 4
// .. 7 + n * 4]: first = op, destination, a, b; second = c, type, aux, d; immediate; integer) whose
// SSA registers live in Registers[particle * registers + index]. Register n is the result of
// instruction n, so an operand's type is its instruction's second.y. The 64-byte LGPK header
// (Instructions[0..3]) carries the instruction count (word 3), register count (4), stage (5),
// default-age flag (12) and custom attribute stride (13).
// The importing module declares Instructions and Registers.
// Portable Libra shader source: see docs/design/shader-sdk.md.
struct LibraParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBRA_DECLARATIONS

bool LibraGpuFiniteParticle(LibraParticle p)
{
    return LibraGpuIsFinite(p.positionAge) && LibraGpuIsFinite(p.velocityLifetime) &&
        LibraGpuIsFinite(p.color) && LibraGpuIsFinite(p.sizeRotation);
}

uint LibraGpuInstructionCount() { return LIBRA_LOAD(Instructions, 0u).w; }
uint LibraGpuRegisterCount() { return LIBRA_LOAD(Instructions, 1u).x; }

uint4 LibraGpuLoadRegister(uint particle, uint index)
{
    if (index == 0xffffffffu) return uint4(0u, 0u, 0u, 0u);
    return LIBRA_LOAD(Registers, particle * LibraGpuRegisterCount() + index);
}

// The type of register index (the result type of instruction index): 0 float, 1 int, 2 uint,
// 3 bool, 4..6 two..four float lanes.
uint LibraGpuRegisterType(uint index)
{
    return LIBRA_LOAD(Instructions, 5u + index * 4u).y;
}

// A float operand; a scalar widens to every lane of a vector result.
float4 LibraGpuFloatInput(uint4 bits, uint index, uint resultType)
{
    float4 v = asfloat(bits);
    return LibraGpuRegisterType(index) == 0u && resultType >= 4u ? v.xxxx : v;
}

// The attribute slots 0..11 of the fixed particle record (custom attributes are module business).
uint4 LibraGpuParticleAttribute(LibraParticle p, uint slot)
{
    if (slot == 0u) return asuint(float4(p.positionAge.xyz, 0.0));
    if (slot == 1u) return asuint(float4(p.velocityLifetime.xyz, 0.0));
    if (slot == 2u) return asuint(p.color);
    if (slot == 3u) return asuint(float4(p.sizeRotation.xy, 0.0, 0.0));
    if (slot == 4u) return asuint(float4(p.sizeRotation.z, 0.0, 0.0, 0.0));
    if (slot == 5u) return asuint(float4(p.positionAge.w, 0.0, 0.0, 0.0));
    if (slot == 6u) return asuint(float4(p.velocityLifetime.w, 0.0, 0.0, 0.0));
    if (slot == 7u) return uint4(p.seedAlive.y != 0u ? 1u : 0u, 0u, 0u, 0u);
    if (slot == 9u) return asuint(float4(p.sizeRotation.w, 0.0, 0.0, 0.0));
    if (slot == 10u) return uint4(p.seedAlive.z, 0u, 0u, 0u);
    if (slot == 11u) return uint4(p.seedAlive.w, 0u, 0u, 0u);
    return uint4(p.seedAlive.x, 0u, 0u, 0u);
}

float LibraGpuExtendedScalar(uint op, float a, float b, float c, float2 sourceRange, float2 targetRange)
{
    if (op == 19u) return LibraGpuAbs(a);
    if (op == 20u) return LibraGpuFloor(a);
    if (op == 21u) return LibraGpuCeil(a);
    if (op == 22u) return LibraGpuRound(a);
    if (op == 23u) return LibraGpuFrac(a);
    if (op == 24u) return LibraGpuMod(a, b);
    if (op == 25u) return LibraGpuSign(a);
    if (op == 26u) return LibraGpuPow(a, b);
    if (op == 27u) return LibraGpuSqrt(a);
    if (op == 28u) return LibraGpuExp(a);
    if (op == 29u) return LibraGpuLog(a);
    if (op == 30u) return LibraGpuLerp(a, b, c);
    if (op == 31u) return LibraGpuSmoothstep(a, b, c);
    if (op == 32u) return LibraGpuRemap(a, sourceRange, targetRange);
    if (op == 48u) return LibraGpuEase(a, b);
    return LibraGpuSaturate(a);
}

// Every operation that only reads its operands (no particle, globals, outputs or textures).
// Returns false for the operations the importing kernel handles itself.
bool LibraGpuPureOperation(uint op, uint4 first, uint4 second, uint4 immediate, uint4 integer,
    uint4 a, uint4 b, uint4 c, uint4 d, inout uint4 result)
{
    uint type = second.y;
    uint aux = second.z;
    if (op == 0u)
    {
        result = (type == 1u || type == 2u || type == 3u) ? integer : immediate;
    }
    else if ((op >= 3u && op <= 6u) || (op >= 9u && op <= 11u))
    {
        if (type == 1u || type == 2u)
        {
            uint x = a.x;
            uint y = b.x;
            uint z = c.x;
            uint r = 0u;
            if (op == 3u) r = x + y;
            else if (op == 4u) r = x - y;
            else if (op == 5u) r = x * y;
            else if (op == 6u) r = type == 1u ? asuint(LibraGpuDiv(asint(x), asint(y))) : LibraGpuDiv(x, y);
            else if (type == 1u)
            {
                if (op == 9u) r = asuint(min(max(asint(x), asint(y)), asint(z)));
                else if (op == 10u) r = asuint(min(asint(x), asint(y)));
                else r = asuint(max(asint(x), asint(y)));
            }
            else if (op == 9u) r = min(max(x, y), z);
            else if (op == 10u) r = min(x, y);
            else r = max(x, y);
            result = uint4(r, 0u, 0u, 0u);
        }
        else
        {
            float4 x = LibraGpuFloatInput(a, first.z, type);
            float4 y = LibraGpuFloatInput(b, first.w, type);
            float4 z = float4(0.0, 0.0, 0.0, 0.0);
            if (op == 9u) z = LibraGpuFloatInput(c, second.x, type);
            float4 r;
            if (op == 3u) r = x + y;
            else if (op == 4u) r = x - y;
            else if (op == 5u) r = x * y;
            else if (op == 6u) r = LibraGpuDiv(x, y);
            else if (op == 9u) r = min(max(x, y), z);
            else if (op == 10u) r = min(x, y);
            else r = max(x, y);
            result = asuint(r);
        }
    }
    else if (op == 7u) result = asuint(sin(asfloat(a)));
    else if (op == 8u) result = asuint(cos(asfloat(a)));
    else if (op == 12u || op == 13u)
    {
        float4 v = asfloat(a);
        uint components = LibraGpuRegisterType(first.z) - 2u;
        if (components < 4u) v.w = 0.0;
        if (components < 3u) v.z = 0.0;
        if (op == 13u) result = asuint(float4(length(v), 0.0, 0.0, 0.0));
        else result = asuint(LibraGpuNormalize(v));
    }
    else if (op == 14u) result = uint4(a.x, b.x, c.x, d.x);
    else if (op == 15u) result = a.x != 0u ? b : c;
    else if (op == 16u) result = uint4(asuint(LibraGpuRandom(a.x)), 0u, 0u, 0u);
    else if (op == 17u) result = uint4(a[aux], 0u, 0u, 0u);
    else if ((op >= 19u && op <= 32u) || op == 36u || op == 48u)
    {
        if (type == 1u)
        {
            int value = asint(a.x);
            int r = 0;
            if (op == 19u) r = LibraGpuAbs(value);
            else if (op == 25u) r = LibraGpuSign(value);
            else r = LibraGpuMod(value, asint(b.x));
            result = uint4(asuint(r), 0u, 0u, 0u);
        }
        else if (type == 2u)
        {
            uint r = 0u;
            if (op == 19u) r = LibraGpuAbs(a.x);
            else if (op == 25u) r = LibraGpuSign(a.x);
            else r = LibraGpuMod(a.x, b.x);
            result = uint4(r, 0u, 0u, 0u);
        }
        else
        {
            float4 x = asfloat(a);
            float4 y = asfloat(b);
            float4 z = asfloat(c);
            if (op == 24u || op == 26u || op == 30u || op == 31u || op == 48u)
            {
                x = LibraGpuFloatInput(a, first.z, type);
                y = LibraGpuFloatInput(b, first.w, type);
                if (op == 30u || op == 31u) z = LibraGpuFloatInput(c, second.x, type);
            }
            float2 sourceRange = asfloat(b).xy;
            float2 targetRange = asfloat(c).xy;
            result = asuint(float4(
                LibraGpuExtendedScalar(op, x.x, y.x, z.x, sourceRange, targetRange),
                LibraGpuExtendedScalar(op, x.y, y.y, z.y, sourceRange, targetRange),
                LibraGpuExtendedScalar(op, x.z, y.z, z.z, sourceRange, targetRange),
                LibraGpuExtendedScalar(op, x.w, y.w, z.w, sourceRange, targetRange)));
        }
    }
    else if (op == 33u || op == 35u)
    {
        float4 x = asfloat(a);
        float4 y = asfloat(b);
        uint sourceType = LibraGpuRegisterType(first.z);
        float value = 0.0;
        if (op == 33u)
        {
            if (sourceType == 4u) value = LibraGpuDot(x.xy, y.xy);
            else if (sourceType == 5u) value = LibraGpuDot(x.xyz, y.xyz);
            else value = LibraGpuDot(x, y);
        }
        else
        {
            if (sourceType == 0u) value = LibraGpuDistance(x.x, y.x);
            else if (sourceType == 4u) value = LibraGpuDistance(x.xy, y.xy);
            else if (sourceType == 5u) value = LibraGpuDistance(x.xyz, y.xyz);
            else value = LibraGpuDistance(x, y);
        }
        result = uint4(asuint(value), 0u, 0u, 0u);
    }
    else if (op == 34u) result = asuint(float4(LibraGpuCross(asfloat(a).xyz, asfloat(b).xyz), 0.0));
    else if (op == 37u) result = uint4(asuint(LibraGpuGradientNoise3D(asfloat(a).xyz, b.x)), 0u, 0u, 0u);
    else if (op == 38u) result = uint4(asuint(LibraGpuFbm(asfloat(a).xyz, b.x, asint(c.x), asfloat(d.x))), 0u, 0u, 0u);
    else if (op == 39u) result = uint4(asuint(LibraGpuTurbulence(asfloat(a).xyz, b.x, asint(c.x), asfloat(d.x))), 0u, 0u, 0u);
    else if (op == 40u) result = asuint(float4(LibraGpuCurlNoise(asfloat(a).xyz, b.x, asint(c.x), asfloat(d.x)), 0.0));
    else if (op == 42u) result = uint4(asfloat(a.x) > asfloat(b.x) ? 1u : 0u, 0u, 0u, 0u);
    else if (op == 43u) result = uint4(asfloat(a.x) < asfloat(b.x) ? 1u : 0u, 0u, 0u, 0u);
    else return false;
    return true;
}
