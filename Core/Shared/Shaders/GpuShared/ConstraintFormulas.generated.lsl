// Generated from Core/Shared/Vm/ConstraintFormulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// Portable Libera shader source: see docs/design/shader-sdk.md.

float3 LiberaConstraintDirection(float3 a)
{
    float size = length(a);
    return size > 9.999999974752427e-7 ? a * (1.0 / (size > 9.999999974752427e-7 ? size : 9.999999974752427e-7)) : float3(0.0, 1.0, 0.0);
}

float4 LiberaConstraintContact(uint kind, bool inside, float3 position, float3 center, float3 size)
{
    float3 local = position - center;
    if (kind == 0u)
    {
        float3 up = LiberaConstraintDirection(size);
        return float4(up, dot(local, up));
    }
    if (kind == 1u)
    {
        float3 away = LiberaConstraintDirection(local);
        float reach = length(local);
        return inside ? float4(away * -1.0, size.x - reach) : float4(away, reach - size.x);
    }
    float3 h = max(size, float3(0.0, 0.0, 0.0));
    float ax = h.x - abs(local.x);
    float ay = h.y - abs(local.y);
    float az = h.z - abs(local.z);
    float least = min(ax, min(ay, az));
    float3 face = float3(0.0, 0.0, local.z < 0.0 ? -1.0 : 1.0);
    if (!(least < ax)) face = float3(local.x < 0.0 ? -1.0 : 1.0, 0.0, 0.0);
    else if (!(least < ay)) face = float3(0.0, local.y < 0.0 ? -1.0 : 1.0, 0.0);
    if (inside) return float4(face * -1.0, least);
    float3 clamped = max(min(local, h), h * -1.0);
    float3 outside = local - clamped;
    float gap = length(outside);
    bool isOutside = gap > 9.999999974752427e-7;
    return isOutside ? float4(outside * (1.0 / (isOutside ? gap : 9.999999974752427e-7)), gap) : float4(face, -least);
}

float3 LiberaConstraintPushOut(float3 x, float4 contact, float radius)
{
    if (contact.w < radius)
    {
        float push = radius - contact.w;
        return x + contact.xyz * push;
    }
    return x;
}

float3 LiberaConstraintFriction(float3 start, float3 x, float3 carried, float3 normal, float share)
{
    float3 slide = x - start - carried;
    float part = dot(slide, normal);
    return x - (slide - normal * part) * share;
}

float4 LiberaConstraintTetherStep(float3 d, float len, float most, float wi, float wj, float relaxation, float multiplier)
{
    if (!(len > 0.0)) return float4(0.0, 0.0, 0.0, 0.0);
    float weight = wi + wj;
    if (!(weight > 0.0)) return float4(0.0, 0.0, 0.0, 0.0);
    float next = min(multiplier + relaxation * (most - len) / weight, 0.0);
    float delta = next - multiplier;
    if (!isfinite(delta)) return float4(0.0, 0.0, 0.0, 0.0);
    return float4((wi * delta) * d / len, delta);
}

float4 LiberaConstraintLinkStep(float3 d, float len, float rest, float wi, float wj, float alpha, float relaxation, float multiplier)
{
    if (!(len > 0.0)) return float4(0.0, 0.0, 0.0, 0.0);
    float denominator = wi + wj + alpha;
    if (!(denominator > 0.0)) return float4(0.0, 0.0, 0.0, 0.0);
    float delta = relaxation * (-(len - rest) - alpha * multiplier) / denominator;
    if (!isfinite(delta)) return float4(0.0, 0.0, 0.0, 0.0);
    return float4((wi * delta) * d / len, delta);
}
