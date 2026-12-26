#include "../LbQuaternionMath.h"
#include "../LbRotations.generated.h"

#include <cmath>

// The formulas are in Core/Shared/Vm/Rotations.lsl, for CPU and GPU particles (#562). Here: which inputs are
// told to the author. The result is the formula's also then: no rotation (#581).
namespace liberafx::math
{
namespace
{
using Real3 = rotations::Real3<double>;
using Real4 = rotations::Real4<double>;

auto from(const LbQuaternion& q) noexcept -> Real4 { return {q[0], q[1], q[2], q[3]}; }
auto from(const LbVector& v) noexcept -> Real3 { return {v[0], v[1], v[2]}; }
auto to(const Real4& q) noexcept -> LbQuaternion { return {q.x, q.y, q.z, q.w}; }
auto to(const Real3& v) noexcept -> LbVector { return {v.x, v.y, v.z}; }

template <typename Values> auto finite(const Values& values) noexcept -> bool
{
    for (auto value : values)
    {
        if (!std::isfinite(value)) return false;
    }
    return true;
}

constexpr auto none = LbQuaternion{0, 0, 0, 1};
auto isTurn(const LbQuaternion& q) noexcept -> bool { return finite(q) && rotations::largest(from(q)) > 0; }
} // namespace

auto normalizeQuaternion(const LbQuaternion& value, LbQuaternion& result) noexcept -> bool
{
    const auto valid = isTurn(value);
    result = valid ? to(rotations::LiberaRotationUnit(from(value))) : none;
    return valid;
}

auto conjugateQuaternion(const LbQuaternion& value) noexcept -> LbQuaternion
{
    return to(rotations::LiberaRotationConjugate(from(value)));
}

auto inverseQuaternion(const LbQuaternion& value, LbQuaternion& result) noexcept -> bool
{
    result = isTurn(value) ? to(rotations::LiberaRotationInverse(from(value))) : none;
    return isTurn(value) && finite(result);
}

auto multiplyQuaternion(const LbQuaternion& a, const LbQuaternion& b) noexcept -> LbQuaternion
{
    return to(rotations::LiberaRotationMultiply(from(a), from(b)));
}

auto quaternionFromEuler(const LbVector& degrees) noexcept -> LbQuaternion
{
    return to(rotations::LiberaRotationFromEuler(from(degrees)));
}

auto quaternionToEuler(const LbQuaternion& value, LbVector& degrees) noexcept -> bool
{
    const auto valid = isTurn(value);
    degrees = valid ? to(rotations::LiberaRotationToEuler(from(value))) : LbVector{};
    return valid;
}

auto quaternionFromAxisAngle(const LbVector& axis, double degrees, LbQuaternion& result) noexcept -> bool
{
    const auto valid = finite(axis) && std::isfinite(degrees);
    result = valid ? to(rotations::LiberaRotationAxisAngle(from(axis), degrees)) : none;
    return valid;
}

auto slerpQuaternion(const LbQuaternion& a, const LbQuaternion& b, double t, LbQuaternion& result) noexcept -> bool
{
    const auto valid = std::isfinite(t) && finite(a) && finite(b);
    result = valid ? to(rotations::LiberaRotationSlerp(from(a), from(b), t)) : none;
    return valid && isTurn(a) && isTurn(b);
}

auto rotateByQuaternion(const LbQuaternion& value, const LbVector& vector, LbVector& result) noexcept -> bool
{
    result = isTurn(value) ? to(rotations::LiberaRotationRotate(from(value), from(vector))) : vector;
    return isTurn(value) && finite(result);
}
} // namespace liberafx::math
