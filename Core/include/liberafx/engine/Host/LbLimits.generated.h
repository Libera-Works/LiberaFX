// Generated from Editor/Assets/Limits/Limits.json by Tools/Write-LimitsHeader.py. DO NOT EDIT.
#pragma once

#include <cstdint>

namespace liberafx::limits {

enum class LimitClass : std::uint8_t { Temporary = 0, Guard = 1, Constraint = 2 };

struct LimitEntry final {
    const char* id;
    LimitClass limitClass;
    const char* title;
    const char* value;
};

struct CounterEntry final {
    const char* id;
    const char* kind;   // drop, truncation or skip
    const char* limit;  // a LimitEntry id, empty when no limit causes it
    const char* title;
    bool engine;        // reported by the engine glue (SpawnableHost::addEngineCount)
};

inline constexpr std::uint32_t kLbLimitCount = 48;
inline constexpr LimitEntry kLbLimits[kLbLimitCount] = {
    {"cpu-particle-capacity", LimitClass::Constraint, "CPU particle capacity", "Capacity of each CPU Particle system (set on the node)"},
    {"cpu-particle-signal-queue", LimitClass::Constraint, "CPU particle signal queue", "The system's signal queue capacity"},
    {"field-max-sources", LimitClass::Constraint, "Field source budget", "Max Sources of the Field (at most 8 fluids a Field)"},
    {"particle-field-points", LimitClass::Constraint, "Particle Field particles", "65536 particles per Particle Field"},
    {"gpu-point-set-points", LimitClass::Constraint, "GPU Point Set source size", "65536 points and 65536 segments per GPU Particle Points or Topology Points"},
    {"event-points-per-frame", LimitClass::Constraint, "Event Points per frame", "4096 events per CPU particle system or constrained Point Set each frame"},
    {"event-names", LimitClass::Constraint, "Event names of a particle system", "8 names per CPU or GPU particle system"},
    {"game-signal-values-per-frame", LimitClass::Constraint, "Signal firings with a value per frame", "256 firings of signals with a value per effect each frame by default (root and instance signals together); the platform profile's signalValuesPerFrame sets 1 to 65536"},
    {"signal-properties-per-effect", LimitClass::Constraint, "Output Properties with unread Output Signals", "65536 numbers (512 KiB) per effect, 1048576 (8 MiB) per Global Game I/O store"},
    {"global-signals-waiting", LimitClass::Constraint, "Global Game I/O Signals that wait for a world or an effect", "1024 for each world and each effect, the newest"},
    {"group-instances", LimitClass::Constraint, "Running instances per Spawnable Group", "4096, all instances of the group in one effect together; Max Active Per Template of the component or maxActivePerTemplate of the platform profile sets a lower one"},
    {"group-memory", LimitClass::Constraint, "Memory for the instances of a Spawnable Group", "4 MiB per group by default (usually 1 to 3 KiB per instance, its particles not counted); the component or memoryPerTemplateKiB of the platform profile sets it"},
    {"vertex-animation-size", LimitClass::Constraint, "Vertex Animation size", "8192 rows of 1024 texels, 4096 frames, 262144 vertices, 1048576 triangles, 65536 pieces"},
    {"field-grid-cells", LimitClass::Constraint, "Field grid size", "64 cells along an axis, 32768 cells in all"},
    {"sdf-grid-cells", LimitClass::Constraint, "Distance grids of an SDF Field", "256 cells along an axis, 262144 cells in all shapes of the Field"},
    {"fields-per-effect", LimitClass::Constraint, "Fields per effect", "256 Fields (World and Local together)"},
    {"constraint-shapes", LimitClass::Constraint, "Constraint Shapes", "8 Constraint Shapes per Constraint"},
    {"fluid-memory-cap", LimitClass::Constraint, "Fluid memory cap", "fluidMemoryMiB of the platform profile"},
    {"fluid-light-grid-cells", LimitClass::Constraint, "Fluid 3D light grid", "64 cells along an axis, 32768 cells in all (at most 512 KiB)"},
    {"gpu-particle-capacity", LimitClass::Constraint, "GPU particle capacity", "Capacity of each GPU Particle system (bytes and 32-bit addressing)"},
    {"gpu-particle-stride", LimitClass::Constraint, "Bytes of one GPU particle", "512 bytes per particle"},
    {"gpu-registers", LimitClass::Constraint, "GPU interpreter registers", "512 register words per kernel"},
    {"gpu-texture-slots", LimitClass::Constraint, "Textures per GPU Particle", "4 texture reads per GPU Particle (Spawn and Update together)"},
    {"unreal-srv-64", LimitClass::Constraint, "Unreal shader resource views", "64 SRVs per shader stage (SM5)"},
    {"unity-d3d11-uav-8", LimitClass::Constraint, "Unity D3D11 unordered access views", "8 UAVs per compute kernel on D3D11"},
    {"generated-draw-bindings", LimitClass::Constraint, "Generated draw textures per scope", "64 generated draw texture bindings per scope"},
    {"gpu-work-budget", LimitClass::Temporary, "GPU work budget", "256 MiB per GPU program"},
    {"effect-gpu-memory", LimitClass::Constraint, "Graphics memory of one effect", "512 MiB for all live scopes of one effect"},
    {"render-scope-draws", LimitClass::Temporary, "Draws per render scope", "128 draws"},
    {"gpu-programs-per-scope", LimitClass::Temporary, "GPU programs per scope", "16 GPU programs"},
    {"gpu-ribbon-draws", LimitClass::Temporary, "Ribbon renderers per GPU Particle", "8 Ribbon renderers"},
    {"gpu-interpolated-points", LimitClass::Constraint, "Interpolated points of a GPU ribbon", "1,048,576 points of one GPU ribbon after Interpolate"},
    {"gpu-ribbon-mesh", LimitClass::Constraint, "Quads of a GPU ribbon drawn as a mesh", "65,536 quads (25 MB)"},
    {"procedural-texture-size", LimitClass::Constraint, "Procedural Texture size", "8,192 pixels a side (512 MiB of graphics memory)"},
    {"pixel-program-rows", LimitClass::Constraint, "Picture program size", "65,536 rows (1 MiB), about 32,000 steps"},
    {"repeated-picture", LimitClass::Constraint, "Repeat in a Procedural Texture", "256 cells a side, 100,000 steps, 64 pictures"},
    {"material-textures", LimitClass::Constraint, "Textures per Procedural Material", "12 different textures"},
    {"picture-line-pieces", LimitClass::Constraint, "Lines of a Distance to Lines node", "4,096 pieces"},
    {"procedural-model-size", LimitClass::Constraint, "Size of a Procedural Model", "65,536 vertices and 131,072 triangles, or 16,384 and 32,768 when it changes while playing; 32 MiB of memory"},
    {"procedural-resources", LimitClass::Temporary, "Procedural resources per scope", "64 procedural resources"},
    {"composite-field-steps", LimitClass::Temporary, "Composite Field chain", "8 chained Composites"},
    {"render-config-size", LimitClass::Temporary, "Render configuration size", "4 MiB per scope"},
    {"package-size", LimitClass::Constraint, "Package size", "512 MiB per effect"},
    {"live-preview-size", LimitClass::Constraint, "Live preview size", "128 MiB per effect"},
    {"gpu-particle-counts", LimitClass::Guard, "GPU particle live count", "Not read back"},
    {"gpu-time-per-effect", LimitClass::Guard, "GPU time per effect", "Engine-wide only"},
    {"rule-graph-tier", LimitClass::Guard, "Quality tier in rule graphs", "Reads High"},
    {"godot-camera-view-layers", LimitClass::Constraint, "Godot cameras per camera-dependent draw", "8 cameras by default: the reserved LOD view layers (libera_fx/lod/first_view_layer 13, libera_fx/lod/view_layer_count 8; at most 20)"},
};

inline constexpr std::uint32_t kLbCounterCount = 14;
inline constexpr CounterEntry kLbCounters[kLbCounterCount] = {
    {"cpuSpawns", "drop", "cpu-particle-capacity", "CPU spawns dropped (capacity)", false},
    {"cpuEvents", "drop", "event-points-per-frame", "Event Points dropped (per frame)", false},
    {"cpuSignals", "drop", "cpu-particle-signal-queue", "CPU particle signals dropped (queue)", false},
    {"fieldTruncations", "truncation", "field-max-sources", "Field frames truncated (Max Sources)", false},
    {"particleFieldTruncations", "truncation", "particle-field-points", "Particle Field frames truncated (65536)", false},
    {"fluidDrops", "drop", "fluid-memory-cap", "Fluids not run (memory cap)", true},
    {"visibilitySkips", "skip", "", "Render data builds skipped (not visible)", true},
    {"qualityStopSpawns", "skip", "", "Spawns dropped (Spawnable Group stopped at the quality tier)", false},
    {"signalValueRejects", "drop", "game-signal-values-per-frame", "Signal firings with a value rejected (per-frame limit)", false},
    {"groupInstanceRejects", "drop", "group-instances", "Spawns left out (instances of a Spawnable Group)", false},
    {"groupMemoryRejects", "drop", "group-memory", "Spawns left out (memory of a Spawnable Group)", false},
    {"signalPropertyDrops", "drop", "signal-properties-per-effect", "Output Signals without their Output Properties (too many unread)", false},
    {"rendererMissing", "skip", "", "Draws without a registered renderer", true},
    {"gpuEventSpawns", "drop", "gpu-particle-capacity", "GPU particles of Event Points not born (capacity)", true},
};

} // namespace liberafx::limits
