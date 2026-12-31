// Generated from Core/Shared/PostProcess/Modules.json by Tools/Write-PostProcessModules.py. DO NOT EDIT.
#pragma once

#include <cstddef>
#include <cstdint>

namespace liberafx::post_process
{
enum class Module : std::uint32_t
{
    Distortion = 1,
    RadialBlur = 2,
    ChromaticAberration = 3,
    Negative = 4,
    Vignette = 5,
    Flash = 6,
};
inline constexpr std::uint32_t kLbModules = 6;
inline constexpr std::size_t kLbModuleValues = 8;

enum class PropertyType : std::uint8_t { Float, Bool, Color, WorldPosition };
enum class Combine : std::uint8_t { Max, Sum, Average };

// An Output Property that belongs to a module: its values begin at `first` in the module's entry.
struct ModuleProperty final
{
    const char *name;
    Module module;
    PropertyType type;
    Combine combine;
    std::uint8_t first, count; // in the entry
    std::uint8_t width;        // of the Output Property
    float low, high;
};

inline constexpr std::size_t kLbModuleProperties = 6;
inline constexpr ModuleProperty kLbModulePropertyTable[kLbModuleProperties] = {
    {"PostProcess.RadialBlur.Strength", Module::RadialBlur, PropertyType::Float, Combine::Max, 0, 1, 1, 0.0f, 1.0f},
    {"PostProcess.RadialBlur.Center", Module::RadialBlur, PropertyType::WorldPosition, Combine::Average, 1, 2, 3, 0.0f, 1.0f},
    {"PostProcess.ChromaticAberration.Strength", Module::ChromaticAberration, PropertyType::Float, Combine::Max, 0, 1, 1, 0.0f, 0.05f},
    {"PostProcess.Negative.Strength", Module::Negative, PropertyType::Float, Combine::Max, 0, 1, 1, 0.0f, 1.0f},
    {"PostProcess.Vignette.Strength", Module::Vignette, PropertyType::Float, Combine::Max, 0, 1, 1, 0.0f, 1.0f},
    {"PostProcess.Flash.Color", Module::Flash, PropertyType::Color, Combine::Sum, 0, 3, 4, 0.0f, 64.0f},
};

// The values of each place of the radial blur (LbRadialBlur.h). They are not in the module's entry.
enum class PointValue : std::uint8_t { Reach, Falloff, Length, Spin, InnerRadius, Softness, Opacity, DepthTest, DepthMargin, AtScreenCenter };
struct PointProperty final { const char *name; PropertyType type; float low, high, without; };
inline constexpr std::size_t kLbPointValues = 10;
inline constexpr PointProperty kLbPointPropertyTable[kLbPointValues] = {
    {"PostProcess.RadialBlur.Reach", PropertyType::Float, 0.0f, 1000000.0f, 0.0f},
    {"PostProcess.RadialBlur.Falloff", PropertyType::Float, 0.25f, 8.0f, 1.0f},
    {"PostProcess.RadialBlur.Length", PropertyType::Float, -1.0f, 1.0f, 0.25f},
    {"PostProcess.RadialBlur.Spin", PropertyType::Float, -45.0f, 45.0f, 0.0f},
    {"PostProcess.RadialBlur.InnerRadius", PropertyType::Float, 0.0f, 1.0f, 0.0f},
    {"PostProcess.RadialBlur.Softness", PropertyType::Float, 0.05f, 1.0f, 0.5f},
    {"PostProcess.RadialBlur.Opacity", PropertyType::Float, 0.0f, 1.0f, 1.0f},
    {"PostProcess.RadialBlur.DepthTest", PropertyType::Bool, 0.0f, 1.0f, 1.0f},
    {"PostProcess.RadialBlur.DepthMargin", PropertyType::Float, 0.0f, 1000000.0f, 0.0f},
    {"PostProcess.RadialBlur.AtScreenCenter", PropertyType::Bool, 0.0f, 1.0f, 0.0f},
};

// The values about the whole effect.
enum class EffectValue : std::uint8_t { Weight, FalloffStart, FalloffEnd, FadeOffScreen, Priority, Override };
struct EffectProperty final { const char *name; PropertyType type; double without; };
inline constexpr std::size_t kLbEffectProperties = 6;
inline constexpr EffectProperty kLbEffectPropertyTable[kLbEffectProperties] = {
    {"PostProcess.Weight", PropertyType::Float, 1.0},
    {"PostProcess.FalloffStart", PropertyType::Float, 0.0},
    {"PostProcess.FalloffEnd", PropertyType::Float, 0.0},
    {"PostProcess.FadeOffScreen", PropertyType::Bool, 0.0},
    {"PostProcess.Priority", PropertyType::Float, 0.0},
    {"PostProcess.Override", PropertyType::Bool, 0.0},
};
} // namespace liberafx::post_process
