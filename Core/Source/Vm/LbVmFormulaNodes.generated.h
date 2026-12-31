// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// The nodes of the CPU VM that are a formula, in the order of their numbers. LbBuiltinNodes.cpp puts them with the others.
#pragma once

#include "LbVmFormulaNode.h"

#include <array>

namespace liberafx::vm_formula
{
inline auto formulaNodes() noexcept -> std::array<CustomNodeDescriptor, 56>
{
    return {
        descriptor<Abs>(1),
        descriptor<Floor>(2),
        descriptor<Round>(3),
        descriptor<Sign>(4),
        descriptor<Sqrt>(5),
        descriptor<Pow>(6),
        descriptor<Log>(7),
        descriptor<Log10>(8),
        descriptor<Sin>(9),
        descriptor<Cos>(10),
        descriptor<Tan>(11),
        descriptor<ATan>(12),
        descriptor<ATan2>(13),
        descriptor<DegToRad>(14),
        descriptor<RadToDeg>(15),
        descriptor<NormalizeRad>(16),
        descriptor<NormalizeDeg>(17),
        descriptor<Min>(18),
        descriptor<Max>(19),
        descriptor<Clamp>(20),
        descriptor<Lerp>(21),
        descriptor<Mad>(22),
        descriptor<Length, 2>(25),
        descriptor<Dot, 2>(26),
        descriptor<Normalize, 2>(27),
        descriptor<Length, 3>(28),
        descriptor<Dot, 3>(29),
        descriptor<Normalize, 3>(30),
        descriptor<Length, 4>(31),
        descriptor<Dot, 4>(32),
        descriptor<Normalize, 4>(33),
        descriptor<Cross, 3>(34),
        descriptor<Abs, 2>(35),
        descriptor<Min, 2>(36),
        descriptor<Max, 2>(37),
        descriptor<Lerp, 2>(38),
        descriptor<Abs, 3>(39),
        descriptor<Min, 3>(40),
        descriptor<Max, 3>(41),
        descriptor<Lerp, 3>(42),
        descriptor<Abs, 4>(43),
        descriptor<Min, 4>(44),
        descriptor<Max, 4>(45),
        descriptor<Lerp, 4>(46),
        descriptor<Mod>(48),
        descriptor<Frac>(49),
        descriptor<Ceil>(50),
        descriptor<Exp>(51),
        descriptor<Exp2>(52),
        descriptor<Smoothstep>(53),
        descriptor<InverseLerp>(54),
        descriptor<Saturate>(55),
        descriptor<Step>(56),
        descriptor<Truncate>(57),
        descriptor<Ease>(58),
        descriptor<EaseSpeeds>(66),
    };
}
} // namespace liberafx::vm_formula
