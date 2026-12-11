// LIBERA_CONST(Missing) names no constant: expanding it here would fail the module.
/* LIBERA_LOAD(Values, 0u) in a block comment stays as written too. */
LIBERA_DECLARATIONS
float3 LiberaDialectShape(float3 p)
{
    float3 m = fmod(p, float3(2.0, 2.0, 2.0));
    float2 n = fmod(p.xy, float2(3.0, 3.0));
    uint3 bits = asuint(m);
    int2 whole = asint(n);
    float3 row = LIBERA_CONST(Rows)[1].xyz;
    float3 column = LIBERA_CONST(Basis)[0];
    float3 flags = LIBERA_CONST(Flags).y ? float3(1.0, 1.0, 1.0) : float3(0.0, 0.0, 0.0);
    return asfloat(bits) + asfloat(whole).xyx + row + column + flags;
}
LIBERA_KERNELS
void FirstMain(uint3 id)
{
    float3 shaped = LiberaDialectShape(float3(id) * LIBERA_CONST(Scale /* metres */));
    LIBERA_STORE(Values, id.x, uint4(asuint(shaped), 0u));
}
void SecondMain(uint3 id)
{
    uint4 v = LIBERA_LOAD(Values, id.x);
    LIBERA_STORE(Values, id.x, v + uint4(1u, 1u, 1u, 1u));
}
