// #562: the one source of the rotations, for CPU and GPU particles. Tools/Write-Rotations.py makes from it
//   Core/Source/Math/LbRotations.generated.h       for the CPU: templates, which the nodes use with double
//   Converter/Gpu/RotationFormulas.generated.cs    for the GPU: the instructions that the converter puts into a program
// Never edit those two. After a change here run the tool; the CI refuses old files.
//
// Each function is only: lines `TYPE NAME = VALUE;` and one `return VALUE;`. VALUE is one expression or `A ? B : C`, with the operators
// + - * / < >, the lanes .x to .w, float3(...), float4(...), a function above it, and the functions that the tool lists in CALLS.
// A quaternion is (x, y, z, w). Angles are degrees: x roll, y pitch, z yaw. LiberaFormulaNormalize gives 0 for a vector of 0.
//
// Two numbers are limits, the same ones for CPU and GPU:
//   0.9995       Slerp: closer rotations than this (the dot product) are blended in a straight line
//   0.000244140625 (2^-12)  To Euler: with a smaller cosine of the pitch only roll and yaw together are known, so roll is 0.
//                It is the limit of Decompose Transform. A float has about 1e-7 there, so a much smaller limit gives noise.

// A quaternion of 0 is no rotation.
float4 LiberaRotationUnit(float4 q)
{
    float4 unit = LiberaFormulaNormalize(q);
    return dot(unit, unit) > 0.5 ? unit : float4(0.0, 0.0, 0.0, 1.0);
}

float4 LiberaRotationConjugate(float4 q)
{
    return q * float4(-1.0, -1.0, -1.0, 1.0);
}

float4 LiberaRotationInverse(float4 q)
{
    float4 unit = LiberaFormulaNormalize(q);
    return dot(unit, unit) > 0.5 ? LiberaRotationConjugate(unit) / length(q) : float4(0.0, 0.0, 0.0, 1.0);
}

// First b, then a.
float4 LiberaRotationMultiply(float4 a, float4 b)
{
    return float4(a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}

// Rz(yaw) * Ry(-pitch) * Rx(-roll): the product of the three quaternions, without the terms that are 0.
float4 LiberaRotationFromEuler(float3 degrees)
{
    float3 halves = degrees * float3(-0.5, -0.5, 0.5);
    float sx = LiberaMathSinDegrees(halves.x);
    float cx = LiberaMathCosDegrees(halves.x);
    float sy = LiberaMathSinDegrees(halves.y);
    float cy = LiberaMathCosDegrees(halves.y);
    float sz = LiberaMathSinDegrees(halves.z);
    float cz = LiberaMathCosDegrees(halves.z);
    float x = cy * sx;
    float y = sy * cx;
    float z = -(sy * sx);
    float w = cy * cx;
    return float4(cz * x - sz * y, cz * y + sz * x, cz * z + sz * w, cz * w - sz * z);
}

// An axis of 0 is no rotation.
float4 LiberaRotationAxisAngle(float3 axis, float degrees)
{
    float3 unit = LiberaFormulaNormalize(axis);
    float3 part = unit * LiberaMathSinDegrees(degrees * 0.5);
    float cosine = LiberaMathCosDegrees(degrees * 0.5);
    return dot(unit, unit) > 0.5 ? float4(part.x, part.y, part.z, cosine) : float4(0.0, 0.0, 0.0, 1.0);
}

// From -180 (included) to 180.
float LiberaRotationWrapped(float degrees)
{
    return degrees < 180.0 ? degrees : degrees - 360.0;
}

float3 LiberaRotationToEuler(float4 q)
{
    float4 r = LiberaRotationUnit(q);
    float m00 = 1.0 - 2.0 * (r.y * r.y + r.z * r.z);
    float m01 = 2.0 * (r.x * r.y - r.z * r.w);
    float m10 = 2.0 * (r.x * r.y + r.z * r.w);
    float m11 = 1.0 - 2.0 * (r.x * r.x + r.z * r.z);
    float m20 = 2.0 * (r.x * r.z - r.y * r.w);
    float m21 = 2.0 * (r.y * r.z + r.x * r.w);
    float m22 = 1.0 - 2.0 * (r.x * r.x + r.y * r.y);
    float sine = clamp(m20, -1.0, 1.0);
    float cosine = sqrt(m00 * m00 + m10 * m10);
    float up = sine < 0.0 ? -90.0 : 90.0;
    float3 locked = float3(0.0, up, LiberaRotationWrapped(LiberaMathAtan2(-m01, m11) * 57.29577951308232));
    float roll = LiberaRotationWrapped(LiberaMathAtan2(-m21, m22) * 57.29577951308232);
    float yaw = LiberaRotationWrapped(LiberaMathAtan2(m10, m00) * 57.29577951308232);
    return cosine > 0.000244140625 ? float3(roll, LiberaMathAtan2(sine, cosine) * 57.29577951308232, yaw) : locked;
}

// The short way. The angle comes from the two chords, which is precise for a small one too.
float4 LiberaRotationSlerp(float4 start, float4 end, float t)
{
    float4 first = LiberaRotationUnit(start);
    float4 other = LiberaRotationUnit(end);
    float near = dot(first, other);
    float4 second = near < 0.0 ? other * -1.0 : other;
    float part = saturate(t);
    float angle = 2.0 * LiberaMathAtan2(length(first - second), length(first + second));
    float sine = LiberaMathSin(angle);
    bool far = abs(near) < 0.9995;
    float before = far ? LiberaMathSin((1.0 - part) * angle) / sine : 1.0 - part;
    float after = far ? LiberaMathSin(part * angle) / sine : part;
    return LiberaRotationUnit(first * before + second * after);
}

// v + 2w (u x v) + u x 2 (u x v)
float3 LiberaRotationRotate(float4 q, float3 v)
{
    float4 r = LiberaRotationUnit(q);
    float3 axis = float3(r.x, r.y, r.z);
    float3 across = cross(axis, v) * 2.0;
    return v + across * r.w + cross(axis, across);
}

// The rows of Rz(yaw) * Ry(-pitch) * Rx(-roll), from the sines and the cosines of roll, pitch and yaw.
float3 LiberaRotationRow0(float3 s, float3 c)
{
    return float3(c.z * c.y, c.z * s.y * s.x - s.z * c.x, -(c.z * s.y * c.x + s.z * s.x));
}

float3 LiberaRotationRow1(float3 s, float3 c)
{
    return float3(s.z * c.y, s.z * s.y * s.x + c.z * c.x, c.z * s.x - s.z * s.y * c.x);
}

float3 LiberaRotationRow2(float3 s, float3 c)
{
    return float3(s.y, -(c.y * s.x), c.y * c.x);
}

// A row of the adjugate of a 4x4 matrix, whose rows are given without the column of that number. For the columns 1 and 3 it is the negative.
float4 LiberaRotationCofactors(float3 a, float3 b, float3 c, float3 d)
{
    float s0 = a.y * b.z - b.y * a.z;
    float s1 = a.x * b.z - b.x * a.z;
    float s2 = a.x * b.y - b.x * a.y;
    float c0 = c.y * d.z - d.y * c.z;
    float c1 = c.x * d.z - d.x * c.z;
    float c2 = c.x * d.y - d.x * c.y;
    return float4(b.x * c0 - b.y * c1 + b.z * c2, -(a.x * c0 - a.y * c1 + a.z * c2), d.x * s0 - d.y * s1 + d.z * s2, -(c.x * s0 - c.y * s1 + c.z * s2));
}
