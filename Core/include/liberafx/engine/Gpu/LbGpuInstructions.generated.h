// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
// #291 GPU packet (LGPK) instruction opcodes: the numbers the GPU interpreters dispatch on.
#pragma once

#include <cstdint>

namespace liberafx::gpu {

enum class LbGpuInstruction : std::uint32_t {
    Constant = 0,
    ReadAttribute = 1,
    ReadUniform = 2,
    Add = 3,
    Sub = 4,
    Mul = 5,
    Div = 6,
    Sin = 7,
    Cos = 8,
    Clamp = 9,
    Min = 10,
    Max = 11,
    Normalize = 12,
    Length = 13,
    Compose = 14,
    Select = 15,
    Random = 16,
    Component = 17,
    WriteAttribute = 18,
    Abs = 19,
    Floor = 20,
    Ceil = 21,
    Round = 22,
    Frac = 23,
    Mod = 24,
    Sign = 25,
    Pow = 26,
    Sqrt = 27,
    Exp = 28,
    Log = 29,
    Lerp = 30,
    Smoothstep = 31,
    Remap = 32,
    Dot = 33,
    Cross = 34,
    Distance = 35,
    Saturate = 36,
    GradientNoise3D = 37,
    Fbm = 38,
    Turbulence = 39,
    CurlNoise = 40,
    SampleFlowMap = 41,
    GreaterThan = 42,
    LessThan = 43,
    Ease = 48,
    SampleField = 52,
    FieldInside = 53,
    WorldField = 54,
    SceneDepth = 55,
    SceneCollide = 56,
    PointSetSample = 57,
    PointSetRead = 58,
    PointSetCount = 59,
    DecomposeTransform = 66,
    EmitEvent = 69,
    FSin = 70,
    FCos = 71,
    FTan = 72,
    FExp = 73,
    FLog = 74,
    FAtan2 = 75,
    FPow = 76,
    CurveLut = 77,
    EaseSpeeds = 88,
};

inline constexpr std::uint32_t kLbGpuInstructionLimit = 89;

// #294: the pack these operators belong to by name, the first number of other packs, and this table's hash.
inline constexpr char kLbGpuBuiltInPack[] = "libera.nodes.gpu";
inline constexpr std::uint32_t kLbGpuPackNumbers = 1024;
inline constexpr std::uint32_t kLbGpuBuiltInTableHash = 0x7b2999deu;
inline constexpr std::uint32_t kLbGpuBuiltInPacketHash = 0xc73fd0a9u; // LGPK header word 6
inline constexpr std::uint32_t kLbGpuTableInstructionBytes = 32;
inline constexpr std::uint32_t kLbGpuTableParticleStride = 80;

// The CPU VM operation (group or id in Editor/Assets/Vm/Operations.json) an instruction shares its meaning with.
struct LbGpuInstructionInfo final {
    LbGpuInstruction op;
    const char* id;
    const char* cpu; // empty when there is no CPU twin
};

inline constexpr LbGpuInstructionInfo kLbGpuInstructions[64] = {
    {LbGpuInstruction::Constant, "Constant", ""},
    {LbGpuInstruction::ReadAttribute, "ReadAttribute", ""},
    {LbGpuInstruction::ReadUniform, "ReadUniform", ""},
    {LbGpuInstruction::Add, "Add", "Add"},
    {LbGpuInstruction::Sub, "Sub", "Subtract"},
    {LbGpuInstruction::Mul, "Mul", "Multiply"},
    {LbGpuInstruction::Div, "Div", "Divide"},
    {LbGpuInstruction::Sin, "Sin", "Sin"},
    {LbGpuInstruction::Cos, "Cos", "Cos"},
    {LbGpuInstruction::Clamp, "Clamp", ""},
    {LbGpuInstruction::Min, "Min", ""},
    {LbGpuInstruction::Max, "Max", ""},
    {LbGpuInstruction::Normalize, "Normalize", ""},
    {LbGpuInstruction::Length, "Length", ""},
    {LbGpuInstruction::Compose, "Compose", ""},
    {LbGpuInstruction::Select, "Select", ""},
    {LbGpuInstruction::Random, "Random", ""},
    {LbGpuInstruction::Component, "Component", ""},
    {LbGpuInstruction::WriteAttribute, "WriteAttribute", ""},
    {LbGpuInstruction::Abs, "Abs", ""},
    {LbGpuInstruction::Floor, "Floor", ""},
    {LbGpuInstruction::Ceil, "Ceil", ""},
    {LbGpuInstruction::Round, "Round", ""},
    {LbGpuInstruction::Frac, "Frac", ""},
    {LbGpuInstruction::Mod, "Mod", ""},
    {LbGpuInstruction::Sign, "Sign", ""},
    {LbGpuInstruction::Pow, "Pow", "Pow"},
    {LbGpuInstruction::Sqrt, "Sqrt", "Sqrt"},
    {LbGpuInstruction::Exp, "Exp", "Exp"},
    {LbGpuInstruction::Log, "Log", "Log"},
    {LbGpuInstruction::Lerp, "Lerp", ""},
    {LbGpuInstruction::Smoothstep, "Smoothstep", ""},
    {LbGpuInstruction::Remap, "Remap", ""},
    {LbGpuInstruction::Dot, "Dot", ""},
    {LbGpuInstruction::Cross, "Cross", ""},
    {LbGpuInstruction::Distance, "Distance", ""},
    {LbGpuInstruction::Saturate, "Saturate", ""},
    {LbGpuInstruction::GradientNoise3D, "GradientNoise3D", ""},
    {LbGpuInstruction::Fbm, "Fbm", ""},
    {LbGpuInstruction::Turbulence, "Turbulence", ""},
    {LbGpuInstruction::CurlNoise, "CurlNoise", ""},
    {LbGpuInstruction::SampleFlowMap, "SampleFlowMap", ""},
    {LbGpuInstruction::GreaterThan, "GreaterThan", ""},
    {LbGpuInstruction::LessThan, "LessThan", ""},
    {LbGpuInstruction::Ease, "Ease", ""},
    {LbGpuInstruction::SampleField, "SampleField", ""},
    {LbGpuInstruction::FieldInside, "FieldInside", ""},
    {LbGpuInstruction::WorldField, "WorldField", ""},
    {LbGpuInstruction::SceneDepth, "SceneDepth", ""},
    {LbGpuInstruction::SceneCollide, "SceneCollide", ""},
    {LbGpuInstruction::PointSetSample, "PointSetSample", ""},
    {LbGpuInstruction::PointSetRead, "PointSetRead", ""},
    {LbGpuInstruction::PointSetCount, "PointSetCount", ""},
    {LbGpuInstruction::DecomposeTransform, "DecomposeTransform", "DecomposeTransform"},
    {LbGpuInstruction::EmitEvent, "EmitEvent", ""},
    {LbGpuInstruction::FSin, "FSin", "FSin"},
    {LbGpuInstruction::FCos, "FCos", "FCos"},
    {LbGpuInstruction::FTan, "FTan", "FTan"},
    {LbGpuInstruction::FExp, "FExp", "FExp"},
    {LbGpuInstruction::FLog, "FLog", "FLog"},
    {LbGpuInstruction::FAtan2, "FAtan2", "FAtan2"},
    {LbGpuInstruction::FPow, "FPow", "FPow"},
    {LbGpuInstruction::CurveLut, "CurveLut", ""},
    {LbGpuInstruction::EaseSpeeds, "EaseSpeeds", ""},
};

} // namespace liberafx::gpu
