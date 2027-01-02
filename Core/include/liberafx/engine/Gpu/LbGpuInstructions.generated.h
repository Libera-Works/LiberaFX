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
    GreaterThan = 42,
    LessThan = 43,
    ReadAttributeById = 46,
    ReadParticleFound = 47,
    Ease = 48,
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
    Mad = 89,
    RandomInteger = 90,
    WorldFieldOutput = 91,
};

inline constexpr std::uint32_t kLbGpuInstructionLimit = 92;

// #294: the pack these operators belong to by name, the first number of other packs, and this table's hash.
inline constexpr char kLbGpuBuiltInPack[] = "libera.nodes.gpu";
inline constexpr std::uint32_t kLbGpuPackNumbers = 1024;
inline constexpr std::uint32_t kLbGpuBuiltInTableHash = 0xe2df0bc3u;
inline constexpr std::uint32_t kLbGpuBuiltInPacketHash = 0x721e4031u; // LGPK header word 6
inline constexpr std::uint32_t kLbGpuTableInstructionBytes = 32;

// The CPU VM operation (group or id in Editor/Assets/Vm/Operations.json) an instruction shares its meaning with.
struct LbGpuInstructionInfo final {
    LbGpuInstruction op;
    const char* id;
    const char* cpu; // empty when there is no CPU twin
};

inline constexpr LbGpuInstructionInfo kLbGpuInstructions[66] = {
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
    {LbGpuInstruction::GreaterThan, "GreaterThan", ""},
    {LbGpuInstruction::LessThan, "LessThan", ""},
    {LbGpuInstruction::ReadAttributeById, "ReadAttributeById", ""},
    {LbGpuInstruction::ReadParticleFound, "ReadParticleFound", ""},
    {LbGpuInstruction::Ease, "Ease", ""},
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
    {LbGpuInstruction::Mad, "Mad", ""},
    {LbGpuInstruction::RandomInteger, "RandomInteger", ""},
    {LbGpuInstruction::WorldFieldOutput, "WorldFieldOutput", ""},
};

// The instructions of a Spawn or Update packet, without those of project packs.
constexpr auto gpuInstructionInKernel(std::uint32_t op) noexcept -> bool
{
    switch (static_cast<LbGpuInstruction>(op)) {
    case LbGpuInstruction::ReadAttribute:
    case LbGpuInstruction::ReadUniform:
    case LbGpuInstruction::Add:
    case LbGpuInstruction::Sub:
    case LbGpuInstruction::Mul:
    case LbGpuInstruction::Div:
    case LbGpuInstruction::Sin:
    case LbGpuInstruction::Cos:
    case LbGpuInstruction::Clamp:
    case LbGpuInstruction::Min:
    case LbGpuInstruction::Max:
    case LbGpuInstruction::Normalize:
    case LbGpuInstruction::Length:
    case LbGpuInstruction::Compose:
    case LbGpuInstruction::Select:
    case LbGpuInstruction::Random:
    case LbGpuInstruction::Component:
    case LbGpuInstruction::WriteAttribute:
    case LbGpuInstruction::Abs:
    case LbGpuInstruction::Floor:
    case LbGpuInstruction::Ceil:
    case LbGpuInstruction::Round:
    case LbGpuInstruction::Frac:
    case LbGpuInstruction::Mod:
    case LbGpuInstruction::Sign:
    case LbGpuInstruction::Pow:
    case LbGpuInstruction::Sqrt:
    case LbGpuInstruction::Exp:
    case LbGpuInstruction::Log:
    case LbGpuInstruction::Lerp:
    case LbGpuInstruction::Smoothstep:
    case LbGpuInstruction::Remap:
    case LbGpuInstruction::Dot:
    case LbGpuInstruction::Cross:
    case LbGpuInstruction::Distance:
    case LbGpuInstruction::Saturate:
    case LbGpuInstruction::GradientNoise3D:
    case LbGpuInstruction::Fbm:
    case LbGpuInstruction::Turbulence:
    case LbGpuInstruction::CurlNoise:
    case LbGpuInstruction::GreaterThan:
    case LbGpuInstruction::LessThan:
    case LbGpuInstruction::ReadAttributeById:
    case LbGpuInstruction::ReadParticleFound:
    case LbGpuInstruction::Ease:
    case LbGpuInstruction::WorldField:
    case LbGpuInstruction::SceneDepth:
    case LbGpuInstruction::SceneCollide:
    case LbGpuInstruction::PointSetSample:
    case LbGpuInstruction::PointSetRead:
    case LbGpuInstruction::PointSetCount:
    case LbGpuInstruction::DecomposeTransform:
    case LbGpuInstruction::EmitEvent:
    case LbGpuInstruction::FSin:
    case LbGpuInstruction::FCos:
    case LbGpuInstruction::FTan:
    case LbGpuInstruction::FExp:
    case LbGpuInstruction::FLog:
    case LbGpuInstruction::FAtan2:
    case LbGpuInstruction::FPow:
    case LbGpuInstruction::CurveLut:
    case LbGpuInstruction::EaseSpeeds:
    case LbGpuInstruction::Mad:
    case LbGpuInstruction::RandomInteger:
    case LbGpuInstruction::WorldFieldOutput:
        return true;
    default:
        return false;
    }
}

// The instructions of a Render-stage packet: those of the operators with renderGraph in Converter/Gpu.Nodes/operators.json, and
// what the converter makes by itself. Constants stand in the pool, not in an instruction.
constexpr auto gpuInstructionInRenderGraph(std::uint32_t op) noexcept -> bool
{
    switch (static_cast<LbGpuInstruction>(op)) {
    case LbGpuInstruction::ReadAttribute:
    case LbGpuInstruction::ReadUniform:
    case LbGpuInstruction::Add:
    case LbGpuInstruction::Sub:
    case LbGpuInstruction::Mul:
    case LbGpuInstruction::Div:
    case LbGpuInstruction::Sin:
    case LbGpuInstruction::Cos:
    case LbGpuInstruction::Clamp:
    case LbGpuInstruction::Min:
    case LbGpuInstruction::Max:
    case LbGpuInstruction::Normalize:
    case LbGpuInstruction::Length:
    case LbGpuInstruction::Compose:
    case LbGpuInstruction::Select:
    case LbGpuInstruction::Random:
    case LbGpuInstruction::Component:
    case LbGpuInstruction::WriteAttribute:
    case LbGpuInstruction::Abs:
    case LbGpuInstruction::Floor:
    case LbGpuInstruction::Ceil:
    case LbGpuInstruction::Round:
    case LbGpuInstruction::Frac:
    case LbGpuInstruction::Mod:
    case LbGpuInstruction::Sign:
    case LbGpuInstruction::Pow:
    case LbGpuInstruction::Sqrt:
    case LbGpuInstruction::Exp:
    case LbGpuInstruction::Log:
    case LbGpuInstruction::Lerp:
    case LbGpuInstruction::Smoothstep:
    case LbGpuInstruction::Dot:
    case LbGpuInstruction::Cross:
    case LbGpuInstruction::Distance:
    case LbGpuInstruction::Saturate:
    case LbGpuInstruction::GradientNoise3D:
    case LbGpuInstruction::Fbm:
    case LbGpuInstruction::Turbulence:
    case LbGpuInstruction::CurlNoise:
    case LbGpuInstruction::GreaterThan:
    case LbGpuInstruction::LessThan:
    case LbGpuInstruction::Ease:
    case LbGpuInstruction::DecomposeTransform:
    case LbGpuInstruction::FSin:
    case LbGpuInstruction::FCos:
    case LbGpuInstruction::FTan:
    case LbGpuInstruction::FExp:
    case LbGpuInstruction::FLog:
    case LbGpuInstruction::FAtan2:
    case LbGpuInstruction::FPow:
    case LbGpuInstruction::CurveLut:
    case LbGpuInstruction::EaseSpeeds:
    case LbGpuInstruction::Mad:
    case LbGpuInstruction::RandomInteger:
        return true;
    default:
        return false;
    }
}

} // namespace liberafx::gpu
