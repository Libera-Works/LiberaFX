#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaGpuEffectRuntime.h"

/// What the tests read of a playing GPU system. The runtime knows only the name of this struct (its friend); a read flushes the
/// render thread, and gives false or a report when there is nothing to read.
struct LIBERATESTS_API FLiberaGpuVerification
{
    // Replaces the captured scene depth (W7c) with `depth`: width x height linear view depths in Unreal units, row 0 at the top, seen by a camera
    // with this world-to-view matrix (column convention: x right, y up, z forward) and projection scales (negative: without perspective).
    static bool SetSceneDepth(ULiberaGpuEffectRuntime& runtime, const TArray<float>& depth, int32 width, int32 height,
        const FMatrix& worldToView, float p00, float p11);
    // The first `count` particles of the live buffer, with every row whatever the program stores (read them with liberafx::gpu::readGpuParticle).
    static bool ReadParticles(ULiberaGpuEffectRuntime& runtime, int32 count, TArray<uint8>& bytes, FString& report);
    // #296: the pool, chunk and slot this system's particles live in (all -1 when it has none).
    static bool ReadPoolSlot(ULiberaGpuEffectRuntime& runtime, FIntVector& place);
    // #296: the steps this system was given (game thread) and the steps recorded for it (render thread).
    static void ReadStepCounts(ULiberaGpuEffectRuntime& runtime, uint32& given, uint32& recorded);
    // #455: the next read-backs of all fluids come back empty.
    static void LoseFluidReadbacks(int32 count);
    // The seconds that this fluid has simulated, -1 without one.
    static double ReadFluidTime(ULiberaGpuEffectRuntime& runtime);
    // #299: whether a Field collects this fluid's grid (its readback runs) and the readbacks still in flight.
    static void ReadFluidFieldState(ULiberaGpuEffectRuntime& runtime, uint32& readers, int32& grids, int32& pending);
    // #212: the 16 SpawnState words (LbGpuEventSpawn.h) of a program that spawns per GPU event.
    static bool ReadSpawnState(ULiberaGpuEffectRuntime& runtime, TArray<uint32>& words, FString& report);
    static int32 TopologyCount(ULiberaGpuEffectRuntime& runtime);
    // W6-2: topology `index`'s counters (points, segments; 4..7 the draw arguments) and its first `pointCount` built points
    // (3 float4 each: position + width, color, u / along / strip).
    static bool ReadTopology(ULiberaGpuEffectRuntime& runtime, int32 index, int32 pointCount, TArray<uint32>& counters,
        TArray<FVector4f>& points, FString& report);
    // Whether some of the first 32 particles live and every value of those is finite.
    static bool VerifyGpuSmoke(ULiberaGpuEffectRuntime& runtime, FString& report);
    // The Published buffer: cells x 2 float4 (velocity + density, then temperature, smoke, water fraction).
    static bool ReadFluid3D(ULiberaGpuEffectRuntime& runtime, TArray<FVector4f>& published, FIntVector& grid, FString& report);
    // The Velocity and Dye cell buffers (index x + W * y).
    static bool ReadFluid2D(ULiberaGpuEffectRuntime& runtime, TArray<FVector4f>& velocity, TArray<FVector4f>& dye, FIntPoint& grid, FString& report);
    // #140: records publish `index`'s snapshot from the current buffers (no readback), then copies its region and the inputs it read: the
    // particles (capacity, with every row), or the topology's points (point capacity x 12 floats), segments (point capacity words) and
    // the 8 shared counters.
    static bool ReadPointSetPublish(ULiberaGpuEffectRuntime& runtime, int32 index, TArray<uint32>& region, TArray<uint8>& particles,
        TArray<FVector4f>& points, TArray<uint32>& segments, TArray<uint32>& counters, FString& report);
    // #250: the previous-step copy and the particles drawn (the blend of the copy and the live buffer while blended, else the live
    // buffer), the first `count` particles of each, with every row.
    static bool ReadRenderBlend(ULiberaGpuEffectRuntime& runtime, int32 count, TArray<uint8>& previous, TArray<uint8>& drawn,
        bool& blended, FString& report);
    // How often a Field took points (W6-3) or a fluid's grid, and the greatest speed in the newest grid.
    static int32 FieldPointDeliveries(const ULiberaGpuEffectRuntime& runtime) { return runtime.FieldPointDeliveries; }
    static int32 FluidFieldDeliveries(const ULiberaGpuEffectRuntime& runtime) { return runtime.FluidFieldDeliveries; }
    static float LastFluidFieldSpeed(const ULiberaGpuEffectRuntime& runtime) { return runtime.LastFluidFieldSpeed; }
    // From the simulation's space to the host, relative to the emitter.
    static const FMatrix44f& DrawTransform(const ULiberaGpuEffectRuntime& runtime) { return runtime.DrawTransform; }
    static TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>& State(ULiberaGpuEffectRuntime& runtime) { return runtime.State; }
};
#endif
