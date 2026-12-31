// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

/// <summary>The function of Vela that calculates an operation, as the catalogue names it. The interpreter calls the same one.</summary>
internal static class GpuVelaCalls
{
    /// <summary>What the call gives, and the call (<see cref="GpuVela"/> picks one of several by the types). Empty: Vela is not written for it yet.</summary>
    public static string[] Of(IrOp operation) => operation switch
    {
        IrOp.ReadAttribute => ["bits: LiberaGpuAttribute(p, {aux}, at, {type})"],
        IrOp.ReadUniform => ["bits: LiberaGpuParticleUniform({aux}, {integer}, p, at, sim, deltaTime, birth, bornNow, part)"],
        IrOp.Add => ["int: {int a} + {int b}", "uint: {uint a} + {uint b}", "float: LiberaFormulaAdd({float a}, {float b})", "float4: LiberaGpuAdd({float4 a}, {float4 b})"],
        IrOp.Subtract => ["int: {int a} - {int b}", "uint: {uint a} - {uint b}", "float: LiberaFormulaSub({float a}, {float b})", "float4: LiberaGpuSub({float4 a}, {float4 b})"],
        IrOp.Multiply => ["int: {int a} * {int b}", "uint: {uint a} * {uint b}", "float: LiberaFormulaMul({float a}, {float b})", "float4: LiberaGpuMul({float4 a}, {float4 b})"],
        IrOp.Divide => ["int: LiberaGpuDiv({int a}, {int b})", "uint: LiberaGpuDiv({uint a}, {uint b})", "float: LiberaGpuDiv({float a}, {float b})", "float4: LiberaGpuDiv({float4 a}, {float4 b})"],
        IrOp.Sin => ["float: LiberaGpuSin({float a})"],
        IrOp.Cos => ["float: LiberaGpuCos({float a})"],
        IrOp.Clamp => ["int: min(max({int a}, {int b}), {int c})", "uint: min(max({uint a}, {uint b}), {uint c})", "float: LiberaGpuClamp({float a}, {float b}, {float c})", "float4: LiberaGpuClamp({float4 a}, {float4 b}, {float4 c})"],
        IrOp.Min => ["int: min({int a}, {int b})", "uint: min({uint a}, {uint b})", "float: LiberaGpuMin({float a}, {float b})", "float4: LiberaGpuMin({float4 a}, {float4 b})"],
        IrOp.Max => ["int: max({int a}, {int b})", "uint: max({uint a}, {uint b})", "float: LiberaGpuMax({float a}, {float b})", "float4: LiberaGpuMax({float4 a}, {float4 b})"],
        IrOp.Normalize => ["float4: LiberaGpuNormalize({float4 a})"],
        IrOp.Length => ["float: LiberaGpuLength({float4 a})"],
        IrOp.Compose => ["float2: float2({float a}, {float b})", "float3: float3({float a}, {float b}, {float c})", "float4: float4({float a}, {float b}, {float c}, {float d})"],
        IrOp.Select => ["same: {bool a} ? {same b} : {same c}"],
        IrOp.Random => ["float: LiberaRandomUnit({whole a}, {whole b}, {uint c})"],
        IrOp.WriteAttribute => ["none: LiberaGpuStoreAttribute(p, {aux}, {bits a}, at, {type})"],
        IrOp.Abs => ["int: LiberaGpuAbs({int a})", "uint: LiberaGpuAbs({uint a})", "float: LiberaGpuAbs({float a})"],
        IrOp.Floor => ["float: LiberaGpuFloor({float a})"],
        IrOp.Ceil => ["float: LiberaGpuCeil({float a})"],
        IrOp.Round => ["float: LiberaGpuRound({float a})"],
        IrOp.Frac => ["float: LiberaGpuFrac({float a})"],
        IrOp.Mod => ["int: LiberaGpuMod({int a}, {int b})", "uint: LiberaGpuMod({uint a}, {uint b})", "float: LiberaGpuMod({float a}, {float b})"],
        IrOp.Sign => ["int: LiberaGpuSign({int a})", "uint: LiberaGpuSign({uint a})", "float: LiberaGpuSign({float a})"],
        IrOp.Pow => ["float: LiberaGpuPow({float a}, {float b})"],
        IrOp.Sqrt => ["float: LiberaGpuSqrt({float a})"],
        IrOp.Exp => ["float: LiberaGpuExp({float a})"],
        IrOp.Log => ["float: LiberaGpuLog({float a})"],
        IrOp.Lerp => ["float: LiberaGpuLerp({float a}, {float b}, {float c})"],
        IrOp.Smoothstep => ["float: LiberaGpuSmoothstep({float a}, {float b}, {float c})"],
        IrOp.Remap => ["float: LiberaGpuRemap({float a}, {float2 b}, {float2 c})"],
        IrOp.Dot => ["float: LiberaGpuDot({float4 a}, {float4 b})"],
        IrOp.Cross => ["float3: LiberaGpuCross({float3 a}, {float3 b})"],
        IrOp.Distance => ["float: LiberaGpuAbs({float a} - {float b})", "float: LiberaGpuLength({float4 a} - {float4 b})"],
        IrOp.Saturate => ["float: LiberaGpuSaturate({float a})"],
        IrOp.GradientNoise3D => ["float: LiberaGpuGradientNoise3D({float3 a}, {uint b})"],
        IrOp.Fbm => ["float: LiberaGpuFbm({float3 a}, {uint b}, {int c}, {float d})"],
        IrOp.Turbulence => ["float: LiberaGpuTurbulence({float3 a}, {uint b}, {int c}, {float d})"],
        IrOp.CurlNoise => ["float3: LiberaGpuCurlNoise({float3 a}, {uint b}, {int c}, {float d})"],
        IrOp.GreaterThan => ["bool: {float a} > {float b}"],
        IrOp.LessThan => ["bool: {float a} < {float b}"],
        IrOp.Ease => ["float: LiberaGpuEase({float a}, {float b})"],
        IrOp.DecomposeTransform => ["float4: LiberaGpuDecompose({float4 a}, {float4 b}, {float4 c}, {float4 d}, {aux})"],
        IrOp.FSin => ["float: LiberaGpuExtendedScalar(LIBERA_OP_F_SIN, {float a}, 0.0, 0.0, float2(0.0, 0.0), float2(0.0, 0.0))"],
        IrOp.FCos => ["float: LiberaGpuExtendedScalar(LIBERA_OP_F_COS, {float a}, 0.0, 0.0, float2(0.0, 0.0), float2(0.0, 0.0))"],
        IrOp.FTan => ["float: LiberaGpuExtendedScalar(LIBERA_OP_F_TAN, {float a}, 0.0, 0.0, float2(0.0, 0.0), float2(0.0, 0.0))"],
        IrOp.FExp => ["float: LiberaGpuExtendedScalar(LIBERA_OP_F_EXP, {float a}, 0.0, 0.0, float2(0.0, 0.0), float2(0.0, 0.0))"],
        IrOp.FLog => ["float: LiberaGpuExtendedScalar(LIBERA_OP_F_LOG, {float a}, 0.0, 0.0, float2(0.0, 0.0), float2(0.0, 0.0))"],
        IrOp.FAtan2 => ["float: LiberaGpuExtendedScalar(LIBERA_OP_F_ATAN2, {float a}, {float b}, 0.0, float2(0.0, 0.0), float2(0.0, 0.0))"],
        IrOp.FPow => ["float: LiberaGpuExtendedScalar(LIBERA_OP_F_POW, {float a}, {float b}, 0.0, float2(0.0, 0.0), float2(0.0, 0.0))"],
        IrOp.CurveLut => ["float: LiberaGpuCurveLut({float a}, {immediate}, {aux}, {integer})"],
        IrOp.EaseSpeeds => ["float: LiberaGpuEaseSpeeds({float a}, {float b}, {float c})"],
        IrOp.MultiplyThenAdd => ["float: LiberaGpuMad({float a}, {float b}, {float c})", "float4: LiberaGpuMad({float4 a}, {float4 b}, {float4 c})"],
        IrOp.RandomInteger => ["float: float(LiberaRandomInteger({whole a}, {whole b}, {uint d}, LiberaGpuWholeInt({float2 c}.x), LiberaGpuWholeInt({float2 c}.y)))"],
        _ => []
    };
}
