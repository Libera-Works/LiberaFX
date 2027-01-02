// Generated from Core/include/liberafx by Tools/Write-CSharpDeclarations.py. DO NOT EDIT.
// The C headers say what each function does. Nothing here belongs to an engine: an own engine in C# takes the file as it is.
// It needs AllowUnsafeBlocks and C# 9. LIBERA_NATIVE_INTERNAL: the library is linked into the program (iOS).
#if UNITY_IOS && !UNITY_EDITOR
#define LIBERA_NATIVE_INTERNAL
#endif
#pragma warning disable CS0169, CS0649 // members that only the library reads or writes
using System;
using System.Runtime.InteropServices;
#if UNITY_5_3_OR_NEWER
using LiberaFx.Unity;

// The enums are public: an engine hands them on to its game, and the scripts of Unity games know them by this namespace.
namespace LiberaFx.Unity
#else

namespace LiberaFx
#endif
{
    // liberafx/Base.h
    public enum NativeResult : int
    {
        Ok = 0,
        InvalidArgument = 1,
        InvalidBinary = 2,
        UnsupportedBinary = 3,
        InsufficientWork = 4,
        Busy = 5,
        QueueRejected = 6,
        NotReady = 7,
        NodeNotFound = 8,
        DivideByZero = 9,
        NonFinite = 10,
        InvalidValueType = 11,
        UnknownCustomNode = 12,
        InvalidHandle = 13,
        InstructionBudgetExceeded = 14,
        OutOfMemory = 15,
        InternalError = 16,
        CounterOverflow = 17,
        ArithmeticOverflow = 18,
    }

    public enum NativeValueType : int
    {
        None = 0,
        Float = 1,
        Int32 = 2,
        Vector2 = 3,
        Vector3 = 4,
        Vector4 = 5,
        Color = 6,
        Enum = 7,
        Matrix3x3 = 8,
        Matrix3x4 = 9,
        Matrix4x4 = 10,
        Unknown = 255,
    }

    // liberafx/Playback.h
    public enum NativeSpawnableScopeKind : int
    {
        Effect = 0,
        Instance = 1,
    }

    public enum NativeSpawnableHostEventKind : int
    {
        Spawn = 1,
        Stop = 2,
        Destroy = 3,
        Signal = 4,
        ForceTerminated = 5,
    }

    // liberafx/CustomNodes.h
    public enum NativeVmType : int
    {
        Float = 1,
        Float2 = 2,
        Float3 = 3,
        Float4 = 4,
        Int32 = 5,
        Matrix3x3 = 6,
        Matrix3x4 = 7,
        Matrix4x4 = 8,
    }

    // liberafx/renderer/Procedural.h
    public enum NativeProceduralShape : int
    {
        Ribbon = 0,
        Slash = 1,
        Spiral = 2,
        Wave = 3,
        Ring = 4,
        Arc = 5,
        Disk = 6,
        Torus = 7,
        Cylinder = 8,
        Cone = 9,
        Flare = 10,
        Sphere = 11,
        Hemisphere = 12,
        Capsule = 13,
        Plane = 14,
        Box = 15,
        Cross = 16,
        Spike = 17,
        Leaf = 18,
        Swirl = 19,
        FlameRing = 20,
        DoubleHelix = 21,
        Coil = 22,
        Knot = 23,
        EvenSphere = 24,
        EvenHemisphere = 25,
        RoundedBox = 26,
        Count = 27,
    }

    public enum NativeProceduralModifierKind : int
    {
        Twist = 0,
        Bend = 1,
        Taper = 2,
        Wave = 3,
        Swirl = 4,
        Noise = 5,
        Round = 6,
        Inflate = 7,
        Transform = 8,
        Mirror = 9,
        Array = 10,
        Subdivide = 11,
        Solidify = 12,
        Count = 13,
    }

    public enum NativeProceduralPivot : int
    {
        Center = 0,
        Base = 1,
        Tip = 2,
        Origin = 3,
        Custom = 4,
        Start = 5,
        End = 6,
        Vertex = 7,
    }
}

namespace LiberaFx
{
    // liberafx/Base.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeScopeClock
    {
        internal double age, effectAge, realEffectAge, realAge, frameDelta, normalizedAge;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeScopePause
    {
        internal double start;
        internal ulong picture;
        internal uint canPause, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeValue
    {
        internal double x, y, z, w;
        internal uint componentCount, reserved;
    }

    // liberafx/Math.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCoordinateBasis
    {
        internal int axisX, axisY, axisZ;
        internal double unitsPerMetre;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeMathDeterminismReport
    {
        internal ulong functions, operations, expectedFunctions, expectedOperations;
        internal uint contractionOff, matches;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCurveKey
    {
        internal double time, value, inSlope, outSlope, inWeight, outWeight;
        internal uint interpolation, reserved;
    }

    // liberafx/Collision.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSceneDepthImage
    {
        internal fixed double cameraTransform[16];
        internal double p00, p11;
        internal uint width, height;
        internal float* depth;
    }

    // liberafx/renderer/Draw.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePostProcessModule
    {
        internal uint module;
        internal int priority;
        internal uint mode;
        internal float weight;
        internal fixed float values[8];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRadialBlurPoint
    {
        internal float u, v, reach, strength, length, falloff, inner, softness, spin, opacity, depth;
        internal int priority;
        internal uint mode;
        internal fixed uint reserved[3];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRenderTargetSlot
    {
        internal uint structSize, blend, inUse, depthTest, usedChannels, format;
        internal fixed float clear[4];
        internal fixed byte name[68];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeMaterialParameterBlock
    {
        internal uint channel;
        internal int offset;
        internal fixed float value[4];
        internal uint use;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeMaterialParameterConstants
    {
        internal uint capacity, outputStride, blocks, @base;
        internal fixed uint info[4];
        internal fixed uint offsets[36];
        internal fixed float values[144];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeMaterialParameterPass
    {
        internal uint structSize, particles, outputStride, parts, partMajor, ordered;
        internal int colorOffset;
        internal fixed float effectToHost[9];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRendererValue
    {
        internal uint type, width;
        internal fixed double value[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRenderDescriptionInfo
    {
        internal uint structSize, drawCount, sortGroupCount;
        internal fixed int sortGroupGlobalOrder[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawInfo
    {
        internal uint structSize, kind;
        internal fixed byte nodeId[16];
        internal uint flags, targetKind, slotBlend, sortGroup;
        internal int globalOrder;
        internal uint order, boundsMode, reserved0;
        internal double boundsPadding;
        internal fixed double boundsCenter[3];
        internal fixed double boundsExtent[3];
        internal uint spriteAnimationVersion, spriteAnimationPartCount;
        internal fixed int renderSlots[6];
        internal double drawScale, textSize;
        internal float metaballIsoLevel, metaballVoxelSize;
        internal uint metaballMaxGridResolution, sortMode;
        internal fixed byte drawMatrixRows[64];
        internal fixed byte proceduralMaterial[16];
        internal fixed byte proceduralModel[16];
        internal double decalMaxAngle;
        internal uint sortMethod, sortResolution, viewDependent, reserved1;
        internal fixed byte rendererType[16];
        internal uint lightType, maxLights;
        internal fixed byte systemNodeId[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawInput
    {
        internal uint structSize, width, sourceComponent, hasSource, hasParameter, parameterVector;
        internal fixed byte source[16];
        internal fixed double defaults[4];
        internal int parameterSlot, parameterAssociation, parameterIndex, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawResource
    {
        internal uint structSize;
        internal int slot, association, index;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLodDraw
    {
        internal IntPtr levels;
        internal ulong instance;
        internal int entry;
        internal uint tier, featureLevel, fades;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeAdapterScope
    {
        internal uint kind, reserved;
        internal fixed byte container[16];
        internal ulong instance;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawVisibilityCounters
    {
        internal ulong built, skipped;
        internal uint unseenFrames, state;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawnBoxSeen
    {
        internal uint any, reserved;
        internal fixed double min[3];
        internal fixed double max[3];
        internal fixed double nearMin[3];
        internal fixed double nearMax[3];
    }

    // liberafx/Gpu.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuParticleLayout
    {
        internal uint structSize, particleStrideBytes, uniformBufferBytes, instructionBytes, kernelThreadsX, maxRegisterWords;
        internal uint maxParticlesPerPlayer, maxFlowSteps, discontinuityRow, discontinuityRowCount, fieldMappingRowCount, packetVersion;
        internal uint metadataVersion, attributeCount;
        internal fixed uint attributeTypes[9];
        internal uint uniformCount;
        internal fixed uint uniformByteOffsets[10];
        internal ulong maxWorkBytes;
        internal double maxSpawnRate;
        internal fixed byte packetMagic[4];
        internal uint reserved2;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuPayloadInfo
    {
        internal uint structSize, containerCount, programCount, fluid2DCount, fluid3DCount, generatedDrawBindingCount, sortGroupCount;
        internal fixed int sortGroupGlobalOrder[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuProgramInfo
    {
        internal uint structSize, flags;
        internal fixed byte nodeId[16];
        internal uint capacity, particleLayout;
        internal double spawnRate;
        internal fixed byte spawnRateSource[16];
        internal uint spawnRateComponent, sceneDepthStages, rendererCount, topologyDrawCount, particleFieldCount, fieldSourceTagCount;
        internal uint fieldSourceSlots, batchFallback;
        internal double fieldSourceCell;
        internal fixed byte drawMatrixRows[64];
        internal fixed byte emitterMatrixRows[64];
        internal fixed byte discontinuityRows[96];
        internal fixed byte burstCountNode[16];
        internal fixed byte burstValueNode[16];
        internal uint pointSetPublishCount, nodePackCount, eventSpawnSet, eventSpawnPerEvent, constraintCount;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuKernelInfo
    {
        internal uint structSize, instructions, registers, threadsX, dispatchGroupsX, packetBytes;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuRendererInfo
    {
        internal uint structSize, kind, flags, reserved0;
        internal double sizeScale;
        internal uint targetKind, slotBlend, sortGroup;
        internal int globalOrder;
        internal uint order, boundsMode;
        internal double boundsPadding;
        internal fixed double boundsCenter[3];
        internal fixed double boundsExtent[3];
        internal uint renderStride, renderInstructions, renderRegisters;
        internal fixed int renderSlots[6];
        internal uint metaballMaxGridResolution;
        internal double metaballIsoLevel, metaballVoxelSize;
        internal uint spriteAnimationVersion, spriteAnimationPartCount;
        internal fixed byte proceduralMaterial[16];
        internal fixed byte proceduralModel[16];
        internal uint materialCount, textureCount, inputCount, modelMaterialCount, modelTextureCount, modelInputCount, sortMode, reserved;
        internal double decalMaxAngle;
        internal uint sortMethod, sortResolution, viewDependent, reserved1, lightType, lightMaximum;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuTopologyInfo
    {
        internal uint structSize, rule, flags;
        internal fixed byte nodeId[16];
        internal uint trailPoints, subdivisions, maxNeighbors, metric, falloff, aggregate, passes, uvMode;
        internal float radius, maxDistance, blendWeight, filterLength, maxAge, maxSegment, tailWidth, tailAlpha, minDistance, width;
        internal float sizeScale, maxLength;
        internal fixed float uv[4];
        internal fixed float center[3];
        internal fixed float up[3];
        internal fixed float tint[4];
        internal uint customStride, customLinkTo, customWidth, customColor, customInstructions, customRegisters, customInputCount;
        internal uint renderInstructions, renderRegisters;
        internal fixed byte drawMatrixRows[64];
        internal fixed byte lookNodes[32];
        internal uint targetKind, slotBlend, sortGroup;
        internal int globalOrder;
        internal uint order, boundsMode;
        internal double boundsPadding;
        internal fixed double boundsCenter[3];
        internal fixed double boundsExtent[3];
        internal fixed byte proceduralMaterial[16];
        internal uint materialCount, textureCount, inputCount, surfaceVertices, viewDependent;
        internal float exposureCompensation;
        internal uint curve, renderStride, constraint, group;
        internal int surfaceSet;
        internal uint valueRows;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuParticleField
    {
        internal uint structSize, field, channel, customOffset, customWidth;
        internal fixed uint dims[3];
        internal fixed double boxMin[3];
        internal double cell;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFluidForce
    {
        internal uint kind;
        internal float x, y, z, strength, frequency;
        internal uint seed, octaves, inputA, inputB;
        internal float roughness, animationSpeed;
        internal uint eachPlay;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFluid2DSettings
    {
        internal uint structSize, version, width, height, pressureIterations, maximumSubsteps, sourceEnabled, sourceSetsSpeed, model;
        internal float domainWidth, domainHeight, maximumStep, velocityDissipation, densityDissipation, sourceX, sourceY, sourceRadius;
        internal float sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy, vorticity, gravity, initialWaterDepth, maximumWaterSpeed;
        internal float fuelBurnRate, ignitionTemperature, heatYield, coolingRate, sourceTemperature, colorR, colorG, colorB, colorA;
        internal float exposureCompensation, fieldDepth, sourceRing, drainX, drainY, drainRadius, drainStrength;
        internal uint forceCount;
        internal int pushedBy;
        internal uint stepOrder, inLoop;
        internal NativeGpuFluidForce forces0, forces1, forces2, forces3, forces4, forces5, forces6, forces7;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid3DLight
    {
        internal uint source, coarse;
        internal float directionX, directionY, directionZ, colorR, colorG, colorB, strength, ambientR, ambientG, ambientB, shadowStrength;
        internal float shadowR, shadowG, shadowB, through, smokeR, smokeG, smokeB, fireStrength, fireReach;
        internal uint effectLights;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFluid3DSettings
    {
        internal uint structSize, version, model, width, height, depth, pressureIterations, maximumSubsteps, sourceEnabled;
        internal uint sourceSetsSpeed, marchSteps;
        internal float domainWidth, domainHeight, domainDepth, maximumStep, velocityDissipation, densityDissipation, buoyancy, vorticity;
        internal float sourceX, sourceY, sourceZ, sourceRadius, sourceAmount, sourceVelocityX, sourceVelocityY, sourceVelocityZ;
        internal float fuelBurnRate, ignitionTemperature, heatYield, coolingRate, sourceTemperature, gravity, initialWaterLevel;
        internal float maximumWaterSpeed, colorR, colorG, colorB, colorA, absorption, emission, foam, publishThreshold;
        internal float exposureCompensation;
        internal uint forceCount;
        internal int pushedBy;
        internal uint stepOrder, inLoop;
        internal NativeGpuFluidForce forces0, forces1, forces2, forces3, forces4, forces5, forces6, forces7;
        internal NativeFluid3DLight light;
        internal float sourceSeconds;
        internal int filledBy;
        internal float fillAmount, fillErosion, fillErosionSize;
        internal uint still;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFluidInfo
    {
        internal uint structSize, flags;
        internal fixed byte nodeId[16];
        internal double sizeScale;
        internal fixed byte drawMatrixRows[64];
        internal uint fieldTagCount, fieldFactor;
        internal fixed uint fieldDims[3];
        internal uint fieldSourceTagCount, fieldSourceSlots, reserved0;
        internal fixed double fieldBoxMin[3];
        internal fixed double fieldBoxSize[3];
        internal double fieldSourceCell;
        internal fixed double fieldGpuBoxMin[3];
        internal fixed double fieldGpuBoxSize[3];
        internal fixed uint fieldGpuDims[3];
        internal uint surfaceEventCount;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuGeneratedDrawBinding
    {
        internal uint structSize;
        internal fixed byte nodeId[16];
        internal fixed byte producer[16];
        internal int slot, association, index;
        internal uint output;
    }

    // liberafx/Constraints.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuConstraints
    {
        internal uint structSize, iterations, substeps;
        internal float compliance, bendCompliance, damping, breakStretch, collideRadius, collideFriction, tetherLength;
        internal uint shapeCount;
        internal fixed float shapes[64];
        internal uint idOffset, prevOffset, linkOffset, restOffset, invMassOffset, restScaleOffset, tensionOffset;
        internal uint scratchFloat4PerParticle, linkWordsPerParticle;
    }

    // liberafx/Package.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeAssetOverrideInfo
    {
        internal uint structSize, reserved;
        internal fixed byte assetId[16];
        internal ulong byteCount, revision;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate uint NativeHasAsset(IntPtr user, uint kind, byte* path, ulong pathLength);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePackageInfo
    {
        internal uint structSize, packageVersion, templateCount, gameIoPortCount, flags, targetEngineLength;
        internal fixed byte targetEngine[68];
        internal fixed byte assetId[16];
        internal uint dependencyCount, softLibraryCount, missingLibraryCount;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePackageDependency
    {
        internal uint structSize;
        internal byte kind, strength, category, reserved;
        internal fixed byte id[16];
        internal uint nameLength;
        internal fixed byte name[516];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePackageGameIoPort
    {
        internal uint structSize;
        internal byte kind, width, flags, reserved;
        internal fixed double initial[16];
        internal uint nameLength;
        internal fixed byte name[132];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLibraryInfo
    {
        internal uint structSize;
        internal byte kind, pointKind;
        internal fixed byte reserved[2];
        internal fixed byte id[16];
        internal fixed byte key[16];
        internal ulong revision;
        internal uint nameLength;
        internal fixed byte name[1028];
        internal uint outputLength;
        internal fixed byte output[1028];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLibrarySlot
    {
        internal uint structSize;
        internal byte pointKind;
        internal fixed byte reserved[3];
        internal fixed byte id[16];
        internal fixed byte key[16];
        internal uint nameLength;
        internal fixed byte name[1028];
        internal uint outputLength;
        internal fixed byte output[1028];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLibraryColumn
    {
        internal uint structSize;
        internal byte width;
        internal fixed byte reserved[3];
        internal uint nameLength;
        internal fixed byte name[68];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeBundleEntry
    {
        internal uint structSize;
        internal byte kind;
        internal fixed byte reserved[3];
        internal uint slot, nameLength;
        internal fixed byte name[1028];
        internal ulong offset, byteCount;
    }

    // liberafx/Playback.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSpawnableHostPoolOptions
    {
        internal uint capacity, preparationWorkers, eventCapacity, instructionBudget, maxActivePerTemplate, reserved;
        internal ulong memoryBudgetBytesPerTemplate;
        internal uint maximumCapacity, growthChunk;
        internal ulong memoryBudgetBytes;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSpawnableHostPoolStats
    {
        internal uint capacity, active, available, preparationWorkers, maximumCapacity, growths, exhausted, preparing;
        internal ulong bytesPerHost, reservedBytes, memoryBudgetBytes;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeEffectFrame
    {
        internal ulong host;
        internal double time, delta;
        internal NativeResult result;
        internal uint flags;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeEffectTimeSnapshot
    {
        internal double realTime, effectTime, realDelta, effectDelta, timeScale;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSpawnableBinding
    {
        internal fixed byte containerId[16];
        internal fixed byte signalTypeId[16];
        internal ulong pool;
        internal uint inputCount, reserved;
        internal fixed byte widths[4];
        internal fixed byte colors[4];
        internal fixed byte templateNodeIds[64];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSpawnableHostEvent
    {
        internal uint kind, reserved;
        internal fixed byte containerId[16];
        internal ulong instanceId;
        internal double time;
        internal ulong seed;
        internal fixed byte signalNodeId[16];
        internal ulong parentInstanceId;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFixedStepInfo
    {
        internal double stepSeconds, alpha, droppedSeconds;
        internal uint stepsLastAdvance, maxSteps;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuStep
    {
        internal double time, delta, emissionSeconds;
        internal int runs, emissionOpen, fluids;
        internal uint reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeBoundLibrary
    {
        internal byte* bytes;
        internal ulong byteCount;
        internal fixed byte key[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSpawnableHostOptions
    {
        internal uint structSize, maxActivePerTemplate;
        internal ulong memoryBudgetBytesPerTemplate;
        internal uint eventCapacity, instructionBudget, cpuParticleBatching, topologyBackend, lanes, rehearsal;
        internal IntPtr parallelFor, parallelForUser;
        internal ulong workerThreads;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePreparedCacheStats
    {
        internal uint structSize, pools;
        internal ulong hosts, active, available, preparing, growths, exhausted, reservedBytes, memoryBudgetBytes, trimmed, peakHosts;
        internal ulong peakActive;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeParallelTask(IntPtr context, uint index);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeParallelFor(IntPtr user, uint count, IntPtr task, IntPtr context);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate int NativeRunInBackground(IntPtr user, IntPtr task, IntPtr context);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeThreads
    {
        internal uint structSize, lanes;
        internal IntPtr parallelFor; // NativeParallelFor
        internal IntPtr parallelForUser;
        internal ulong workerThreads;
        internal IntPtr runInBackground; // NativeRunInBackground
        internal IntPtr backgroundUser;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeEffectWorldOptions
    {
        internal uint structSize, maximumEffects, lanes, minimumParallelWorkSet;
        internal ulong minimumParallelWork;
        internal IntPtr parallelFor; // NativeParallelFor
        internal IntPtr parallelForUser;
        internal ulong workerThreads;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeEffectWorldStats
    {
        internal uint structSize, reserved;
        internal ulong maximumEffects, workers, lastEffects, lastExecutingLanes, lastParallelEffects, lastBigEffects, lastOwnerEffects;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeBudgetReport
    {
        internal uint state, reason;
        internal int priority;
        internal uint reserved;
        internal double distance, since;
        internal ulong serial;
        internal fixed ulong costs[3];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeBudgetUsage
    {
        internal fixed ulong used[3];
        internal fixed ulong limits[3];
        internal uint hidden, stopped;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeBudgetGroupUsage
    {
        internal fixed byte name[72];
        internal fixed ulong used[3];
        internal fixed ulong limits[3];
        internal uint hidden, stopped;
    }

    // liberafx/CustomNodes.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeValueSlot
    {
        internal byte type, isColor;
        internal ushort words;
        internal uint offset;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCustomNodeInvocation
    {
        internal uint structSize, inputCount, outputCount, constantCount;
        internal NativeValueSlot* inputSlots, outputSlots;
        internal float* inputs, outputs, constants;
        internal IntPtr state;
        internal ulong stateBytes;
        internal IntPtr context;
        internal double time, effectTime, frameDelta, realEffectTime, realInstanceAge, realFrameDelta;
        internal uint hasTimeContext, qualityTier;
        internal uint* pointSetCounts;
        internal uint pointSetCountSize, selectedBranch, deferSignal;
        internal double delaySeconds;
        internal uint forceScope, enterPhase;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate int NativeCustomNodeFunction(ref NativeCustomNodeInvocation inOutInvocation);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate int NativeCustomNodeBatchFunction(ref NativeCustomNodeInvocation inOutInvocation, ulong count, float** inputColumns, float** outputColumns);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate int NativeCustomNodeInitialize(IntPtr state, ulong stateBytes, IntPtr context);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeCustomNodeCleanup(IntPtr state, ulong stateBytes, IntPtr context);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCustomNodeDescriptor
    {
        internal uint structSize, abiVersion;
        internal fixed byte typeId[16];
        internal uint execution, inputCount, outputCount, branchCount;
        internal fixed byte inputTypes[16];
        internal fixed byte inputIsColor[16];
        internal fixed byte outputTypes[8];
        internal fixed byte outputIsColor[8];
        internal uint stateAlignment, reserved0;
        internal ulong stateBytes;
        internal IntPtr function; // NativeCustomNodeFunction
        internal IntPtr functionBatch; // NativeCustomNodeBatchFunction
        internal IntPtr initialize; // NativeCustomNodeInitialize
        internal IntPtr cleanup; // NativeCustomNodeCleanup
        internal IntPtr context;
        internal uint reusable, workerSafe, parallelPreparation, reserved;
    }

    // liberafx/GameIo.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSpawnableSignalInputBinding
    {
        internal fixed byte containerId[16];
        internal fixed byte signalTypeId[16];
        internal ulong pool;
        internal fixed byte proxyNodeId[16];
        internal fixed byte signalNodeId[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGameIoEvent
    {
        internal fixed byte containerId[16];
        internal ulong instanceId;
        internal uint portIndex;
        internal byte kind, width, isColor, reserved;
        internal fixed double values[16];
        internal fixed double position[3];
        internal uint properties, reserved2;
        internal ulong effectId, instanceNumber;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFrameInputSettings
    {
        internal uint structSize, detectReattach, cameraCutDiscontinuity, reserved;
        internal double cameraCutDistance, teleportDistance;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCameraSample
    {
        internal uint structSize, valid, engineCut, reserved;
        internal ulong camera;
        internal fixed double transform[16];
        internal fixed double projection[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSceneLight
    {
        internal uint known;
        internal fixed float towards[3];
        internal fixed float sun[3];
        internal fixed float ambient[3];
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate int NativeDrainEvents(IntPtr user);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTagContainer
    {
        internal byte** tags;
        internal uint count;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeInstanceOptions
    {
        internal uint size;
        internal NativeTagContainer gameTags;
        internal uint flags, seed;
        internal double timeScale;
        internal int budgetPriority;
        internal uint reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTagQuery
    {
        internal NativeTagContainer tags;
        internal uint matchAll;
        internal NativeTagContainer exclude;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGameTagResult
    {
        internal uint matched, killed, signalled;
    }

    // liberafx/Particles.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCpuParticleSnapshot
    {
        internal ulong id;
        internal fixed float position[3];
        internal fixed float color[4];
        internal fixed float size[2];
        internal float random;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCpuParticleTiming
    {
        internal double age, life;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCpuParticlePlace
    {
        internal uint slot, mark;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCpuParticlePlaceEntry
    {
        internal uint before, now, mark, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCpuParticlePlaceMember
    {
        internal ulong frame;
        internal uint salt;
        internal fixed uint tables[2];
        internal fixed uint first[2];
        internal uint reserved;
    }

    // liberafx/Fields.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeExternalFieldShape
    {
        internal uint type, reserved;
        internal fixed double center[3];
        internal fixed double axes[9];
        internal fixed double extent[3];
        internal fixed double velocity[3];
        internal double strength;
        internal fixed double channels[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFieldQueryResult
    {
        internal double influence, inside, distance, count;
        internal fixed double direction[3];
        internal fixed double nearest[3];
        internal fixed double force[3];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFieldPhysicsEvent
    {
        internal fixed double position[3];
        internal fixed double direction[3];
        internal double radius, strength;
        internal uint forceMode, impulse;
        internal double speed;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid2DForceNode
    {
        internal uint kind;
        internal float x, y, strength, frequency;
        internal uint seed, octaves, inputA, inputB;
        internal float roughness, animationSpeed;
        internal uint eachPlay;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid2DSettings
    {
        internal uint structSize, version, width, height;
        internal float domainWidth, domainHeight;
        internal uint pressureIterations;
        internal float maximumStep;
        internal uint maximumSubsteps;
        internal float velocityDissipation, densityDissipation;
        internal byte sourceEnabled, sourceSetsSpeed;
        internal fixed byte reserved0[2];
        internal float sourceX, sourceY, sourceRadius, sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy, vorticity;
        internal uint model;
        internal float gravity, initialWaterDepth, maximumWaterSpeed, fuelBurnRate, ignitionTemperature, heatYield, coolingRate;
        internal float sourceTemperature;
        internal uint forceCount;
        internal NativeFluid2DForceNode forces0, forces1, forces2, forces3, forces4, forces5, forces6, forces7;
        internal int pushedBy;
        internal uint stepOrder, inLoop;
        internal float colorR, colorG, colorB, colorA, exposureCompensation, fieldDepth, sourceRing, drainX, drainY, drainRadius;
        internal float drainStrength;
        internal uint instanceSeed;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid3DForceNode
    {
        internal uint kind;
        internal float x, y, z, strength, frequency;
        internal uint seed, octaves, inputA, inputB;
        internal float roughness, animationSpeed;
        internal uint eachPlay;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid3DSettings
    {
        internal uint structSize, version, model, width, height, depth;
        internal float domainWidth, domainHeight, domainDepth;
        internal uint pressureIterations;
        internal float maximumStep;
        internal uint maximumSubsteps;
        internal float velocityDissipation, densityDissipation, buoyancy, vorticity;
        internal byte sourceEnabled, sourceSetsSpeed;
        internal fixed byte reserved0[2];
        internal float sourceX, sourceY, sourceZ, sourceRadius, sourceAmount, sourceVelocityX, sourceVelocityY, sourceVelocityZ;
        internal float fuelBurnRate, ignitionTemperature, heatYield, coolingRate, sourceTemperature, gravity, initialWaterLevel;
        internal float maximumWaterSpeed, colorR, colorG, colorB, colorA, absorption;
        internal uint marchSteps;
        internal float emission, foam, publishThreshold, exposureCompensation;
        internal uint forceCount;
        internal NativeFluid3DForceNode forces0, forces1, forces2, forces3, forces4, forces5, forces6, forces7;
        internal int pushedBy;
        internal uint stepOrder, inLoop;
        internal NativeFluid3DLight light;
        internal float sourceSeconds;
        internal int filledBy;
        internal float fillAmount, fillErosion, fillErosionSize;
        internal uint still, instanceSeed;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid3DNodes
    {
        internal fixed float vectors[128];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeBoxLights
    {
        internal uint count;
        internal fixed float places[16];
        internal fixed float colors[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid3DLightPlan
    {
        internal uint structSize, version;
        internal fixed uint cells[3];
        internal uint embers, lights;
        internal fixed float grid[28];
        internal fixed float points[32];
        internal fixed float draw[20];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid3DDrawView
    {
        internal uint structSize, orthographic;
        internal fixed double domainToHost[16];
        internal fixed double eye[3];
        internal fixed double forward[3];
        internal fixed uint cells[3];
        internal uint reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluid3DDraw
    {
        internal uint structSize, visible;
        internal fixed float camera[4];
        internal fixed float grid[4];
        internal fixed float domain[4];
        internal fixed float color[4];
        internal fixed float look[4];
        internal fixed float light[4];
        internal fixed float forward[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluidFieldGrid
    {
        internal uint structSize, factor;
        internal fixed uint dims[3];
        internal uint reserved;
        internal fixed double boxMin[3];
        internal fixed double boxSize[3];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluidGridKey
    {
        internal uint kind, width, height, depth;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate uint NativeFluidGridAllocate(IntPtr context, NativeFluidGridKey* key, out ulong outGrid);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeFluidGridDestroy(IntPtr context, ulong grid);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFluidGridPoolStatistics
    {
        internal uint structSize, live, idle, reserved;
        internal ulong allocations, reuses, drops, evictions, liveBytes, idleBytes;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeWorldFieldFluidGrid
    {
        internal uint grid, header, cells, cellCount, otherEffect;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSdfShape
    {
        internal uint operation, primitive;
        internal double smooth;
        internal fixed double center[3];
        internal fixed double rotation[4];
        internal fixed double size[3];
    }

    // liberafx/GlobalGameIo.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGlobalSignal
    {
        internal uint structSize, width;
        internal fixed byte id[16];
        internal ulong host;
        internal double effectTime;
        internal fixed double values[16];
        internal fixed double position[3];
        internal uint properties, reserved;
        internal ulong effectId, instanceNumber;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGlobalIoStatistics
    {
        internal uint structSize, entries;
        internal ulong waitingSignals, mostWaitingSignals, typeMismatches, droppedProperties, droppedSignals;
    }

    // liberafx/Readbacks.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuSourceInput
    {
        internal uint structSize, kind;
        internal IntPtr payload;
        internal uint owner, index, entry, reserved;
        internal fixed byte containerId[16];
        internal ulong instanceId;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuSourceState
    {
        internal uint structSize, readers, grid, deliveries, pending;
    }

    // liberafx/renderer/Procedural.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCpuParticleMaterialValues
    {
        internal fixed float standard[4];
        internal fixed float color[4];
        internal fixed float custom[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProceduralModelDescriptor
    {
        internal uint version, shape, segmentsU, segmentsV;
        internal fixed float size[3];
        internal float innerRadius, sweepDegrees, turns, tubeRadius;
        internal uint pivotMode, flags;
        internal fixed float pivot[3];
        internal uint maxVertices, maxTriangles, pivotVertex, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProceduralModelModifier
    {
        internal uint kind, axis, flags, count, seed, smoothBelow, reserved1, reserved2;
        internal fixed float values[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProceduralModelVertex
    {
        internal fixed float position[3];
        internal fixed float normal[3];
        internal fixed float tangent[4];
        internal fixed float uv[2];
        internal fixed float uv2[2];
        internal fixed float color[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProceduralModelView
    {
        internal NativeProceduralModelVertex* vertices;
        internal uint* indices;
        internal uint vertexCount, indexCount;
        internal ulong definitionId, vertexRevision, indexRevision;
        internal fixed float boundsMin[3];
        internal fixed float boundsMax[3];
        internal fixed float pivot[3];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProceduralModelWritten
    {
        internal ulong vertexRevision, indexRevision;
        internal uint vertexCount, indexCount;
        internal fixed float pivot[3];
        internal uint reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProceduralModelTarget
    {
        internal uint structSize, vertexStride;
        internal IntPtr vertices;
        internal uint* indices;
        internal uint position, normal, tangent, color, uv, uv2, frontAlongNormal, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProceduralPixelProgram
    {
        internal uint magic, version, kind, resolution, blend, flags;
        internal float emission, cutoff;
        internal uint stepCount, constantRows;
        internal int output;
        internal uint registerCount;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeParticleMaterialValues
    {
        internal fixed float standard[4];
        internal fixed float color[4];
        internal fixed float custom[16];
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeProceduralPixelSampleTexture(IntPtr context, uint slot, float u, float v, float* rgba);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProceduralResource
    {
        internal uint structSize, kind;
        internal fixed byte nodeId[16];
        internal uint resolution, blend, flags;
        internal float emission;
        internal uint textureCount, inputCount;
        internal byte* textureProducers;
        internal uint constant;
        internal float cutoff;
        internal ulong retainedBytes;
        internal uint* textureOutputs;
        internal byte* path;
    }

    // liberafx/renderer/RenderGraph.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRenderParticle
    {
        internal fixed double position[3];
        internal fixed double velocity[3];
        internal fixed double color[4];
        internal fixed double size[2];
        internal double age, life;
        internal ulong id;
        internal double rotation;
        internal fixed double orientation[4];
        internal fixed double tangent[3];
        internal double random;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRenderGraphOutput
    {
        internal fixed byte id[64];
        internal uint offset, width, space;
    }

    // liberafx/renderer/Sprite.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeAtlasFrame
    {
        internal uint frameIndex;
        internal float u, v, width, height;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSpriteVertex
    {
        internal float x, y, z, u, v, r, g, b, a;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCpuSpriteGpuInput
    {
        internal uint source, index, offset, width;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawCpuSpriteGpu
    {
        internal uint structSize, hasProgram, stride, instructions, registers;
        internal fixed int slots[6];
        internal uint particleLayout, inputCount, positionSource, sizeSource;
        internal fixed double sizeConstant[2];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCpuSpriteGpuBox
    {
        internal fixed double min[3];
        internal fixed double max[3];
        internal uint valid, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeParticleSpriteSample
    {
        internal uint structSize, cell;
        internal fixed double uv[4];
        internal double x, y, rotation, scaleX, scaleY;
        internal fixed double nextUv[4];
        internal double blend, framePosition, frameCount, phase;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeParticleSpriteAnimationInfo
    {
        internal uint structSize, partCount, gpuCompatible, reserved;
    }

    // liberafx/renderer/Ribbon.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonPoint
    {
        internal float x, y, z, width, r, g, b, a;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonOptions
    {
        internal uint facing, uvMode;
        internal float upX, upY, upZ, cameraX, cameraY, cameraZ, repeatLength, headLength, tailLength, headRatio, tailRatio, headU, tailU;
        internal float uvOrigin;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonCounts
    {
        internal uint vertices, indices;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonTimedPoint
    {
        internal double time;
        internal NativeRibbonPoint point;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonHistory
    {
        internal uint count, flags;
        internal double lastTime, emitted;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonHistoryLimits
    {
        internal double maxAge, maxLength, minDistance;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonTopologyDesc
    {
        internal uint rule, trailPoints;
        internal double maxAge;
        internal float maxSegment;
        internal uint maxParticles;
        internal float tailWidth, tailAlpha, minDistance;
        internal uint subdivisions;
        internal float centerX, centerY, centerZ, radius;
        internal uint maxNeighbors;
        internal float maxDistance;
        internal uint metric, falloff, aggregate, passes;
        internal float blendWeight;
        internal uint includeSelf;
        internal float filterLength, maxLength;
        internal uint closed, curve, loop, joinGroup;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawRibbon
    {
        internal uint structSize, history, particles, crossRibbon, capacity, hasSourceDrawRows;
        internal int field;
        internal uint loop;
        internal double maxAge;
        internal fixed byte source[16];
        internal fixed byte sourceDrawRows[64];
        internal NativeRibbonOptions options;
        internal NativeRibbonTopologyDesc topology;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTopologyComputeParticle
    {
        internal fixed float position[3];
        internal float age, lifetime;
        internal uint seed;
        internal fixed float size[2];
        internal fixed float color[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTopologyComputeConstants
    {
        internal uint capacity, rule, trailPoints, pointCapacity, segmentCapacity, planes, uvMode, reset;
        internal float time, maxAge, minDistance, maxSegment, tailWidth, tailAlpha, widthScale;
        internal uint particleLayout;
        internal fixed float uv[4];
        internal fixed float tint[4];
        internal fixed float center[4];
        internal fixed float neighbors[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTopologyComputeDispatch
    {
        internal uint kernel, rule, repeat, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTopologyComputeFrame
    {
        internal uint structSize, version;
        internal NativeTopologyComputeConstants constants;
        internal fixed float pointRows[12];
        internal NativeTopologyComputeParticle* particles;
        internal uint particleCount, historyCount, metaCount, pointCount, segmentCount, counterCount, keepState, dispatchCount;
        internal NativeTopologyComputeDispatch* dispatches;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTopologyComputeReadback
    {
        internal uint structSize, counterCount;
        internal uint* counters;
        internal float* points;
        internal ulong pointFloats;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeTopologyComputeRun(IntPtr user, NativeTopologyComputeFrame* frame, ref NativeTopologyComputeReadback outReadback);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTopologyComputeExecutor
    {
        internal uint structSize, reserved;
        internal IntPtr run; // NativeTopologyComputeRun
        internal IntPtr user;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonCamera
    {
        internal uint structSize, reserved;
        internal fixed float position[3];
        internal fixed float back[3];
        internal fixed double projection[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonParticleValues
    {
        internal uint structSize, rowCount, extraCount, vertexCount;
        internal NativeParticleMaterialValues* values;
        internal float* extra, vertexRows;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonHostCamera
    {
        internal uint structSize, present;
        internal fixed double axes[9];
        internal fixed double origin[3];
        internal fixed double position[3];
        internal fixed double forward[3];
        internal fixed double projection[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonStripInfo
    {
        internal uint structSize, vertices, indices, valueRows, valueRowTexels;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRibbonStripTarget
    {
        internal uint structSize, vertexStride;
        internal IntPtr vertices;
        internal uint position, normal, tangent, color, uv, firstValueRow;
        internal float* segments, valueRows;
        internal uint* indices;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeTopologyStatus
    {
        internal uint structSize, backend, lastOnCompute, fallback;
        internal ulong computeUpdates, cpuUpdates;
    }

    // liberafx/GpuWork.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkResource
    {
        internal uint external, stride, count, module, slot, dataOffset, dataSize, clear, owner, kind, number;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkDispatch
    {
        internal uint module, kernel, stage, step, bindings, constants, constantsSize;
        internal fixed uint groups[3];
        internal uint indirect, indirectOffset;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkRepeat
    {
        internal uint first, count, rounds, constantsStride;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkReadback
    {
        internal uint after, resource, bytes, tag;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkList
    {
        internal uint structSize, resourceCount, bindingCount, dispatchCount;
        internal ulong dataSize;
        internal NativeGpuWorkResource* resources;
        internal uint* bindings;
        internal NativeGpuWorkDispatch* dispatches;
        internal byte* data;
        internal uint repeatCount, readbackCount;
        internal NativeGpuWorkRepeat* repeats;
        internal NativeGpuWorkReadback* readbacks;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkGraph
    {
        internal uint structSize, owner, particles, program, segments, segmentOf, count, particleBase, particleLayout, outputStride;
        internal uint positionSlot, registers, qualityTier;
        internal float time, sizeScale, finishTime, finishProgress;
        internal fixed float clock[5];
        internal fixed float view[16];
        internal fixed float draw[16];
        internal fixed float projection[4];
        internal uint rows;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkSort
    {
        internal uint structSize, owner, particles, outputs, count, particleBase, particleLayout, outputStride, positionSlot, mode, method;
        internal uint resolution, hasBox;
        internal fixed float view[16];
        internal uint order;
        internal fixed double boxCentre[3];
        internal fixed double boxExtent[3];
        internal uint* plan;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkInstances
    {
        internal uint structSize, owner, model, sort, particles, outputs, instances, timeline, count, particleBase, particleLayout;
        internal uint outputStride;
        internal int position, right, up, color, size, zAxis, scale;
        internal uint parts, cpuSprite, frameBlend, animation, groups, groupsOffset;
        internal fixed float rows[24];
        internal uint channels, drawnSlots;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkModelPlacesState
    {
        internal ulong frame;
        internal uint started, follows, table, reserved;
        internal fixed double origin[6];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkModelPlaces
    {
        internal uint structSize, owner, sort, particles, instances, placeEntries;
        internal fixed uint tables[2];
        internal uint places, count, particleBase, particleLayout, entries, discontinuity, groups, groupsOffset;
        internal ulong frame;
        internal fixed double origin[3];
        internal NativeGpuWorkModelPlacesState* state;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkParameters
    {
        internal uint structSize, owner, sort, outputs, groups, groupsOffset, blockCount, channels;
        internal NativeMaterialParameterBlock* blocks;
        internal NativeMaterialParameterPass pass;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkBlend
    {
        internal uint structSize, owner, particles, previous, drawn, capacity, particleBase, particleLayout;
        internal float alpha;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkMetaballs
    {
        internal uint structSize, owner, particles, outputs, triangleTable, count, particleBase, particleLayout, outputStride, position;
        internal uint right, up, color, shape, maxGridResolution, maxVertices;
        internal float isoLevel, voxelSize;
        internal fixed float rows[12];
        internal uint vertices, drawArgs;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkBox
    {
        internal uint structSize, owner, instances, points, segments, counters, count;
        internal float halfWidth;
        internal fixed float meshCentre[3];
        internal fixed float meshExtent[3];
        internal fixed float toBox[12];
        internal uint words;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkReach
    {
        internal uint structSize, owner, instances, outputs, count, particles, outputStride, offsetSlot;
        internal float unitsPerMetre;
        internal fixed float boxMin[3];
        internal fixed float boxMax[3];
        internal fixed float meshCentre[3];
        internal fixed float meshExtent[3];
        internal uint words;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkMirrored
    {
        internal uint structSize, owner, instances, mirrored, count, turn;
        internal float firstRow;
        internal uint seen;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkPointSet
    {
        internal uint structSize, owner, particles, points, segments, counters, region, scratch, slots, pointCapacity, primitiveCapacity;
        internal uint events, particleLayout, last;
        internal IntPtr source;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkInstall
    {
        internal uint structSize, owner, region, worldFields, set, regionWords;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkEventsClear
    {
        internal uint structSize, owner, events, copies;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkStepBuffers
    {
        internal uint particles, registers, worldFields, spawnProgram, updateProgram, sceneDepth, events, spawnState, fieldMappings;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkStepValues
    {
        internal uint structSize, capacity, particleBase, worldFieldWords, qualityTier, spawnStart, spawnCount, spawnTotal, emitterSeed;
        internal uint eventSpawn, takeEvents, clearEvents, spawnPerSlot, remembers;
        internal float deltaTime, time;
        internal fixed float emitterPosition[3];
        internal fixed float emitterRows[16];
        internal float* fieldMappings;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkStep
    {
        internal uint structSize, owner, part;
        internal NativeGpuWorkStepBuffers buffers;
        internal uint reserved;
        internal NativeGpuWorkStepValues values;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkPooled
    {
        internal uint structSize, owner, kind, chunk, slot, slots, registerWords, particleLayout;
        internal float alpha;
        internal uint previous, drawn;
        internal NativeGpuWorkStepBuffers buffers;
        internal ulong shows;
        internal NativeGpuWorkStepValues step;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkTopology
    {
        internal uint structSize, owner, stage, capacity, particleLayout, builtCapacity, reset, rule, metric, falloff, aggregate, passes;
        internal uint includeSelf, links, trailPoints, maxNeighbors, subdivisions, curve, crossRibbon, loop, valueRows, uvMode, joinGroup;
        internal uint particles, drawn, pointRows, history, meta, points, segments, counters, drawnPoints, drawnSegments, drawnCounters;
        internal uint starts, ranks, outputs, customProgram, customRegisters, customStride, customLinkTo, customWidth, customColor;
        internal uint customWrap, customInputCount, pointValueCount;
        internal float time, maxAge, minDistance, maxSegment, maxLength, tailWidth, tailAlpha, width, radius, maxDistance, blendWeight;
        internal float filterLength;
        internal fixed float uv[4];
        internal fixed float tint[4];
        internal fixed float center[3];
        internal fixed float toEffect[12];
        internal float* customInputs;
        internal uint* pointValues;
        internal IntPtr payload;
        internal uint program, draw;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkTopologyFrame
    {
        internal uint structSize, owner;
        internal NativeTopologyComputeFrame* frame;
        internal uint particles, pointRows, history, meta, points, segments, counters, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkTopologySizes
    {
        internal uint structSize, history, meta, points, segments, counters, drawnPoints, drawnSegments, drawnCounters, starts, ranks;
        internal uint outputs;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkTopologyRender
    {
        internal uint structSize, owner, points, counters, program, registers, pointCapacity, outputStride, qualityTier, curvePieces;
        internal uint valueRows;
        internal float time, finishTime, finishProgress;
        internal fixed float clock[5];
        internal fixed float view[16];
        internal fixed float projection[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkTopologySurface
    {
        internal uint structSize, owner, points, segments, counters, segmentCapacity, facing, crossRibbon, curvePieces, maxVertices;
        internal float widthToHost;
        internal fixed float simToHost[16];
        internal fixed float camera[4];
        internal fixed float up[3];
        internal uint vertices, drawArgs;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkLinks
    {
        internal uint points, segments, counters, segmentCapacity, pointCapacity, kind;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkConstraint
    {
        internal uint structSize, owner, pass, constraint, particles, positions, links, noPoints, noWords, events, shapes, capacity;
        internal uint spawnTotal, spawnCount, breakEvents;
        internal float deltaTime;
        internal uint iterations, substeps, idOffset, prevOffset, restOffset, invMassOffset, linkOffset, restScaleOffset, tensionOffset;
        internal uint shapeCount;
        internal float compliance, bendCompliance, damping, breakStretch, collideRadius, collideFriction, tetherLength;
        internal uint topologyCount, particleLayout, unused;
        internal NativeGpuWorkLinks* topologies;
        internal IntPtr payload;
        internal uint program, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkFieldReduce
    {
        internal uint structSize, owner, particles, cells, count, slots;
        internal float cell;
        internal uint particleLayout;
        internal IntPtr source;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkFieldGather
    {
        internal uint structSize, owner, particles, count, particleLayout, channel, customOffset, customWidth;
        internal fixed uint dims[3];
        internal float cell;
        internal fixed float gridRows[12];
        internal uint cells;
        internal IntPtr source;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkFluid3DState
    {
        internal uint started, steppedFrames, sprayed, filled;
        internal double time, discarded, owed;
        internal ulong ticket;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkFluid3DSpray
    {
        internal uint set;
        internal float amount, fromSpeed;
        internal uint foam, records;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkFluid3D
    {
        internal uint structSize, owner, stop, sprayCount;
        internal NativeFluid3DSettings* settings;
        internal NativeGpuWorkFluid3DState* state;
        internal NativeGpuWorkFluid3DSpray* sprays;
        internal double delta;
        internal fixed float domainToEffect[16];
        internal fixed uint fields[8];
        internal uint nodes, worldFields, worldFieldWords, seed, cells, cellSlots;
        internal float cellSize;
        internal uint cellsTag, cpuGrid, cpuGridTag, gpuGrid, volumeFields, volumeHeat, valid, recorded, substeps;
        internal IntPtr cellsSource, gridSource;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkFluid2DState
    {
        internal uint started, served;
        internal double time, discarded, owed;
        internal ulong ticket;
        internal uint partly, waited;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkFluid2D
    {
        internal uint structSize, owner;
        internal NativeFluid2DSettings* settings;
        internal NativeGpuWorkFluid2DState* state;
        internal double delta;
        internal fixed float domainToEffect[16];
        internal fixed uint fields[7];
        internal uint dye, raw, color, worldFields, worldFieldWords, sourceMap, sourceMapWhole, sourceMapFromBottom, cpuGrid, cpuGridTag;
        internal uint gpuGrid, valid, recorded, substeps, reserved;
        internal IntPtr gridSource;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkLightCard
    {
        internal uint structSize, outputs, count, outputStride, position, color, brightness, radius;
        internal fixed float toCamera[12];
        internal float unitsPerMetre;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkLights
    {
        internal uint structSize, lights, counts, cpuLights, room, cardCount;
        internal NativeGpuWorkLightCard* cards;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkFluid3DLight
    {
        internal uint structSize, reserved;
        internal NativeFluid3DLightPlan* plan;
        internal uint fields, heat, embers, grid, unread, unwritten;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkProcedural
    {
        internal uint structSize, stepCount;
        internal int result;
        internal uint resolution;
        internal float localTime;
        internal uint firstLine, lines, rows, output;
        internal fixed uint textures[12];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuWorkInputs
    {
        internal uint structSize, sortCount;
        internal NativeGpuWorkSort* sorts;
        internal uint instancesCount, parametersCount;
        internal NativeGpuWorkInstances* instances;
        internal NativeGpuWorkParameters* parameters;
        internal uint graphCount, blendCount;
        internal NativeGpuWorkGraph* graphs;
        internal NativeGpuWorkBlend* blends;
        internal uint metaballsCount, boxCount;
        internal NativeGpuWorkMetaballs* metaballs;
        internal NativeGpuWorkBox* boxes;
        internal uint reachCount, pointSetCount;
        internal NativeGpuWorkReach* reaches;
        internal NativeGpuWorkPointSet* pointSets;
        internal uint installCount, constraintCount;
        internal NativeGpuWorkInstall* installs;
        internal NativeGpuWorkConstraint* constraints;
        internal uint reduceCount, gatherCount;
        internal NativeGpuWorkFieldReduce* reduces;
        internal NativeGpuWorkFieldGather* gathers;
        internal uint topologyCount, topologyRenderCount;
        internal NativeGpuWorkTopology* topologies;
        internal NativeGpuWorkTopologyRender* topologyRenders;
        internal uint topologySurfaceCount;
        internal NativeGpuWorkTopologySurface* topologySurfaces;
        internal uint eventsClearCount, stepCount;
        internal NativeGpuWorkEventsClear* eventsClears;
        internal NativeGpuWorkStep* steps;
        internal uint pooledCount;
        internal NativeGpuWorkPooled* pooled;
        internal uint fluid3DCount, fluid2DCount;
        internal NativeGpuWorkFluid3D* fluid3Ds;
        internal NativeGpuWorkFluid2D* fluid2Ds;
        internal uint lightsCount, topologyFrameCount;
        internal NativeGpuWorkLights* lights;
        internal NativeGpuWorkTopologyFrame* topologyFrames;
        internal uint fluid3DLightCount, proceduralCount;
        internal NativeGpuWorkFluid3DLight* fluid3DLights;
        internal NativeGpuWorkProcedural* procedurals;
        internal uint mirroredCount, modelPlacesCount;
        internal NativeGpuWorkMirrored* mirrored;
        internal NativeGpuWorkModelPlaces* modelPlaces;
    }

    // liberafx/GpuFrame.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuSystemInput
    {
        internal uint structSize, kind;
        internal IntPtr payload;
        internal uint index, reserved;
        internal fixed byte containerId[16];
        internal ulong instanceId, user;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrameScope
    {
        internal fixed byte containerId[16];
        internal ulong instanceId;
        internal uint views, viewCount;
        internal float finishTime, finishProgress;
        internal fixed float clock[5];
        internal float time, blend;
        internal uint qualityTier, over, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrameSystem
    {
        internal ulong user;
        internal uint kind, scope, flags, stepCount, topologies, topologyCount;
        internal float time;
        internal fixed float draw[16];
        internal uint reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrameTopology
    {
        internal fixed float pointsToEffect[12];
        internal float width;
        internal fixed float tint[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrameStep
    {
        internal uint system, round, flags, constraintTotal, worldFields, worldFieldWords, worldFieldUpload, mappings;
        internal NativeGpuWorkStepValues values;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrameView
    {
        internal fixed float view[16];
        internal fixed float projection[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrame
    {
        internal uint structSize, scopeCount, systemCount, stepCount, topologyCount, viewCount;
        internal ulong wordCount, mappingCount, number;
        internal NativeGpuFrameScope* scopes;
        internal NativeGpuFrameSystem* systems;
        internal NativeGpuFrameStep* steps;
        internal NativeGpuFrameTopology* topologies;
        internal NativeGpuFrameView* views;
        internal uint* words;
        internal float* mappings;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrameCamera
    {
        internal fixed double cameraToWorld[16];
        internal fixed double projection[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrameInput
    {
        internal uint structSize, cameraCount;
        internal NativeGpuFrameCamera* cameras;
        internal uint onlyDraw, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuFrameDepth
    {
        internal fixed double worldToView[16];
        internal fixed double projection[2];
        internal uint orthographic, width;
    }

    // liberafx/GpuPool.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuPoolPacket
    {
        internal IntPtr data;
        internal ulong size;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuPoolProgram
    {
        internal uint structSize, capacity, particleLayout, registerWords;
        internal NativeGpuPoolPacket* packets;
        internal uint packetCount;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuPoolSlot
    {
        internal uint pool, chunk, slot, slots, newChunk;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuPoolTotals
    {
        internal uint structSize, waiting;
        internal ulong pools, chunks, slots, usedSlots, bytes, usedBytes, allocations;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuSpawnClock
    {
        internal fixed ulong state[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuSpawnStep
    {
        internal uint start, count, bornBefore, frame, constraintTotal;
    }

    // liberafx/Vm.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGeneratorCapture
    {
        internal fixed byte nodeId[16];
        internal uint inputSlot, component;
        internal double value;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGeneratorEvent
    {
        internal uint kind, reserved;
        internal fixed byte containerId[16];
        internal ulong instanceId;
        internal double startTime;
        internal ulong seed;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGeneratorSignalEvent
    {
        internal fixed byte containerId[16];
        internal ulong instanceId;
        internal fixed byte nodeId[16];
        internal double time;
        internal ulong seed;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGeneratorLifecycle
    {
        internal fixed byte onStartNodeId[16];
        internal fixed byte lifeNodeId[16];
        internal uint flags, instructionBudget;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLifetimeSample
    {
        internal double age, remaining, normalizedAge;
        internal uint expired, infinite;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeScheduledEvent
    {
        internal double time;
        internal ulong token;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeVmOperationInfo
    {
        internal byte* id, operation;
        internal byte inputCount, outputCount, inputWords, resultWords;
        internal fixed byte inputTypes[4];
        internal fixed byte outputTypes[4];
        internal fixed byte outputOffsets[4];
        internal byte batch;
        internal fixed byte reserved[3];
    }

    // liberafx/StateSignals.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeStateSignal
    {
        internal uint structSize, type, reason, reserved;
        internal ulong effectId, instanceNumber;
    }

    // liberafx/Player.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePlayerState
    {
        internal uint structSize, state, paused, play;
        internal ulong effectId, host;
        internal double effectTime, realTime;
        internal NativeResult lastResult;
        internal uint reserved;
        internal ulong reserved2;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGameCall
    {
        internal uint structSize, kind;
        internal ulong name;
        internal byte* text;
        internal double* values;
        internal uint width;
        internal int space;
        internal byte* package;
        internal ulong packageBytes;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeStageOptions
    {
        internal uint structSize, withoutScopes;
        internal ulong signals, globals;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeStageAdd
    {
        internal ulong player;
        internal double delta, timeScale;
        internal ulong scene;
        internal uint flags, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeStageItem
    {
        internal ulong player, user, host;
        internal double time, delta;
        internal NativeResult result;
        internal uint play;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeStageScope
    {
        internal ulong player, user;
        internal uint play, slot, began, reserved;
        internal NativeSpawnableHostEvent @event;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePlayerEvent
    {
        internal uint structSize, kind;
        internal ulong player, user, effectId, instanceNumber;
        internal uint play, state, reason, playsAgain;
        internal NativeResult result;
        internal uint reserved;
        internal ulong host;
        internal NativeGameIoEvent gameIo;
        internal NativeGlobalSignal global;
        internal NativeSpawnableHostEvent lifecycle;
    }

    // liberafx/PointSets.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSharedPointStats
    {
        internal uint structSize, explicitSchema;
        internal ulong publishers, points, rejectedPublishers, droppedPoints, missingAttributes, readers;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeGpuPointSetPublish
    {
        internal uint structSize, set, topology, points, primitives, slots, regionWords, scratchWords, events;
    }

    // liberafx/renderer/DrawBatches.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawBatchMember
    {
        internal ulong draw, serial, chain, material, view, shape, owner;
        internal int order, group, priority;
        internal uint variant, flags, reserved0;
        internal fixed float basis[9];
        internal fixed float projection[4];
        internal uint reserved1;
        internal double unitsPerMetre;
        internal fixed double origin[3];
        internal fixed double anchor[3];
        internal fixed double camera[3];
        internal fixed double boxMin[3];
        internal fixed double boxMax[3];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawBatchInput
    {
        internal uint structSize, memberSize;
        internal NativeDrawBatchMember* members;
        internal uint memberCount, flags;
        internal ulong reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawBatch
    {
        internal ulong id;
        internal uint first, count, flags, reserved;
        internal fixed double anchor[3];
        internal fixed double boxMin[3];
        internal fixed double boxMax[3];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDrawBatchOutput
    {
        internal uint structSize, batchSize;
        internal NativeDrawBatch* batches;
        internal uint* order;
        internal double* offsets;
        internal byte* lone;
        internal ulong* released, hidden;
        internal uint batchCount, orderCount, releasedCount, hiddenCount;
    }

    // liberafx/renderer/VertexAnimation.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeVertexAnimationSource
    {
        internal float* vertices;
        internal uint* indices;
        internal float* positions, normals;
        internal uint* pieceOf;
        internal float* pivots, poses;
        internal uint movement, vertexCount, indexCount, pieceCount, frameCount;
        internal float frameRate;
        internal uint loop, reserved;
        internal fixed byte sourceHash[32];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeVertexAnimationInfo
    {
        internal uint movement, vertexCount, indexCount, pieceCount, frameCount;
        internal float frameRate;
        internal uint loop, textureWidth, textureHeight, reserved;
        internal fixed float boundsMin[3];
        internal fixed float boundsMax[3];
        internal fixed byte sourceHash[32];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeVertexAnimationTexture
    {
        internal ushort* texels;
        internal uint width, height, rowsPerFrame, reserved;
        internal fixed float boxMin[3];
        internal fixed float boxSize[3];
    }

    // liberafx/renderer/Project.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRendererView
    {
        internal uint structSize, reserved;
        internal double* camera, projection, owner;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRendererFrameInfo
    {
        internal uint structSize, count, columnCount, flags;
        internal fixed double origin[3];
        internal fixed double drawMatrix[16];
        internal fixed double camera[16];
        internal fixed double projection[4];
        internal fixed double boundsMin[3];
        internal fixed double boundsMax[3];
        internal ulong* ids;
        internal float* ages, lives;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRendererColumn
    {
        internal uint structSize, width, space, reserved;
        internal byte* id;
        internal float* values;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRendererCall
    {
        internal uint structSize, call;
        internal IntPtr description;
        internal uint draw, reserved;
        internal IntPtr frame;
        internal NativeRendererFrameInfo* info;
        internal IntPtr instance, context;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate int NativeRendererFunction(ref NativeRendererCall inOutCall);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeRendererDescriptor
    {
        internal uint structSize, reserved;
        internal fixed byte typeId[16];
        internal byte* name;
        internal IntPtr function; // NativeRendererFunction
        internal IntPtr context;
    }

    // liberafx/renderer/Light.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLight
    {
        internal fixed double position[3];
        internal fixed float color[3];
        internal float radius;
        internal ulong particle;
        internal uint slot;
        internal fixed float tint[3];
        internal float strength;
        internal uint reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLightRows
    {
        internal uint structSize, count, stride;
        internal fixed uint slots[4];
        internal uint reserved;
        internal float* values;
        internal fixed double toWorld[12];
        internal double unitsPerMetre, time;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLightCardInput
    {
        internal uint structSize, visible;
        internal byte* noFake;
        internal double unitsPerMetre;
        internal NativeRendererView* view;
        internal NativeLightRows* rows;
        internal ulong ticket, world, play;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLightCardOutput
    {
        internal uint structSize, mode;
        internal NativeLight* lights;
        internal uint count, reserved;
        internal ulong ticket;
        internal byte* notice;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeFakeLightView
    {
        internal uint structSize, width, height, step;
        internal fixed double scale[2];
        internal fixed double shift[2];
        internal fixed double depth[2];
        internal fixed uint first[2];
        internal uint orthographic, flipped, engineNormals;
        internal float pictureLight, clipUp;
        internal uint reserved;
    }

    // liberafx/renderer/Decal.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDecalRows
    {
        internal uint structSize, count, stride;
        internal fixed int slots[6];
        internal uint plain;
        internal double* rows64;
        internal float* rows32;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDecalBox
    {
        internal fixed double box[12];
        internal fixed float color[4];
        internal uint row, reserved;
    }

    // liberafx/Statistics.h
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate ulong NativeProfileBegin(IntPtr context, uint @event, uint nodeIndex);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeProfileEnd(IntPtr context, ulong token);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeProfilingHooks
    {
        internal uint structSize, nodes, accessors, reserved;
        internal IntPtr begin; // NativeProfileBegin
        internal IntPtr end; // NativeProfileEnd
        internal IntPtr context;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeEffectStatistics
    {
        internal uint structSize, systems, scopes, counterCount;
        internal ulong cpuParticles, cpuCapacity, cpuBytes, advanceCount, advanceLastNs, advanceMaxNs, advanceTotalNs, gpuCapacity;
        internal ulong gpuBytes, gpuTimeNs, vertices, renderBytes, instances;
        internal uint gpuTimeValid, reserved;
        internal fixed ulong counters[16];
        internal ulong scheduleWork, scheduleWeight, scheduleCostNs;
        internal byte groupFallback, groupLanes;
        internal fixed byte reservedGroup[2];
        internal uint groupWorlds;
        internal fixed byte groupFallbackNode[16];
        internal ulong groups, serialGroups;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeSystemStatistics
    {
        internal uint structSize, scopes;
        internal fixed byte systemId[16];
        internal ulong particles, capacity, bytes, droppedSpawns, droppedEvents, droppedSignals;
        internal byte spawnFallback, updateFallback, updateLanes;
        internal fixed byte reservedFallback[5];
        internal fixed byte spawnFallbackNode[16];
        internal fixed byte updateFallbackNode[16];
        internal ulong spawnBatchedRuns, spawnInterpretedRuns, updateBatchedRuns, updateInterpretedRuns;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeEngineStatistics
    {
        internal uint structSize, gpuTimeValid;
        internal ulong gpuCapacity, gpuBytes, gpuTimeNs, vertices, renderBytes, instances;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeInstanceLimitReport
    {
        internal fixed byte containerId[16];
        internal ulong rejected, limit;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeCostTiming
    {
        internal uint structSize, reserved;
        internal ulong frames, totalNs, particlesNs, childrenNs, fieldTopologyNs, worldFieldsNs, lingeringWindNs, simulationFieldsNs;
    }

    // liberafx/Live.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDebugInputValue
    {
        internal byte slot, width, kind, connected;
        internal uint reserved;
        internal fixed double components[16];
        internal fixed byte sourceNodeId[16];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeDebugNodeVisit
    {
        internal uint structSize, reserved;
        internal byte* nodeId;
        internal NativeDebugInputValue* inputs;
        internal ulong inputCount;
        internal double time;
        internal byte* signalSourceNodeId;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeDebugBeforeNode(IntPtr context, NativeDebugNodeVisit* visit);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLiveGameLimits
    {
        internal uint structSize, instanceCapacity, requestCapacity, reserved;
        internal ulong maxOwnedBytes;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLiveGameEngine
    {
        internal uint structSize, reserved;
        internal IntPtr user;
        internal IntPtr create; // NativeLiveGameEngineCreate
        internal IntPtr commit; // NativeLiveGameEngineCommit
        internal IntPtr finish; // NativeLiveGameEngineFinish
        internal IntPtr finished; // NativeLiveGameEngineFinished
        internal IntPtr renderCount; // NativeLiveGameEngineRenderCount
        internal IntPtr clearDebugDraw; // NativeLiveGameEngineClearDebugDraw
        internal IntPtr release; // NativeLiveGameEngineRelease
        internal IntPtr ready; // NativeLiveGameEngineReady
        internal IntPtr hasAsset; // NativeLiveGameEngineHasAsset
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeLiveGameEngineCreate(IntPtr user, byte* bytes, ulong count, uint debugDraw, out ulong outPlayback, byte* error, ulong errorCapacity);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLiveGameEngineCommit(IntPtr user, ulong playback);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeLiveGameEngineFinish(IntPtr user, ulong playback, double seconds);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate uint NativeLiveGameEngineFinished(IntPtr user, ulong playback);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate uint NativeLiveGameEngineRenderCount(IntPtr user, ulong playback);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLiveGameEngineClearDebugDraw(IntPtr user, ulong playback);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLiveGameEngineRelease(IntPtr user, ulong playback);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate uint NativeLiveGameEngineReady(IntPtr user);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate uint NativeLiveGameEngineHasAsset(IntPtr user, uint kind, byte* path, ulong pathLength);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLiveGameTarget
    {
        internal ulong generation, slot;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLiveGameCompletion
    {
        internal uint structSize;
        internal NativeResult result;
        internal NativeLiveGameTarget instance;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLiveGameInstance
    {
        internal uint structSize, finished, renderCount, reserved;
        internal NativeLiveGameTarget id;
        internal ulong playback;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePreviewFrame
    {
        internal uint structSize, kind;
        internal ulong sequence, baseSequence;
        internal double timeSeconds, playbackRate;
        internal uint flags, reserved;
        internal byte* payload;
        internal ulong payloadLength;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativePreviewLoadPackage(IntPtr context, byte* bytes, ulong byteCount, uint playing, double playbackRate);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativePreviewSetPlayback(IntPtr context, uint playing, double playbackRate);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativePreviewApplyParameterDelta(IntPtr context, byte* json, ulong length, uint updateCount);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePreviewAdapter
    {
        internal uint structSize, supportsCurveDeltas, hasBuiltinSpriteMaterials, reserved;
        internal IntPtr loadPackage; // NativePreviewLoadPackage
        internal IntPtr setPlayback; // NativePreviewSetPlayback
        internal IntPtr applyParameterDelta; // NativePreviewApplyParameterDelta
        internal IntPtr context;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativePreviewInvitation
    {
        internal uint structSize;
        internal int port;
        internal fixed byte host[256];
        internal fixed byte accessToken[65];
        internal fixed byte certificateFingerprint[65];
        internal fixed byte reserved[2];
    }

    internal static unsafe class LiberaNative
    {
#if LIBERA_NATIVE_INTERNAL
        internal const string Library = "__Internal";
#else
        internal const string Library = "liberafx_native";
#endif

        // liberafx/renderer/Draw.h
        internal const int LIBERA_MATERIAL_PARAMETER_MAX_BLOCKS = 36;
        internal const int LIBERA_LOD_MAX_FADE_VARIANTS = 4;
        internal const int LIBERA_POST_PROCESS_DISTORTION = 1;
        internal const int LIBERA_POST_PROCESS_RADIAL_BLUR = 2;
        internal const int LIBERA_POST_PROCESS_CHROMATIC_ABERRATION = 3;
        internal const int LIBERA_POST_PROCESS_NEGATIVE = 4;
        internal const int LIBERA_POST_PROCESS_VIGNETTE = 5;
        internal const int LIBERA_POST_PROCESS_FLASH = 6;
        internal const int LIBERA_POST_PROCESS_MODULES = 6;
        internal const int LIBERA_DRAW_TARGET_FRAMEBUFFER = 0;
        internal const int LIBERA_DRAW_TARGET_RENDER_TEXTURE = 1;
        internal const int LIBERA_DRAW_SLOT_BLEND_SLOT = 0;
        internal const int LIBERA_DRAW_SLOT_BLEND_ADD = 1;
        internal const int LIBERA_DRAW_SLOT_BLEND_MAX = 2;
        internal const int LIBERA_DRAW_SLOT_BLEND_ALPHA = 3;
        internal const int LIBERA_DRAW_SLOT_BLEND_MULTIPLY = 4;
        internal const int LIBERA_DRAW_BOUNDS_AUTO = 0;
        internal const int LIBERA_DRAW_BOUNDS_FIXED = 1;
        internal const int LIBERA_DRAW_BOUNDS_CAMERA = 2;
        internal const int LIBERA_RENDER_TARGET_RG16F = 0;
        internal const int LIBERA_RENDER_TARGET_RGBA16F = 1;
        internal const int LIBERA_RENDER_TARGET_RGBA8 = 2;
        internal const int LIBERA_RENDER_TARGET_SLOTS = 8;
        internal const int LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES = 808;
        internal const int LIBERA_DRAW_HAS_DRAW_MATRIX = 1;
        internal const int LIBERA_DRAW_HAS_SPRITE_ANIMATION = 2;
        internal const int LIBERA_DRAW_HAS_PROCEDURAL_MATERIAL = 8;
        internal const int LIBERA_DRAW_HAS_PROCEDURAL_MODEL = 16;
        internal const int LIBERA_DRAW_FRAME_BLEND = 32;
        internal const int LIBERA_DRAW_CAST_SHADOWS = 64;
        internal const int LIBERA_DRAW_HAS_RENDER_GRAPH = 128;
        internal const int LIBERA_DRAW_STRING_MATERIAL = 0;
        internal const int LIBERA_DRAW_STRING_TARGET_SLOT = 1;
        internal const int LIBERA_DRAW_STRING_TEXT = 2;
        internal const int LIBERA_DRAW_STRING_MODEL_ASSET = 3;
        internal const int LIBERA_DRAW_STRING_GPU_RENDER_FALLBACK = 4;
        internal const int LIBERA_DRAW_STRING_BOUNDS_FALLBACK = 5;
        internal const int LIBERA_DRAW_STRING_UNMERGED = 6;
        internal const int LIBERA_DRAW_STRING_RENDERER = 7;
        internal const int LIBERA_DRAW_LIST_MATERIALS = 0;
        internal const int LIBERA_DRAW_LIST_TEXTURES = 1;
        internal const int LIBERA_DRAW_LIST_INPUTS = 2;
        internal const int LIBERA_DRAW_LIST_MODEL_MATERIALS = 3;
        internal const int LIBERA_DRAW_LIST_MODEL_TEXTURES = 4;
        internal const int LIBERA_DRAW_LIST_MODEL_INPUTS = 5;
        internal const int LIBERA_DRAW_LIST_SPRITE_ANIMATION = 6;
        internal const int LIBERA_DRAW_LIST_MATERIAL_CUSTOM_SLOTS = 7;
        internal const int LIBERA_DRAW_LIST_RIBBON_POINTS = 8;
        internal const int LIBERA_DRAW_LIST_RIBBON_PROGRAM = 9;
        internal const int LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET = 10;
        internal const int LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS = 11;
        internal const int LIBERA_DRAW_LIST_MATERIAL_PARAMETERS = 12;
        internal const int LIBERA_DRAW_LIST_RENDERER_VALUES = 13;
        internal const int LIBERA_MATERIAL_PARAMETER_VALUE = 0;
        internal const int LIBERA_MATERIAL_PARAMETER_WORLD_OFFSET = 1;
        internal const int LIBERA_MATERIAL_PARAMETER_WORLD_DIRECTION = 2;
        internal const int LIBERA_MATERIAL_PARAMETER_ANIMATION = 3;
        internal const int LIBERA_RENDERER_VALUE_FLOAT = 0;
        internal const int LIBERA_RENDERER_VALUE_INT = 1;
        internal const int LIBERA_RENDERER_VALUE_BOOL = 2;
        internal const int LIBERA_RENDERER_VALUE_STRING = 3;
        internal const int LIBERA_VIEW_DEPENDENT_VIEW_ROWS = 1;
        internal const int LIBERA_VIEW_DEPENDENT_PROJECTION = 2;
        internal const int LIBERA_VIEW_DEPENDENT_SORT = 4;
        internal const int LIBERA_VIEW_DEPENDENT_RIBBON_FACING = 8;
        internal const int LIBERA_LOD_NO_LEVELS = -1;
        internal const int LIBERA_LOD_REACH_ALWAYS = 0;
        internal const int LIBERA_LOD_REACH_BY_DISTANCE = 1;
        internal const int LIBERA_LOD_REACH_NEVER = 2;
        internal const int LIBERA_DRAW_VISIBILITY_DRAWN = 0;
        internal const int LIBERA_DRAW_VISIBILITY_UNSEEN = 1;
        internal const int LIBERA_DRAW_VISIBILITY_SKIPPED = 2;
        internal const int LIBERA_DRAW_VISIBILITY_OFF = 3;
        internal const int LIBERA_SORT_STACK_MICROMETRES = 1000;
        internal const int LIBERA_RENDER_VIEW_MAXIMUM_NAME = 32;
        internal const int LIBERA_STEREO_FACING_CENTRE = 0;
        internal const int LIBERA_STEREO_FACING_EYE = 1;

        // liberafx/Gpu.h
        internal const int LIBERA_GPU_BATCH_FALLBACK_NONE = 0;
        internal const int LIBERA_GPU_BATCH_FALLBACK_SINGLE = 1;
        internal const int LIBERA_GPU_BATCH_FALLBACK_DISABLED = 2;
        internal const int LIBERA_GPU_BATCH_FALLBACK_TOPOLOGY = 3;
        internal const int LIBERA_GPU_BATCH_FALLBACK_CONSTRAINTS = 4;
        internal const int LIBERA_GPU_BATCH_FALLBACK_EVENTS = 5;
        internal const int LIBERA_GPU_BATCH_FALLBACK_POINT_SET_PUBLISH = 6;
        internal const int LIBERA_GPU_BATCH_FALLBACK_PARTICLE_FIELDS = 7;
        internal const int LIBERA_GPU_BATCH_FALLBACK_WORLD_FIELDS = 8;
        internal const int LIBERA_PARTICLE_FIELD_WORDS_PER_CELL = 4;
        internal const int LIBERA_PARTICLE_FIELD_MAX_PARTICLES = 65536;
        internal const int LIBERA_PARTICLE_FIELD_MAX_AXIS_CELLS = 64;
        internal const int LIBERA_PARTICLE_FIELD_MAX_CELLS = 32768;
        internal const int LIBERA_GPU_STAGE_SPAWN = 0;
        internal const int LIBERA_GPU_STAGE_UPDATE = 1;
        internal const int LIBERA_GPU_OUTPUT_NONE = 0;
        internal const int LIBERA_GPU_OUTPUT_DYE = 1;
        internal const int LIBERA_GPU_OUTPUT_COLOR = 2;
        internal const int LIBERA_GPU_OUTPUT_FIELD = 3;
        internal const int LIBERA_GPU_RENDERER_SPRITE = 0;
        internal const int LIBERA_GPU_RENDERER_MODEL = 1;
        internal const int LIBERA_GPU_RENDERER_METABALL = 2;
        internal const int LIBERA_GPU_RENDERER_DECAL = 3;
        internal const int LIBERA_GPU_RENDERER_LIGHT = 4;
        internal const int LIBERA_GPU_TOPOLOGY_CHAIN = 0;
        internal const int LIBERA_GPU_TOPOLOGY_TRAIL = 1;
        internal const int LIBERA_GPU_TOPOLOGY_RADIAL = 2;
        internal const int LIBERA_GPU_TOPOLOGY_SPATIAL = 3;
        internal const int LIBERA_GPU_TOPOLOGY_SHORTEST_PATH = 4;
        internal const int LIBERA_GPU_TOPOLOGY_PROPAGATION = 5;
        internal const int LIBERA_GPU_TOPOLOGY_SEQUENTIAL = 6;
        internal const int LIBERA_GPU_TOPOLOGY_CUSTOM = 7;
        internal const int LIBERA_GPU_TOPOLOGY_SURFACE_EDGES = 9;
        internal const int LIBERA_GPU_PROGRAM_HAS_SPAWN_RATE = 1;
        internal const int LIBERA_GPU_PROGRAM_DYNAMIC_SPAWN_RATE = 2;
        internal const int LIBERA_GPU_PROGRAM_HAS_FIELD_SOURCE = 8;
        internal const int LIBERA_GPU_PROGRAM_HAS_DRAW_MATRIX = 16;
        internal const int LIBERA_GPU_PROGRAM_HAS_EMITTER_MATRIX = 32;
        internal const int LIBERA_GPU_PROGRAM_HAS_DISCONTINUITY = 64;
        internal const int LIBERA_GPU_PROGRAM_HAS_BURST_TRIGGER = 128;
        internal const int LIBERA_GPU_PROGRAM_HAS_EVENT_SPAWN = 256;
        internal const int LIBERA_GPU_RENDERER_FRAME_BLEND = 1;
        internal const int LIBERA_GPU_RENDERER_HAS_SPRITE_ANIMATION = 2;
        internal const int LIBERA_GPU_RENDERER_HAS_PROCEDURAL_MATERIAL = 4;
        internal const int LIBERA_GPU_RENDERER_CAST_SHADOWS = 8;
        internal const int LIBERA_GPU_RENDERER_HAS_MODEL = 16;
        internal const int LIBERA_GPU_RENDERER_HAS_BOUNDS = 64;
        internal const int LIBERA_GPU_RENDERER_HAS_PROCEDURAL_MODEL = 128;
        internal const int LIBERA_GPU_TOPOLOGY_INCLUDE_SELF = 1;
        internal const int LIBERA_GPU_TOPOLOGY_CAMERA_FACING = 2;
        internal const int LIBERA_GPU_TOPOLOGY_CROSS_RIBBON = 4;
        internal const int LIBERA_GPU_TOPOLOGY_LINKS_TETHER = 8;
        internal const int LIBERA_GPU_TOPOLOGY_HAS_CUSTOM = 16;
        internal const int LIBERA_GPU_TOPOLOGY_CUSTOM_WRAP = 32;
        internal const int LIBERA_GPU_TOPOLOGY_HAS_RENDER_GRAPH = 64;
        internal const int LIBERA_GPU_TOPOLOGY_HAS_DRAW_MATRIX = 128;
        internal const int LIBERA_GPU_TOPOLOGY_HAS_BOUNDS = 256;
        internal const int LIBERA_GPU_TOPOLOGY_PUBLISH_ONLY = 512;
        internal const int LIBERA_GPU_TOPOLOGY_HAS_PROCEDURAL_MATERIAL = 1024;
        internal const int LIBERA_GPU_TOPOLOGY_LOOP = 2048;
        internal const int LIBERA_GPU_TOPOLOGY_LINKS = 4096;
        internal const int LIBERA_GPU_TOPOLOGY_LINKS_BEND = 8192;
        internal const int LIBERA_GPU_TOPOLOGY_DIRECT = 16384;
        internal const int LIBERA_GPU_TOPOLOGY_HAS_LOOK = 32768;
        internal const int LIBERA_GPU_TOPOLOGY_JOINS = 65536;
        internal const int LIBERA_GPU_FLUID_HAS_DRAW_MATRIX = 1;
        internal const int LIBERA_GPU_FLUID_AUTOMATIC_PLANE = 2;
        internal const int LIBERA_GPU_FLUID_HAS_FIELD_SOURCE = 4;
        internal const int LIBERA_GPU_STRING_RENDER_VIEW = 0;
        internal const int LIBERA_GPU_STRING_PROGRAM_ID = 1;
        internal const int LIBERA_GPU_STRING_CONTENT_HASH = 2;
        internal const int LIBERA_GPU_STRING_KERNEL_ID = 4;
        internal const int LIBERA_GPU_STRING_RENDERER_FLOW_ID = 9;
        internal const int LIBERA_GPU_STRING_RENDERER_MATERIAL = 10;
        internal const int LIBERA_GPU_STRING_RENDERER_TARGET_SLOT = 11;
        internal const int LIBERA_GPU_STRING_RENDERER_MODEL_ASSET = 12;
        internal const int LIBERA_GPU_STRING_TOPOLOGY_MATERIAL = 14;
        internal const int LIBERA_GPU_STRING_TOPOLOGY_TARGET_SLOT = 15;
        internal const int LIBERA_GPU_STRING_FIELD_SOURCE_TAG = 16;
        internal const int LIBERA_GPU_STRING_FLUID2D_MATERIAL = 17;
        internal const int LIBERA_GPU_STRING_FLUID2D_FIELD_TAG = 18;
        internal const int LIBERA_GPU_STRING_FLUID3D_SOURCE_TAG = 19;
        internal const int LIBERA_GPU_STRING_FLUID3D_FIELD_TAG = 20;
        internal const int LIBERA_GPU_STRING_GENERATED_DRAW_NAME = 21;
        internal const int LIBERA_GPU_STRING_RENDERER_MATERIAL_PARAMETER = 22;
        internal const int LIBERA_GPU_STRING_NODE_PACK = 23;
        internal const int LIBERA_GPU_STRING_NODE_PACK_EXPORTED = 24;
        internal const int LIBERA_GPU_STRING_NODE_PACK_RUNNING = 25;
        internal const int LIBERA_GPU_STRING_FLUID2D_TEXTURE = 26;
        internal const int LIBERA_GPU_VALUES_CONTAINERS = 0;
        internal const int LIBERA_GPU_VALUES_KERNEL_PACKET = 2;
        internal const int LIBERA_GPU_VALUES_RENDERER_RENDER_GRAPH = 3;
        internal const int LIBERA_GPU_VALUES_RENDERER_SPRITE_ANIMATION = 4;
        internal const int LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_PACKET = 5;
        internal const int LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_INPUTS = 6;
        internal const int LIBERA_GPU_VALUES_TOPOLOGY_RENDER_GRAPH = 7;
        internal const int LIBERA_GPU_VALUES_RENDERER_MATERIAL_PARAMETERS = 8;
        internal const int LIBERA_GPU_VALUES_TOPOLOGY_POINT_VALUES = 9;
        internal const int LIBERA_GPU_PROGRAMS_CPU_DRAWS = 1;
        internal const int LIBERA_GPU_PROGRAMS_BATCHES = 2;
        internal const int LIBERA_GPU_PROGRAMS_CPU_TOPOLOGIES = 4;
        internal const int LIBERA_GPU_PROGRAMS_STRIP_PIXELS = 8;

        // liberafx/Package.h
        internal const int LIBERA_PACKAGE_NEEDS_GPU_PARTICLES = 1;
        internal const int LIBERA_PACKAGE_NEEDS_FLUIDS = 2;
        internal const int LIBERA_PACKAGE_NEEDS_MOVING_TEXTURES = 4;
        internal const int LIBERA_PACKAGE_NEEDS_DEPTH_FADE = 8;
        internal const int LIBERA_PACKAGE_NEEDS_DECALS = 16;
        internal const int LIBERA_PACKAGE_NEEDS_POST_PROCESS = 32;
        internal const int LIBERA_PACKAGE_NEEDS_RENDER_TARGETS = 64;
        internal const int LIBERA_PACKAGE_NEEDS_SCENE_DEPTH = 128;
        internal const int LIBERA_ENGINE_ASSET_MODEL = 0;
        internal const int LIBERA_ENGINE_ASSET_TEXTURE = 1;
        internal const int LIBERA_ENGINE_ASSET_MATERIAL = 2;
        internal const int LIBERA_PROFILE_MAX_EFFECTS = 0;
        internal const int LIBERA_PROFILE_MAX_ACTIVE_PER_TEMPLATE = 1;
        internal const int LIBERA_PROFILE_MEMORY_PER_TEMPLATE_KIB = 2;
        internal const int LIBERA_PROFILE_PREPARED_HOST_POOL = 3;
        internal const int LIBERA_PROFILE_MAX_CPU_PARTICLES = 4;
        internal const int LIBERA_PROFILE_MAX_GPU_PARTICLES = 5;
        internal const int LIBERA_PROFILE_FLUID_MEMORY_MIB = 6;
        internal const int LIBERA_PROFILE_FIELD_MEMORY_MIB = 7;
        internal const int LIBERA_PROFILE_CONSTRAINT_ITERATIONS = 8;
        internal const int LIBERA_PROFILE_PREPARED_POOL_MEMORY_MIB = 9;
        internal const int LIBERA_PROFILE_PREPARED_POOL_IDLE_TRIM_SECONDS = 10;
        internal const int LIBERA_PROFILE_BUDGET_EFFECTS = 11;
        internal const int LIBERA_PROFILE_SIGNAL_VALUES_PER_FRAME = 12;
        internal const int LIBERA_PROFILE_LIMIT_COUNT = 13;
        internal const int LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE = 1;
        internal const int LIBERA_PACKAGE_HAS_DEFERRED_SIGNALS = 2;
        internal const int LIBERA_PACKAGE_HAS_ON_START = 4;
        internal const int LIBERA_PACKAGE_HAS_ON_DESTROY = 8;
        internal const int LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE = 16;
        internal const int LIBERA_PACKAGE_ROOT_GPU_LIFETIME_KNOWN = 32;
        internal const int LIBERA_PACKAGE_DEPENDENCY_EMBEDDED_EFFECT = 1;
        internal const int LIBERA_PACKAGE_DEPENDENCY_RESOURCE = 2;
        internal const int LIBERA_PACKAGE_DEPENDENCY_READ = 3;
        internal const int LIBERA_PACKAGE_DEPENDENCY_PUBLISH = 4;
        internal const int LIBERA_PACKAGE_DEPENDENCY_LIBRARY = 5;
        internal const int LIBERA_DEPENDENCY_HARD = 0;
        internal const int LIBERA_DEPENDENCY_SOFT = 1;
        internal const int LIBERA_DEPENDENCY_COPY = 2;
        internal const int LIBERA_DEPENDENCY_CHANNEL_NONE = 0;
        internal const int LIBERA_DEPENDENCY_CHANNEL_PARTICLES = 1;
        internal const int LIBERA_DEPENDENCY_CHANNEL_FIELDS = 2;
        internal const int LIBERA_DEPENDENCY_CHANNEL_FLUIDS = 3;
        internal const int LIBERA_DEPENDENCY_CHANNEL_GAME = 4;
        internal const int LIBERA_DEPENDENCY_CHANNEL_POINTS = 5;
        internal const int LIBERA_SEED_FIXED = 0;
        internal const int LIBERA_SEED_SHARED = 1;
        internal const int LIBERA_SEED_TRULY_RANDOM = 2;
        internal const int LIBERA_GAME_IO_PORT_COLOR = 1;
        internal const int LIBERA_GAME_IO_PORT_BOOL = 2;
        internal const int LIBERA_GAME_IO_PORT_WORLD = 4;
        internal const int LIBERA_GAME_IO_PORT_SIGNAL_VALUE = 8;
        internal const int LIBERA_GAME_IO_PORT_SETTABLE = 16;
        internal const int LIBERA_LIBRARY_FITS = 0;
        internal const int LIBERA_LIBRARY_OTHER_OUTPUT = 1;
        internal const int LIBERA_LIBRARY_OTHER_POINT_KIND = 2;
        internal const int LIBERA_LIBRARY_NOT_A_LIBRARY = 3;
        internal const int LIBERA_LIBRARY_OTHER_ATTRIBUTES = 4;

        // liberafx/Playback.h
        internal const int LIBERA_ADVANCE_BY_MAXIMUM_SECONDS = 10;
        internal const int LIBERA_FRAME_ALL_STEPS = 1;
        internal const int LIBERA_FRAME_HOLD = 2;
        internal const int LIBERA_SPAWNABLE_RENDER_CONFIGURATION = 0;
        internal const int LIBERA_SPAWNABLE_GPU = 1;
        internal const int LIBERA_BUDGET_RUN = 0;
        internal const int LIBERA_BUDGET_HIDDEN = 1;
        internal const int LIBERA_BUDGET_STOPPED = 2;

        // liberafx/CustomNodes.h
        internal const int LIBERA_CUSTOM_EXECUTION_PARAMETER = 1;
        internal const int LIBERA_CUSTOM_EXECUTION_SIGNAL = 2;
        internal const int LIBERA_CUSTOM_MAX_INPUTS = 16;
        internal const int LIBERA_CUSTOM_MAX_OUTPUTS = 8;
        internal const int LIBERA_CUSTOM_MAX_BRANCHES = 8;

        // liberafx/GameIo.h
        internal const uint LIBERA_SIGNAL_VALUE_NUMERIC = 4294967295;
        internal const int LIBERA_QUEUE_REJECTED_RETRIES = 16;
        internal const int LIBERA_DISCONTINUITY_REATTACH = -1;
        internal const int LIBERA_DISCONTINUITY_TELEPORT = -2;
        internal const int LIBERA_DISCONTINUITY_CAMERA_CUT = -3;
        internal const int LIBERA_INSTANCE_SEED = 1;
        internal const int LIBERA_INSTANCE_TIME_SCALE = 2;
        internal const int LIBERA_INSTANCE_BUDGET_PRIORITY = 4;
        internal const int LIBERA_INSTANCE_HIDDEN = 8;
        internal const int LIBERA_INSTANCE_FROZEN = 16;
        internal const int LIBERA_GAME_TAG_HIDE = 0;
        internal const int LIBERA_GAME_TAG_HIDE_AND_FREEZE = 1;
        internal const int LIBERA_GAME_TAG_SHOW = 2;
        internal const int LIBERA_GAME_TAG_STOP = 3;
        internal const int LIBERA_STOP_KILLED = 0;
        internal const int LIBERA_STOP_SIGNALLED = 1;
        internal const int LIBERA_STOP_ALREADY_SIGNALLED = 2;
        internal const int LIBERA_GAME_STATE_HIDDEN = 1;
        internal const int LIBERA_GAME_STATE_FROZEN = 2;
        internal const int LIBERA_GAME_STATE_DISPLAY_HIDDEN = 4;
        internal const int LIBERA_GAME_STATE_STOPPED = 8;
        internal const int LIBERA_GAME_STATE_ENDING = 16;
        internal const int LIBERA_GAME_STATE_FINISHED = 32;

        // liberafx/Fields.h
        internal const int LIBERA_FLUID_READ_BY_CPU = 1;
        internal const int LIBERA_FLUID_READ_BY_GPU = 2;
        internal const int LIBERA_FIELD_SOURCE_GPU_POINTS = 0;
        internal const int LIBERA_FIELD_SOURCE_FLUID = 1;
        internal const int LIBERA_FIELD_SOURCE_PARTICLE_GRID = 2;
        internal const int LIBERA_FLUID_FIELD_NONE = -1;
        internal const int LIBERA_FLUID_FIELD_VELOCITY = 0;
        internal const int LIBERA_FLUID_FIELD_VELOCITY_SCRATCH = 1;
        internal const int LIBERA_FLUID_FIELD_STATE = 2;
        internal const int LIBERA_FLUID_FIELD_STATE_SCRATCH = 3;
        internal const int LIBERA_FLUID_FIELD_DIVERGENCE = 4;
        internal const int LIBERA_FLUID_FIELD_PRESSURE = 5;
        internal const int LIBERA_FLUID_FIELD_PRESSURE_SCRATCH = 6;
        internal const int LIBERA_FLUID_FIELD_PUBLISHED = 7;
        internal const int LIBERA_FLUID3D_MAXIMUM_CELLS = 1864135;
        internal const int LIBERA_FLUID_GRID_2D = 0;
        internal const int LIBERA_FLUID_GRID_3D = 1;
        internal const int LIBERA_FLUID_GRID_REUSED = 0;
        internal const int LIBERA_FLUID_GRID_ALLOCATED = 1;
        internal const int LIBERA_FLUID_GRID_DROPPED = 2;
        internal const int LIBERA_FLUID_GRID_FAILED = 3;

        // liberafx/GlobalGameIo.h
        internal const int LIBERA_GLOBAL_INPUT_PROPERTY = 0;
        internal const int LIBERA_GLOBAL_INPUT_SIGNAL = 1;
        internal const int LIBERA_GLOBAL_OUTPUT_SIGNAL = 2;

        // liberafx/Readbacks.h
        internal const int LIBERA_GPU_SOURCE_POINTS = 0;
        internal const int LIBERA_GPU_SOURCE_FLUID_GRID = 1;
        internal const int LIBERA_GPU_SOURCE_PARTICLE_GRID = 2;
        internal const int LIBERA_GPU_SOURCE_POINT_SET = 3;
        internal const int LIBERA_GPU_SOURCE_OF_PROGRAM = 0;
        internal const int LIBERA_GPU_SOURCE_OF_FLUID2D = 1;
        internal const int LIBERA_GPU_SOURCE_OF_FLUID3D = 2;

        // liberafx/renderer/Procedural.h
        internal const uint LIBERA_PROCEDURAL_NO_PART = 4294967295;
        internal const int LIBERA_PROCEDURAL_WROTE_VERTICES = 1;
        internal const int LIBERA_PROCEDURAL_WROTE_TRIANGLES = 2;
        internal const int LIBERA_PROCEDURAL_VERSION = 1;
        internal const int LIBERA_PROCEDURAL_MAX_VERTICES = 65536;
        internal const int LIBERA_PROCEDURAL_MAX_TRIANGLES = 131072;
        internal const int LIBERA_PROCEDURAL_MAX_ANIMATED_VERTICES = 16384;
        internal const int LIBERA_PROCEDURAL_MAX_ANIMATED_TRIANGLES = 32768;
        internal const int LIBERA_PROCEDURAL_MAX_COPIES = 64;
        internal const int LIBERA_PROCEDURAL_MAX_SUBDIVISION = 3;
        internal const int LIBERA_PROCEDURAL_MAX_WORK_BYTES = 33554432;
        internal const int LIBERA_PROCEDURAL_CAPPED = 1;
        internal const int LIBERA_PROCEDURAL_TANGENTS = 2;
        internal const int LIBERA_PROCEDURAL_ANIMATED = 4;
        internal const int LIBERA_PROCEDURAL_ANIMATED_BASE = 8;
        internal const int LIBERA_MOD_ENABLED = 1;
        internal const int LIBERA_MOD_CUSTOM_PIVOT = 2;
        internal const int LIBERA_MOD_RADIAL_ARRAY = 4;
        internal const int LIBERA_MOD_MIRROR_KEEP_ORIGINAL = 8;
        internal const int LIBERA_MOD_ANIMATED = 16;
        internal const int LIBERA_PROCEDURAL_CHANGED_VERTICES = 1;
        internal const int LIBERA_PROCEDURAL_CHANGED_INDICES = 2;
        internal const int LIBERA_PROCEDURAL_CHANGED_BOUNDS = 4;
        internal const int LIBERA_PROCEDURAL_CHANGED_PIVOT = 8;
        internal const int LIBERA_PIXEL_MAX_TEXTURES = 12;
        internal const int LIBERA_PROCEDURAL_KIND_MODEL = 0;
        internal const int LIBERA_PROCEDURAL_KIND_TEXTURE = 1;
        internal const int LIBERA_PROCEDURAL_KIND_MATERIAL = 2;
        internal const int LIBERA_PROCEDURAL_KIND_VERTEX_ANIMATION = 3;
        internal const int LIBERA_PROCEDURAL_KIND_ENGINE_TEXTURE = 4;
        internal const int LIBERA_PROCEDURAL_BLEND_ALPHA = 0;
        internal const int LIBERA_PROCEDURAL_BLEND_ADDITIVE = 1;
        internal const int LIBERA_PROCEDURAL_BLEND_OPAQUE = 2;
        internal const int LIBERA_PROCEDURAL_BLEND_MASKED = 3;
        internal const int LIBERA_PROCEDURAL_DOUBLE_SIDED = 1;
        internal const int LIBERA_PROCEDURAL_IGNORES_FOG = 2;

        // liberafx/renderer/Sprite.h
        internal const int LIBERA_CPU_SPRITE_GPU_LAYOUT_ROWS = 63;
        internal const int LIBERA_DRAW_SPRITE = 0;
        internal const int LIBERA_DRAW_MODEL = 1;
        internal const int LIBERA_DRAW_METABALL = 2;
        internal const int LIBERA_DRAW_RIBBON = 3;
        internal const int LIBERA_DRAW_DEBUG_TEXT = 4;
        internal const int LIBERA_DRAW_DEBUG_MODEL = 5;
        internal const int LIBERA_DRAW_DECAL = 6;
        internal const int LIBERA_DRAW_PROJECT = 7;
        internal const int LIBERA_DRAW_LIGHT = 8;
        internal const int LIBERA_DRAW_RADIAL_BLUR = 9;
        internal const int LIBERA_CPU_SPRITE_GPU_INPUT_SEED = 0;
        internal const int LIBERA_CPU_SPRITE_GPU_INPUT_ID = 1;
        internal const int LIBERA_CPU_SPRITE_GPU_INPUT_NORMALIZED_AGE = 2;
        internal const int LIBERA_CPU_SPRITE_GPU_INPUT_ORIENTATION = 3;
        internal const int LIBERA_CPU_SPRITE_GPU_INPUT_CUSTOM = 4;
        internal const int LIBERA_CPU_SPRITE_GPU_POSITION_NONE = 0;
        internal const int LIBERA_CPU_SPRITE_GPU_POSITION_PARTICLE = 1;
        internal const int LIBERA_CPU_SPRITE_GPU_POSITION_DRAWN_PARTICLE = 2;
        internal const int LIBERA_CPU_SPRITE_GPU_SIZE_NONE = 0;
        internal const int LIBERA_CPU_SPRITE_GPU_SIZE_PARTICLE = 1;
        internal const int LIBERA_CPU_SPRITE_GPU_SIZE_CONSTANT = 2;

        // liberafx/renderer/Ribbon.h
        internal const int LIBERA_RIBBON_MAX_FURTHER_VIEWS = 15;
        internal const uint LIBERA_RIBBON_OWN_STRIP = 4294967295;
        internal const int LIBERA_RIBBON_STRIP_BUILD = 0;
        internal const int LIBERA_RIBBON_STRIP_KEEP_LAST = 1;
        internal const int LIBERA_RIBBON_STRIP_NOTHING = 2;
        internal const uint LIBERA_RIBBON_NO_PART = 4294967295;
        internal const int LIBERA_RIBBON_MAX_POINTS = 4096;
        internal const int LIBERA_RIBBON_UV_STRETCH = 0;
        internal const int LIBERA_RIBBON_UV_TILE = 1;
        internal const int LIBERA_RIBBON_UV_THREE_SLICE_LENGTH = 2;
        internal const int LIBERA_RIBBON_UV_THREE_SLICE_RATIO = 3;
        internal const int LIBERA_RIBBON_UV_TILE_WORLD = 4;
        internal const int LIBERA_RIBBON_HISTORY_HEAD = 1;
        internal const int LIBERA_RIBBON_STRIP_CLOSED = 1;
        internal const int LIBERA_RIBBON_STRIP_FLAGS = 1;
        internal const int LIBERA_RIBBON_STRIP_TORN = 2;
        internal const int LIBERA_RIBBON_JOIN_ALL = 0;
        internal const int LIBERA_RIBBON_JOIN_OTHER_GROUP = 1;
        internal const int LIBERA_RIBBON_JOIN_SAME_GROUP = 2;
        internal const int LIBERA_RIBBON_CURVE_CATMULL_ROM = 0;
        internal const int LIBERA_RIBBON_CURVE_B_SPLINE = 1;
        internal const int LIBERA_RIBBON_CURVE_LINEAR = 2;
        internal const int LIBERA_RIBBON_TOPOLOGY_MAX_SUBDIVISIONS = 64;
        internal const int LIBERA_RIBBON_TOPOLOGY_CHAIN = 0;
        internal const int LIBERA_RIBBON_TOPOLOGY_TRAIL = 1;
        internal const int LIBERA_RIBBON_TOPOLOGY_RADIAL = 2;
        internal const int LIBERA_RIBBON_TOPOLOGY_SPATIAL = 3;
        internal const int LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH = 4;
        internal const int LIBERA_RIBBON_TOPOLOGY_PROPAGATION = 5;
        internal const int LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL = 6;
        internal const int LIBERA_RIBBON_TOPOLOGY_CUSTOM = 7;
        internal const int LIBERA_RIBBON_TOPOLOGY_POINT_ORDER = 8;
        internal const int LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES = 9;
        internal const int LIBERA_RIBBON_TOPOLOGY_MAX_NEIGHBORS = 64;
        internal const int LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES = 65536;
        internal const int LIBERA_RIBBON_TOPOLOGY_MAX_VALUE_FLOATS = 4096;
        internal const int LIBERA_TOPOLOGY_BACKEND_PARENT = 0;
        internal const int LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY = 1;
        internal const int LIBERA_TOPOLOGY_FALLBACK_NONE = 0;
        internal const int LIBERA_TOPOLOGY_FALLBACK_NO_COMPUTE = 1;
        internal const int LIBERA_TOPOLOGY_FALLBACK_RULE_NOT_ON_COMPUTE = 2;
        internal const int LIBERA_TOPOLOGY_FALLBACK_TOO_MANY_PARTICLES = 3;
        internal const int LIBERA_TOPOLOGY_FALLBACK_TRAIL_TOO_LARGE = 4;
        internal const int LIBERA_TOPOLOGY_FALLBACK_TRAIL_SLOTS_FULL = 5;
        internal const int LIBERA_TOPOLOGY_FALLBACK_COMPUTE_FAILED = 6;
        internal const int LIBERA_TOPOLOGY_FALLBACK_PARTICLE_VALUES = 7;
        internal const int LIBERA_TOPOLOGY_COMPUTE_MAX_NEIGHBOUR_PARTICLES = 8192;
        internal const int LIBERA_TOPOLOGY_COMPUTE_MAX_TRAIL_POINTS = 1048576;
        internal const int LIBERA_TOPOLOGY_KERNEL_TRAIL = 0;
        internal const int LIBERA_TOPOLOGY_KERNEL_NEIGHBORS = 1;
        internal const int LIBERA_TOPOLOGY_KERNEL_SEED = 2;
        internal const int LIBERA_TOPOLOGY_KERNEL_RELAX = 3;
        internal const int LIBERA_TOPOLOGY_KERNEL_COUNT = 4;
        internal const int LIBERA_TOPOLOGY_KERNEL_BUILD = 5;
        internal const int LIBERA_TOPOLOGY_COMPUTE_THREADS = 64;
        internal const int LIBERA_TOPOLOGY_COMPUTE_VERSION = 1;

        // liberafx/GpuWork.h
        internal const uint LIBERA_GPU_WORK_UNBOUND = 4294967295;
        internal const uint LIBERA_GPU_WORK_ROWS_OF = 2147483648;
        internal const int LIBERA_GPU_WORK_LIGHT_COUNT_WORDS = 12;
        internal const int LIBERA_GPU_WORK_MODULE_PARTICLE_SORT = 0;
        internal const int LIBERA_GPU_WORK_MODULE_INSTANCE_PARAMETERS = 1;
        internal const int LIBERA_GPU_WORK_MODULE_SPRITE_INSTANCES = 2;
        internal const int LIBERA_GPU_WORK_MODULE_MODEL_INSTANCES = 3;
        internal const int LIBERA_GPU_WORK_MODULE_RENDER_GRAPH = 4;
        internal const int LIBERA_GPU_WORK_MODULE_RENDER_GRAPH_BATCH = 5;
        internal const int LIBERA_GPU_WORK_MODULE_POINT_SET_PARTICLES = 6;
        internal const int LIBERA_GPU_WORK_MODULE_POINT_SET_TOPOLOGY = 7;
        internal const int LIBERA_GPU_WORK_MODULE_POINT_SET_INSTALL = 8;
        internal const int LIBERA_GPU_WORK_MODULE_DRAW_BOX = 9;
        internal const int LIBERA_GPU_WORK_MODULE_STRIP_BOX = 10;
        internal const int LIBERA_GPU_WORK_MODULE_CONSTRAINT = 11;
        internal const int LIBERA_GPU_WORK_MODULE_FIELD_REDUCE = 12;
        internal const int LIBERA_GPU_WORK_MODULE_FIELD_GATHER = 13;
        internal const int LIBERA_GPU_WORK_MODULE_TOPOLOGY = 14;
        internal const int LIBERA_GPU_WORK_MODULE_TOPOLOGY_CUSTOM = 15;
        internal const int LIBERA_GPU_WORK_MODULE_TOPOLOGY_INTERPOLATE = 16;
        internal const int LIBERA_GPU_WORK_MODULE_TOPOLOGY_RENDER = 17;
        internal const int LIBERA_GPU_WORK_MODULE_TOPOLOGY_SURFACE = 18;
        internal const int LIBERA_GPU_WORK_MODULE_METABALL = 19;
        internal const int LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND = 20;
        internal const int LIBERA_GPU_WORK_MODULE_REACH = 21;
        internal const int LIBERA_GPU_WORK_MODULE_PARTICLES = 22;
        internal const int LIBERA_GPU_WORK_MODULE_FAKE_LIGHT_ROWS = 24;
        internal const int LIBERA_GPU_WORK_MODULE_TOPOLOGY_JOINED = 25;
        internal const int LIBERA_GPU_WORK_MODULE_MIRRORED_MODELS = 26;
        internal const int LIBERA_GPU_WORK_MODULE_MODEL_PLACES = 27;
        internal const int LIBERA_GPU_WORK_MODULE_FLUID3D = 32;
        internal const int LIBERA_GPU_WORK_MODULE_FLUID3D_SURFACE_EVENTS = 33;
        internal const int LIBERA_GPU_WORK_MODULE_FLUID3D_VOLUME_TEXTURE = 34;
        internal const int LIBERA_GPU_WORK_MODULE_FLUID2D = 35;
        internal const int LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT = 36;
        internal const int LIBERA_GPU_WORK_MODULE_PROCEDURAL = 37;
        internal const int LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT_POINTS = 38;
        internal const int LIBERA_GPU_WORK_STEP_ALL = 0;
        internal const int LIBERA_GPU_WORK_STEP_SPAWN = 1;
        internal const int LIBERA_GPU_WORK_STEP_UPDATE = 2;
        internal const int LIBERA_GPU_WORK_POOLED_STEP = 0;
        internal const int LIBERA_GPU_WORK_POOLED_COPY = 1;
        internal const int LIBERA_GPU_WORK_POOLED_BLEND = 2;
        internal const int LIBERA_GPU_WORK_TOPOLOGY_ALL = 0;
        internal const int LIBERA_GPU_WORK_TOPOLOGY_STEP = 1;
        internal const int LIBERA_GPU_WORK_TOPOLOGY_FRAME = 2;
        internal const int LIBERA_GPU_WORK_CONSTRAINT_BEGIN = 0;
        internal const int LIBERA_GPU_WORK_CONSTRAINT_LINKS = 1;
        internal const int LIBERA_GPU_WORK_CONSTRAINT_SOLVE = 2;

        // liberafx/GpuFrame.h
        internal const int LIBERA_GPU_SYSTEM_PARTICLES = 0;
        internal const int LIBERA_GPU_SYSTEM_FLUID2D = 1;
        internal const int LIBERA_GPU_SYSTEM_FLUID3D = 2;
        internal const int LIBERA_GPU_FRAME_STOPPED = 1;
        internal const int LIBERA_GPU_FRAME_CLEAR = 2;
        internal const int LIBERA_GPU_FRAME_LAST = 1;
        internal const int LIBERA_GPU_FRAME_COPY = 2;
        internal const int LIBERA_GPU_FRAME_SNAPSHOT = 4;
        internal const int LIBERA_GPU_FRAME_MOST_CAMERAS = 1024;

        // liberafx/GpuPool.h
        internal const uint LIBERA_GPU_POOL_NONE = 4294967295;

        // liberafx/Numbers.h
        internal const int LIBERA_MAX_INSTANCES_PER_GROUP = 4096;
        internal const int LIBERA_MAX_TIME_SCALE = 1000000;
        internal const int LIBERA_MAX_BUDGET_VIEWS = 64;
        internal const int LIBERA_MAX_WORKER_THREADS = 15;
        internal const int LIBERA_CLIP_STEPS_PER_SECOND = 30;
        internal const int LIBERA_CLIP_TOLERANCE_US = 100;
        internal const int LIBERA_SHARED_POINTS_ASK_FRAMES = 30;
        internal const int LIBERA_SHARED_POINTS_WAIT_FRAMES = 60;
        internal const int LIBERA_BONE_SLOT_LOOK_AGAIN_FRAMES = 30;
        internal const int LIBERA_RENDER_VIEW_UNSEEN_MS = 5000;
        internal const int LIBERA_LOD_CAMERA_FORGET_FRAMES = 60;
        internal const int LIBERA_FAKE_LIGHT_IDLE_FRAMES = 120;
        internal const int LIBERA_CPU_SCENE_DEPTH_SIDE = 256;
        internal const int LIBERA_FLUID_GRID_IDLE_BYTES = 268435456;
        internal const int LIBERA_FLUID_SURFACE_CELLS = 128;
        internal const int LIBERA_RADIAL_BLUR_FEWEST_TAPS = 8;
        internal const int LIBERA_RADIAL_BLUR_DEFAULT_TAPS = 24;
        internal const int LIBERA_RADIAL_BLUR_MOST_TAPS = 48;

        // liberafx/Vm.h
        internal const int LIBERA_GENERATOR_SPAWN = 1;
        internal const int LIBERA_GENERATOR_STOP = 2;
        internal const int LIBERA_GENERATOR_DESTROY = 3;
        internal const int LIBERA_LIFECYCLE_ON_START = 1;
        internal const int LIBERA_LIFECYCLE_LIFE = 2;
        internal const int LIBERA_LIFECYCLE_DEFERRED_SIGNALS = 4;

        // liberafx/StateSignals.h
        internal const int LIBERA_STATE_GONE = 0;
        internal const int LIBERA_STATE_HIDDEN = 1;
        internal const int LIBERA_STATE_SHOWN = 2;
        internal const int LIBERA_STATE_PAUSED = 3;
        internal const int LIBERA_STATE_RESUMED = 4;
        internal const int LIBERA_GONE_NONE = 0;
        internal const int LIBERA_GONE_ENDED = 1;
        internal const int LIBERA_GONE_STOPPED = 2;
        internal const int LIBERA_GONE_OWNER = 3;
        internal const int LIBERA_GONE_FAILED = 4;
        internal const int LIBERA_GONE_SWITCHED_OFF = 5;

        // liberafx/Player.h
        internal const int LIBERA_PLAY_IDLE = 0;
        internal const int LIBERA_PLAY_LOADING = 1;
        internal const int LIBERA_PLAY_PLAYING = 2;
        internal const int LIBERA_PLAY_ENDING = 3;
        internal const int LIBERA_PLAY_FINISHED = 4;
        internal const int LIBERA_PLAY_FAILED = 5;
        internal const int LIBERA_PLAYER_EVENT_STATE = 0;
        internal const int LIBERA_PLAYER_EVENT_INSTANCE = 1;
        internal const int LIBERA_PLAYER_EVENT_SIGNAL = 2;
        internal const int LIBERA_PLAYER_EVENT_PROPERTY = 3;
        internal const int LIBERA_PLAYER_EVENT_GLOBAL_SIGNAL = 4;
        internal const int LIBERA_PLAYER_EVENT_ERROR = 5;
        internal const int LIBERA_PLAYER_EVENT_FINISHED = 6;
        internal const int LIBERA_FINISHED_ENDED = 0;
        internal const int LIBERA_FINISHED_STOPPED = 1;
        internal const int LIBERA_FINISHED_FAILED = 2;
        internal const int LIBERA_GAME_CALL_SET_PROPERTY = 0;
        internal const int LIBERA_GAME_CALL_CLEAR_PROPERTY = 1;
        internal const int LIBERA_GAME_CALL_SEND_SIGNAL = 2;

        // liberafx/PointSets.h
        internal const int LIBERA_FILL_OK = 0;
        internal const int LIBERA_FILL_NOT_CURVES = 1;
        internal const int LIBERA_FILL_NOT_FINITE = 2;
        internal const int LIBERA_FILL_TOO_MANY = 3;
        internal const int LIBERA_FILL_NO_SURFACE = 4;
        internal const int LIBERA_FILL_STRIP_CLOSED = 1;
        internal const int LIBERA_FILL_STRIP_PART = 2;

        // liberafx/renderer/DrawBatches.h
        internal const int LIBERA_DRAW_BATCH_MEMBER_DREW = 1;
        internal const int LIBERA_DRAW_BATCH_MEMBER_BOXED = 2;
        internal const int LIBERA_DRAW_BATCHES_LONE_DRAWS_ITSELF = 1;
        internal const int LIBERA_DRAW_BATCHES_MAXIMUM_MEMBERS = 1048576;
        internal const int LIBERA_DRAW_BATCH_CHANGED = 1;
        internal const int LIBERA_DRAW_BATCH_BOXED = 2;

        // liberafx/renderer/VertexAnimation.h
        internal const int LIBERA_VERTEX_ANIMATION_VERTICES = 0;
        internal const int LIBERA_VERTEX_ANIMATION_PIECES = 1;

        // liberafx/renderer/Project.h
        internal const int LIBERA_RENDERER_FRAME_HAS_CAMERA = 1;
        internal const int LIBERA_RENDERER_FRAME_HAS_BOUNDS = 2;
        internal const int LIBERA_RENDERER_SPACE_NONE = 0;
        internal const int LIBERA_RENDERER_SPACE_POSITION = 1;
        internal const int LIBERA_RENDERER_SPACE_DIRECTION = 2;
        internal const int LIBERA_RENDERER_SPACE_VECTOR = 3;
        internal const int LIBERA_RENDERER_SPACE_LENGTH = 4;
        internal const int LIBERA_RENDERER_CALL_BEGIN = 0;
        internal const int LIBERA_RENDERER_CALL_DRAW = 1;
        internal const int LIBERA_RENDERER_CALL_END = 2;

        // liberafx/renderer/Light.h
        internal const int LIBERA_LIGHTS_NONE = 0;
        internal const int LIBERA_LIGHTS_FAKE = 1;
        internal const int LIBERA_LIGHTS_ENGINE = 2;
        internal const int LIBERA_MAX_CAMERA_LIGHTS = 65536;

        // liberafx/Statistics.h
        internal const int LIBERA_PROFILE_EVENT_LOAD = 0;
        internal const int LIBERA_PROFILE_EVENT_INITIALIZE = 1;
        internal const int LIBERA_PROFILE_EVENT_CLEANUP = 2;
        internal const int LIBERA_PROFILE_EVENT_SCHEDULE = 3;
        internal const int LIBERA_PROFILE_EVENT_EVALUATE = 4;
        internal const int LIBERA_PROFILE_EVENT_NODE = 5;
        internal const int LIBERA_PROFILE_EVENT_SIGNAL = 6;
        internal const int LIBERA_PROFILE_EVENT_BIND = 7;
        internal const int LIBERA_PROFILE_EVENT_READ_VALUE = 8;
        internal const int LIBERA_PROFILE_EVENT_READ_PARAMETER = 9;
        internal const int LIBERA_PROFILE_EVENT_WRITE_PARAMETER = 10;
        internal const int LIBERA_PROFILE_EVENT_RENDER_SUBMIT = 11;
        internal const int LIBERA_PROFILE_EVENT_COUNT = 12;
        internal const uint LIBERA_PROFILE_NO_NODE = 4294967295;
        internal const int LIBERA_STATISTICS_CPU_SPAWNS = 0;
        internal const int LIBERA_STATISTICS_CPU_EVENTS = 1;
        internal const int LIBERA_STATISTICS_CPU_SIGNALS = 2;
        internal const int LIBERA_STATISTICS_FIELD_TRUNCATIONS = 3;
        internal const int LIBERA_STATISTICS_PARTICLE_FIELD_TRUNCATIONS = 4;
        internal const int LIBERA_STATISTICS_FLUID_DROPS = 5;
        internal const int LIBERA_STATISTICS_VISIBILITY_SKIPS = 6;
        internal const int LIBERA_STATISTICS_QUALITY_STOP_SPAWNS = 7;
        internal const int LIBERA_STATISTICS_SIGNAL_VALUE_REJECTS = 8;
        internal const int LIBERA_STATISTICS_GROUP_INSTANCE_REJECTS = 9;
        internal const int LIBERA_STATISTICS_GROUP_MEMORY_REJECTS = 10;
        internal const int LIBERA_STATISTICS_SIGNAL_PROPERTY_DROPS = 11;
        internal const int LIBERA_STATISTICS_RENDERER_MISSING = 12;
        internal const int LIBERA_STATISTICS_GPU_EVENT_SPAWNS = 13;
        internal const int LIBERA_STATISTICS_COUNTER_COUNT = 14;
        internal const int LIBERA_STATISTICS_COUNTER_SLOTS = 16;
        internal const int LIBERA_LIMIT_TEMPORARY = 0;
        internal const int LIBERA_LIMIT_GUARD = 1;
        internal const int LIBERA_LIMIT_CONSTRAINT = 2;
        internal const int LIBERA_CPU_BATCH_FALLBACK_NONE = 0;
        internal const int LIBERA_CPU_BATCH_FALLBACK_NOT_RUN = 1;
        internal const int LIBERA_CPU_BATCH_FALLBACK_DISABLED = 2;
        internal const int LIBERA_CPU_BATCH_FALLBACK_GAME_IO = 3;
        internal const int LIBERA_CPU_BATCH_FALLBACK_ENUM_SELECT = 4;
        internal const int LIBERA_CPU_BATCH_FALLBACK_LOGICAL = 5;
        internal const int LIBERA_CPU_BATCH_FALLBACK_BRANCH_GUARD = 6;
        internal const int LIBERA_CPU_BATCH_FALLBACK_STATEFUL_NODE = 7;
        internal const int LIBERA_CPU_BATCH_FALLBACK_CUSTOM_NODE_STATE = 8;
        internal const int LIBERA_CPU_BATCH_FALLBACK_PARTICLE_READ = 9;
        internal const int LIBERA_CPU_BATCH_FALLBACK_OPERATION = 10;
        internal const int LIBERA_CPU_BATCH_FALLBACK_SIGNAL_FLOW = 11;
        internal const int LIBERA_CPU_BATCH_FALLBACK_BOUND_CUSTOM_INPUT = 12;
        internal const int LIBERA_CPU_BATCH_FALLBACK_COLUMNS = 13;
        internal const int LIBERA_CPU_BATCH_FALLBACK_OUT_OF_MEMORY = 14;
        internal const int LIBERA_CPU_BATCH_FALLBACK_SPAWN_NEEDS_UPDATE = 15;
        internal const int LIBERA_CPU_BATCH_FALLBACK_EVENTS = 16;
        internal const int LIBERA_CPU_BATCH_FALLBACK_VALUE_ERROR = 17;
        internal const int LIBERA_CPU_BATCH_FALLBACK_TIME_CONTEXT = 18;
        internal const int LIBERA_CPU_BATCH_FALLBACK_COUNT = 19;
        internal const int LIBERA_CPU_GROUP_FALLBACK_NONE = 0;
        internal const int LIBERA_CPU_GROUP_FALLBACK_NOT_RUN = 1;
        internal const int LIBERA_CPU_GROUP_FALLBACK_DISABLED = 2;
        internal const int LIBERA_CPU_GROUP_FALLBACK_ONE_THREAD = 3;
        internal const int LIBERA_CPU_GROUP_FALLBACK_SMALL = 4;
        internal const int LIBERA_CPU_GROUP_FALLBACK_PROJECT_CUSTOM_NODE = 5;
        internal const int LIBERA_CPU_GROUP_FALLBACK_PHASE_TIMERS = 6;
        internal const int LIBERA_CPU_GROUP_FALLBACK_COUNT = 7;

        // liberafx/Live.h
        internal const int LIBERA_DEBUG_VALUE_NUMERIC = 0;
        internal const int LIBERA_DEBUG_VALUE_COLOR = 1;
        internal const int LIBERA_DEBUG_VALUE_INT32 = 2;
        internal const int LIBERA_DEBUG_VALUE_UNAVAILABLE = 3;
        internal const int LIBERA_PREVIEW_FRAME_PROGRAM = 1;
        internal const int LIBERA_PREVIEW_FRAME_PLAYBACK = 2;
        internal const int LIBERA_PREVIEW_FRAME_COMPILE_ERROR = 3;
        internal const int LIBERA_PREVIEW_FRAME_CONTROL = 4;
        internal const int LIBERA_PREVIEW_FRAME_SCENE = 5;
        internal const int LIBERA_PREVIEW_FLAG_PLAYING = 1;
        internal const int LIBERA_PREVIEW_ACCEPT = 0;
        internal const int LIBERA_PREVIEW_STALE = 1;
        internal const int LIBERA_PREVIEW_RESYNC = 2;
        internal const int LIBERA_PREVIEW_CLOCK_DONE = 0;
        internal const int LIBERA_PREVIEW_CLOCK_RESTART = 1;
        internal const int LIBERA_PREVIEW_CLOCK_STEP = 2;

        // liberafx/Base.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_abi_version();

        // liberafx/Math.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_coordinate_convert(NativeCoordinateBasis* basis, uint kind, uint toHost, double* source, uint width, double* destination);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_math_determinism_check(out NativeMathDeterminismReport outReport);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_curve_sample(NativeCurveKey* keys, uint keyCount, double* times, double* values, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_curve_expand_weighted(NativeCurveKey* keys, uint keyCount, NativeCurveKey* expanded, uint* sourceKeys, uint capacity, out uint outExpandedCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_random_word(uint seed, uint sampleIndex, uint stream);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern double libera_random_unit(uint seed, uint sampleIndex, uint stream);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_random_instance_system_seed(uint systemSeed, uint instanceSeed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_random_particle_seed(uint systemSeed, ulong id);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_random_initial_game_seed();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_random_play_seed(uint gameSeed, uint counter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_random_truly_random_seed(uint start, uint counter);

        // liberafx/Collision.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_scene_depth(ulong world, NativeSceneDepthImage* image, NativeCoordinateBasis* basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_uses_scene_depth(ulong host, out uint outUses);

        // liberafx/renderer/Draw.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_post_process_modules(ulong host, double* cameraToWorld, double* projection, NativePostProcessModule* entries, uint capacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_post_process_merge_modules(NativePostProcessModule* entries, uint count, float* weights, uint weightCount, NativePostProcessModule* merged, uint capacity, out uint outMergedCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_radial_blur_points(ulong host, double* cameraToWorld, double* projection, NativeRadialBlurPoint* points, uint capacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_has_radial_blur_cards(ulong host, out uint outPresent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_radial_blur_merge_points(NativeRadialBlurPoint* points, uint count, float weight, NativeRadialBlurPoint* merged, uint capacity, out uint outMergedCount, float* summary);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_radial_blur_rows(NativeRadialBlurPoint* points, uint count, float* rows);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_target_slots_convert(byte* json, ulong byteCount, byte* block, uint capacity, out uint outSize, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_target_slots_view(byte* block, ulong byteCount, NativeRenderTargetSlot* slots, uint capacity, out uint outCount, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern float libera_render_target_slot_scale(double scale);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_material_parameter_constants(NativeMaterialParameterPass* pass, NativeMaterialParameterBlock* blocks, uint blockCount, out NativeMaterialParameterConstants outConstants);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_describe(byte* bytes, ulong byteCount, uint includePreview, uint featureLevel, out IntPtr outDescription, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_render_description(ulong host, uint scope, uint includePreview, uint featureLevel, out IntPtr outDescription, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_render_description_destroy(IntPtr description);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_info(IntPtr description, ref NativeRenderDescriptionInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_render_view(IntPtr description, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw(IntPtr description, uint draw, ref NativeDrawInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_string(IntPtr description, uint draw, uint which, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_list_count(IntPtr description, uint draw, uint list, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_input(IntPtr description, uint draw, uint list, uint index, ref NativeDrawInput outInput);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_resource(IntPtr description, uint draw, uint list, uint index, ref NativeDrawResource outResource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_list_string(IntPtr description, uint draw, uint list, uint index, uint part, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_values(IntPtr description, uint draw, uint list, IntPtr destination, ulong capacity, out ulong outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_lod_bands(IntPtr description, uint tier, double* destination, ulong capacity, out ulong outCount, out double outHysteresis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_lod_default_tier(IntPtr description, out uint outTier);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_level_count(IntPtr description, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_levels_entry(IntPtr description, uint index, out int outEntry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_may_share_batch(IntPtr description, uint index, uint gpuParticles, out uint outMay);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_levels_create(IntPtr description, out IntPtr outLevels);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_lod_levels_destroy(IntPtr levels);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_views_create(out IntPtr outViews);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_lod_views_destroy(IntPtr views);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_reach(NativeLodDraw* draw, out uint outReach);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_look(IntPtr views, NativeLodDraw* draw, ulong view, double distance, double unitsPerMetre, ulong frame, double seconds, uint oncePerFrame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_sees(IntPtr views, NativeLodDraw* draw, ulong view, out uint outDrawn, double* outFade);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_seen(IntPtr views, NativeLodDraw* draw, ulong frame, out uint outSeen);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_groups(IntPtr views, NativeLodDraw* draw, ulong since, ulong* outKeys, uint* outGroups, uint capacity, out uint outViews, double* outValues, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_preview_distance(IntPtr views, double metres);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_decide_again(IntPtr views);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_end_frame(IntPtr views, ulong frame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_lod_forget(IntPtr views, ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_visibility_create(out ulong outTracker);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_visibility_release(ulong tracker);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_visibility_update(ulong tracker, ulong draw, byte seenLastFrame, out byte outBuild);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_visibility_mark_off(ulong tracker, ulong draw);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_visibility_begin_frame(ulong tracker, ulong frame, byte enabled);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_visibility_counters(ulong tracker, ulong draw, out NativeDrawVisibilityCounters outCounters);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_visibility_totals(ulong tracker, out NativeDrawVisibilityCounters outCounters);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_bounds_resolve(uint mode, double padding, double* center, double* extent, double* axes, double* owner, double* cameras, uint cameraCount, double* instance, double* measured, double* @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_drawn_box_add(ref NativeDrawnBoxSeen inOutSeen, uint* words, double* camera);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_view_valid_name(byte* name, ulong length, out uint outValid);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_view_of_play(byte* scopeView, ulong scopeViewLength, byte* playView, ulong playViewLength, out uint outPlay);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_view_camera_draws(byte* scopeView, ulong scopeViewLength, byte* cameraViews, ulong cameraViewsLength, out uint outDraws);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_view_camera_names(byte* cameraViews, ulong cameraViewsLength, ulong* names, uint capacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_view_stereo_centre(double* left, double* right, double* @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_view_same(double* a, double* aProjection, double* b, double* bProjection, double tolerance, out uint outSame);

        // liberafx/Gpu.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_gpu_system_stopped(ulong host, byte* containerId, byte* systemId, out byte outStopped);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_particle_layout(ref NativeGpuParticleLayout outLayout);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_particle_storage_bytes(uint capacity, uint particleLayout, out ulong outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_particle_valid_attribute(uint slot, uint type, uint particleLayout, out uint outValid);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_particle_presentation(uint capacity, uint particleLayout, uint maxDimension, out uint outStride, out uint outColumns);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_read(byte* gpu, ulong gpuBytes, byte* renderConfiguration, ulong renderConfigurationBytes, uint featureLevel, out IntPtr outPayload, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_gpu_payload(ulong host, uint scope, uint featureLevel, out IntPtr outPayload, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_gpu_payload_destroy(IntPtr payload);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_gpu_programs(ulong host, uint featureLevel, uint options, uint* outKernels, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_unprepared_text(ulong host, uint featureLevel, byte* asset, byte* call, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_info(IntPtr payload, ref NativeGpuPayloadInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_program(IntPtr payload, uint program, ref NativeGpuProgramInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern byte* libera_gpu_batch_fallback_name(uint fallback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_kernel(IntPtr payload, uint program, uint stage, ref NativeGpuKernelInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_renderer(IntPtr payload, uint program, uint renderer, ref NativeGpuRendererInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_renderer_input(IntPtr payload, uint program, uint renderer, uint list, uint index, ref NativeDrawInput outInput);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_renderer_resource(IntPtr payload, uint program, uint renderer, uint list, uint index, ref NativeDrawResource outResource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_renderer_list_string(IntPtr payload, uint program, uint renderer, uint list, uint index, uint part, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_topology(IntPtr payload, uint program, uint draw, ref NativeGpuTopologyInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_draw_levels_entry(IntPtr payload, uint program, uint kind, uint index, out int outEntry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_topology_input(IntPtr payload, uint program, uint draw, uint list, uint index, ref NativeDrawInput outInput);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_topology_resource(IntPtr payload, uint program, uint draw, uint list, uint index, ref NativeDrawResource outResource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_topology_list_string(IntPtr payload, uint program, uint draw, uint list, uint index, uint part, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_fluid(IntPtr payload, uint volume, uint fluid, ref NativeGpuFluidInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_fluid2d_settings(IntPtr payload, uint fluid, ref NativeGpuFluid2DSettings outSettings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_fluid3d_settings(IntPtr payload, uint fluid, ref NativeGpuFluid3DSettings outSettings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_generated_draw_binding(IntPtr payload, uint index, ref NativeGpuGeneratedDrawBinding outBinding);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_string(IntPtr payload, uint which, uint owner, uint index, uint part, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_values(IntPtr payload, uint which, uint owner, uint index, IntPtr destination, ulong capacity, out ulong outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_text(IntPtr payload, uint which, uint owner, uint index, uint part, out byte* outText, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_list(IntPtr payload, uint which, uint owner, uint index, out IntPtr outValues, out ulong outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_set_project_operators(byte* block, ulong byteCount, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_project_shaders_identity(byte* block, ulong byteCount, byte* shipped, ulong shippedCapacity, byte* table, ulong tableCapacity, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_node_pack_notice(IntPtr payload, uint program, uint index, byte* effect, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_pure_operation(uint* instruction, uint* operands, uint* constants, uint constantWords, uint* result);

        // liberafx/Constraints.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_constraints(IntPtr payload, uint program, uint constraint, ref NativeGpuConstraints outConstraints);

        // liberafx/Package.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_program_release(ulong program);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_asset_override_count(out uint outCount, out ulong outRevision);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_asset_override_copy_for_package(byte* package, ulong packageByteCount, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_asset_override_copy(byte* assetId, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_asset_override_register(byte* package, ulong byteCount, byte* engine, ulong engineLength, byte* label, ulong labelLength, IntPtr hasAsset, IntPtr user, byte* outAssetId, byte* error, ulong errorCapacity, out ulong outErrorBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_asset_override_revoke(byte* assetId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_asset_override_revoke_all(out uint outRemoved);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_asset_override_info(uint index, ref NativeAssetOverrideInfo @out, byte* label, ulong labelCapacity, out ulong outLabelBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_with_asset_id(byte* package, ulong byteCount, byte* assetId, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_engine_asset_count(byte* package, ulong byteCount, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_engine_asset(byte* package, ulong byteCount, uint index, out uint outKind, byte* path, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_runtime_profile_parse(byte* text, uint length, out ulong outProfile, byte* error, uint errorCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_runtime_profile_release(ulong profile);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_profile_offer(byte* text, uint length, ulong by, byte* source, out ulong outProfile, byte* message, uint messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_profile_gone(ulong by);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_runtime_profile_limit(ulong profile, uint limit, byte tier, out ulong outValue, out byte outFound);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_runtime_profile_default_tier(ulong profile, out byte outTier, out byte outFound);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_runtime_profile_name(ulong profile, byte* buffer, uint capacity, out uint outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_runtime_profile_warnings(ulong profile, byte* buffer, uint capacity, out uint outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern ulong libera_package_readings();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_read_info(byte* bytes, ulong byteCount, ref NativePackageInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_may_be_imported(byte* bytes, ulong byteCount, byte* engine, byte* text, uint capacity, out uint outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern byte* libera_package_no_longest_lifetime();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_seed_source(byte* bytes, ulong byteCount, out uint outSource, out byte outTakesShared, out byte outTakesTrulyRandom);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_read_dependency(byte* bytes, ulong byteCount, uint index, ref NativePackageDependency outDependency);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_read_game_io_port(byte* bytes, ulong byteCount, uint index, ref NativePackageGameIoPort outPort);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_read_needs(byte* bytes, ulong byteCount, byte* renderer, out uint outNeeds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_read_library_slot(byte* bytes, ulong byteCount, uint index, ref NativeLibrarySlot outSlot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_package_bind_library(byte* bytes, ulong byteCount, uint index, byte* library, ulong libraryByteCount, byte* @out, ulong outCapacity, out uint outFit, ref NativeLibraryColumn outColumn);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_bundle_read_info(byte* bytes, ulong byteCount, out uint outEntryCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_bundle_read_entry(byte* bytes, ulong byteCount, uint index, ref NativeBundleEntry outEntry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_library_read_info(byte* bytes, ulong byteCount, ref NativeLibraryInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_library_register(byte* bytes, ulong byteCount, byte* key);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_library_unregister(byte* key);

        // liberafx/Playback.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_pool_create(byte* bytes, ulong byteCount, NativeSpawnableHostPoolOptions* options, out ulong outPool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_pool_acquire(ulong pool, out ulong outHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_pool_stats(ulong pool, out NativeSpawnableHostPoolStats outStats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_pool_release(ulong pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_create(uint maximumEffects, ulong workerThreads, out ulong outWorld);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_advance(ulong world, NativeEffectFrame* frames, uint count, double worldDelta);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_pass_time(ulong world, double delta, out uint outLeft);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_release(ulong world);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_claim_owner_thread(ulong world);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_worker_safe(ulong host, out uint outSafe);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_execution_capabilities(ulong host, out uint outFlags);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_time_scale(ulong host, double ratio);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_seed(ulong host, uint seed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_instance_seed(ulong host, out uint outSeed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_truly_random_seed(ulong host, uint seed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_shared_seed(ulong host, uint seed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_system_seed(ulong host, byte* systemId, uint instanceSeed, out uint outSeed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_time_snapshot(ulong host, out NativeEffectTimeSnapshot outSnapshot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_create(byte* bytes, ulong byteCount, uint maxActivePerTemplate, ulong memoryBudgetBytesPerTemplate, uint eventCapacity, uint instructionBudget, out ulong outHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_release(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_advance(ulong host, double time, double frameDelta);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_advance_by(ulong host, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_dispatch_signal(ulong host, byte* nodeId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_owner_matrix(ulong host, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_origin(ulong host, double* hostPosition);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_get_origin(ulong host, double* effectOut, double* hostOut, out uint outFixed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_coordinate_basis(ulong host, NativeCoordinateBasis* basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_quality(ulong host, byte availability, byte tier, byte source, ulong frameSerial);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_quality_tier(ulong host, out int outTier);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_renderer(ulong host, byte* rendererId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_feature_level(ulong host, out uint outLevel);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_renderer_warning(ulong host, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_node_parameter(ulong host, byte* containerId, byte* nodeId, uint inputSlot, uint component, byte isInt32, int intValue, double floatValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_apply_parameter_delta(ulong host, byte* jsonUtf8, ulong length);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_finish(ulong host, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_finish_state(ulong host, double* outValues);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_stop(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_force_terminate(ulong host, uint scopeKind, byte* containerId, ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scope_clock(ulong host, uint scopeKind, byte* containerId, ulong instance, out NativeScopeClock outClock);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scope_pause(ulong host, uint scopeKind, byte* containerId, ulong instance, out NativeScopePause outPause);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_notify_end_request(ulong host, uint scopeKind, byte* containerId, ulong instance, byte* userSignalNodeId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fixed_step_info(ulong host, out NativeFixedStepInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_gpu_step(ulong host, byte* containerId, ulong instance, uint step, out NativeGpuStep outStep);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_render_interpolation(ulong host, int on);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_render_interpolation(ulong host, out int outOn);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_render_blend(ulong host, out double outBlend);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fixed_step_value(ulong host, byte* containerId, ulong instance, byte* nodeId, uint step, out NativeValue outValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_gpu_birth_spread(ulong host, byte* containerId, ulong instance, byte* systemId, uint step, float* outRows, out int outSpread);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_root_value(ulong host, byte* nodeId, out NativeValue outValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_child_value(ulong host, byte* containerId, ulong instance, byte* nodeId, out NativeValue outValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_instance_matrix(ulong host, byte* containerId, ulong instance, double* effectOut);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_instance_position(ulong host, byte* containerId, ulong instance, double* hostOut);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scope_emission_end(ulong host, uint scopeKind, byte* containerId, ulong instance, out double outEndTime);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_next_event(ulong host, out NativeSpawnableHostEvent outEvent, out uint outHasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_active_count(ulong host, out ulong outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_root_finished(ulong host, out uint outFinished);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_template_count(ulong host, out ulong outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_template_id(ulong host, ulong index, byte* outContainerId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_template_payload(ulong host, byte* containerId, uint kind, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_root_payload(ulong host, uint kind, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_plan_hold(byte* bytes, ulong byteCount, out IntPtr outPlan);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_plan_hold_imported(byte* bytes, ulong byteCount, byte* name, out IntPtr outPlan, byte* text, uint capacity, out uint outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_effect_plan_release(IntPtr plan);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_plan_bind(IntPtr plan, NativeBoundLibrary* libraries, uint count, out IntPtr outPlan, out uint outSlot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_plan_copy_bytes(IntPtr plan, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_plan_read_ahead(IntPtr plan, uint featureLevel, uint includePreview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_vertex_animation(ulong host, byte* key, out IntPtr outAnimation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_create(out ulong outCache);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_release(ulong cache);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_prepare(ulong cache, IntPtr plan, uint capacity, uint preparationWorkers, NativeSpawnableHostOptions* host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern byte* libera_prepared_cache_take_refusal(ulong cache);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_acquire(ulong cache, IntPtr plan, uint capacity, uint preparationWorkers, NativeSpawnableHostOptions* host, out ulong outHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_acquire_compatible(ulong cache, IntPtr plan, NativeSpawnableHostOptions* host, out ulong outHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_clear(ulong cache);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_set_limits(ulong cache, uint maximumCapacity, uint growthChunk, ulong memoryBudgetBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_stats(ulong cache, ref NativePreparedCacheStats outStats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_trim(ulong cache, uint keep);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_set_idle_trim(ulong cache, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_update(ulong cache);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_use_profile(ulong cache, ulong profile, byte tier);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_worker_threads_create(uint workers, out ulong outThreads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_worker_threads_main(ulong threads, uint index);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_worker_threads_stop(ulong threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_worker_threads_release(ulong threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_prepared_cache_set_threads(ulong cache, NativeThreads* threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_read_at_load(byte* bytes, ulong byteCount, byte* name, uint imported, uint pictures, uint includePreview, byte* renderer, NativeThreads* threads, out IntPtr outHandle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_effect_at_load_release(IntPtr handle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_pool_create_ex(byte* bytes, ulong byteCount, NativeSpawnableHostPoolOptions* options, NativeThreads* threads, out ulong outPool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_create_ex(NativeEffectWorldOptions* options, out ulong outWorld);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_stats(ulong world, ref NativeEffectWorldStats outStats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_runtime_profile_apply_host(ulong profile, byte tier, ref NativeSpawnableHostOptions inOutOptions);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_runtime_profile_apply_world(ulong profile, byte tier, ref NativeEffectWorldOptions inOutOptions);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_views(ulong world, double* positions, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_profile_budget(ulong world, ulong profile);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_budget_usage(ulong world, out NativeBudgetUsage @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_budget_groups(ulong world, out uint outGroups, out uint outTier);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_budget_group_usage(ulong world, uint index, out NativeBudgetGroupUsage @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_budget(ulong host, out NativeBudgetReport @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_budget_priority(ulong host, int priority, uint overridePriority);

        // liberafx/CustomNodes.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_custom_nodes_register(NativeCustomNodeDescriptor* descriptors, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_custom_nodes_count(out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_create_ex(byte* bytes, ulong byteCount, NativeSpawnableHostOptions* options, out ulong outHost);

        // liberafx/GameIo.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_signal_values_per_frame(ulong host, uint limit);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_signal_values_per_frame(ulong host, out uint outLimit);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_configure(ulong instance, uint eventCapacity, byte* containerId, ulong instanceId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_set_property(ulong instance, byte* name, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_set_owner_matrix(ulong instance, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_start(ulong instance, double time, byte* onStartNodeId, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_update(ulong instance, double time);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_fire_signal(ulong instance, byte* name, double time, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_fire_signal_value(ulong instance, byte* name, double* values, uint width, double time, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_publish_properties(ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_io_next_event(ulong instance, out NativeGameIoEvent outEvent, out uint outHasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fire_game_signal(ulong host, byte* name);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fire_game_signal_value(ulong host, byte* name, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_game_property(ulong host, byte* name, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_get_game_property(ulong host, byte* name, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_clear_game_property(ulong host, byte* name);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_start_game_property(ulong host, byte* name, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_instance_target(ulong host, byte* containerId, ulong instance, out ulong outGeneration);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_instance_property(ulong host, ulong generation, byte* containerId, ulong instance, byte* name, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_get_instance_property(ulong host, ulong generation, byte* containerId, ulong instance, byte* name, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fire_instance_signal(ulong host, ulong generation, byte* containerId, ulong instance, byte* name);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fire_instance_signal_value(ulong host, ulong generation, byte* containerId, ulong instance, byte* name, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_instance_game_io_port_name(ulong host, byte* containerId, uint index, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_game_spatial_property(ulong host, byte* name, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_deliveries(ulong host, out uint outMarks);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_next_game_io_event(ulong host, out NativeGameIoEvent outEvent, out uint outHasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_game_io_event_property(ulong host, NativeGameIoEvent* @event, byte* name, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_output_signal_names(ulong host, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_no_graphics_warning(ulong host, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_game_io_port_name(ulong host, uint index, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_create(out IntPtr @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_frame_inputs_destroy(IntPtr inputs);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_set_settings(IntPtr inputs, NativeFrameInputSettings* settings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_reset(IntPtr inputs);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_begin_frame(IntPtr inputs);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_set_camera(IntPtr inputs, byte* view, ulong viewLength, NativeCameraSample* sample);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_set_camera_by_id(IntPtr inputs, ulong view, NativeCameraSample* sample);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_set_owner(IntPtr inputs, double* transform, ulong parentIdentity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_set_light(IntPtr inputs, NativeSceneLight* light);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_report_discontinuity(IntPtr inputs, int kind);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_report_jump(IntPtr inputs, double* previous, double* next, int kind);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_publish(IntPtr inputs, ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_advance(IntPtr inputs, ulong host, double time, double frameDelta, IntPtr drain, IntPtr user);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_camera_views(ulong host, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_needs_game_camera(ulong host, out uint outNeeded);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_needs_light(ulong host, out uint outNeeded);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_state(IntPtr inputs, byte* view, ulong viewLength, out uint outCut, out uint outDiscontinuity, out int outDiscontinuityKind);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_frame_inputs_put_elsewhere(IntPtr inputs, out uint outPutElsewhere);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_emission_window(ulong host, uint scopeKind, byte* containerId, ulong instanceId, double stepStart, double scopeStart, double now, out uint outOpen, out double outSeconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_pool_acquire_with_options(ulong pool, NativeInstanceOptions* options, out ulong outHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_game_tags(ulong host, NativeTagContainer* tags);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_game_tag_count(ulong host, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_game_tag(ulong host, uint index, byte* buffer, uint capacity, out uint outLength);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_hidden(ulong host, uint hidden);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_frozen(ulong host, uint frozen);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_game_state(ulong host, out uint outFlags);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_stop_with_signal(ulong host, byte* signal, out uint outOutcome);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_matches_game_tags(ulong host, NativeTagQuery* query, out uint outMatches);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_apply_game_tag_operation(ulong host, uint operation, byte* signal, out uint outOutcome);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_find_by_game_tags(ulong world, NativeTagQuery* query, ulong* outHosts, uint capacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_apply_game_tags(ulong world, NativeTagQuery* query, uint operation, byte* signal, out NativeGameTagResult outResult);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern ulong libera_name_id(byte* name, ulong length);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern ulong libera_shared_name(byte* name, ulong length);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_game_property_by_id(ulong host, ulong nameId, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_game_spatial_property_by_id(ulong host, ulong nameId, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_get_game_property_by_id(ulong host, ulong nameId, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_clear_game_property_by_id(ulong host, ulong nameId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fire_game_signal_by_id(ulong host, ulong nameId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fire_game_signal_value_by_id(ulong host, ulong nameId, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_instance_property_by_id(ulong host, ulong generation, byte* containerId, ulong instance, ulong nameId, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_get_instance_property_by_id(ulong host, ulong generation, byte* containerId, ulong instance, ulong nameId, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fire_instance_signal_by_id(ulong host, ulong generation, byte* containerId, ulong instance, ulong nameId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fire_instance_signal_value_by_id(ulong host, ulong generation, byte* containerId, ulong instance, ulong nameId, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_stop_with_signal_by_id(ulong host, ulong signalId, out uint outOutcome);

        // liberafx/Particles.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read(ulong host, byte* containerId, ulong instanceId, byte* systemId, uint first, NativeCpuParticleSnapshot* snapshots, NativeCpuParticleTiming* timings, uint capacity, out uint outWritten);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_count(ulong host, byte* systemId, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_at(ulong host, byte* systemId, uint index, out NativeCpuParticleSnapshot @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_timing(ulong host, byte* containerId, ulong instanceId, byte* systemId, uint index, out double outAge, out double outLife);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_count(ulong host, byte* containerId, ulong instanceId, byte* systemId, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_at(ulong host, byte* containerId, ulong instanceId, byte* systemId, uint index, out NativeCpuParticleSnapshot @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_drops(ulong host, out ulong outSpawns, out ulong outEvents, out ulong outSignals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_places(ulong host, byte* containerId, ulong instanceId, byte* systemId, uint first, NativeCpuParticlePlace* places, uint capacity, out uint outWritten);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_cpu_particle_place_entries(ref NativeCpuParticlePlaceMember inOutMember, uint tables, ulong frame, NativeCpuParticlePlace* places, uint count, NativeCpuParticlePlaceEntry* entries, ref uint inOutFirst);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_drawn_places_create(out IntPtr outPlaces);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_drawn_places_destroy(IntPtr places);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_drawn_places_frame(IntPtr places, ulong frame, uint discontinuity, NativeCpuParticlePlace* particles, double* ages, float* drawn, uint count, float* before);

        // liberafx/Fields.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_external_shape(ulong world, ulong id, byte** tags, uint tagCount, NativeExternalFieldShape* shape, NativeCoordinateBasis* basis, ulong* ignoredHosts, uint ignoredHostCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_external_shape_by_id(ulong world, ulong id, ulong* tags, uint tagCount, NativeExternalFieldShape* shape, NativeCoordinateBasis* basis, ulong* ignoredHosts, uint ignoredHostCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_query_fields_by_id(ulong world, ulong* tags, uint tagCount, uint mode, uint combine, double* position, NativeCoordinateBasis* basis, out NativeFieldQueryResult outResult);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_field_source_by_id(ulong host, uint source, ulong* tags, uint tagCount, double* points, ulong* ids, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_fluid_field_source_by_id(ulong host, uint source, ulong* tags, uint tagCount, double* domainToEffect, double* boxMin, double* boxSize, uint* dims, float* cells);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_remove_external_shape(ulong world, ulong id);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_query_fields(ulong world, byte** tags, uint tagCount, uint mode, uint combine, double* position, NativeCoordinateBasis* basis, out NativeFieldQueryResult outResult);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_field_origin(ulong world, double* position, NativeCoordinateBasis* basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_get_field_origin(ulong world, NativeCoordinateBasis* basis, double* position);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_scene(ulong world, ulong scene);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_physics_events(ulong world, NativeCoordinateBasis* basis, NativeFieldPhysicsEvent* events, uint capacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_field_push(NativeFieldPhysicsEvent* @event, double* body, double* velocity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_world_field_sample(ulong host, uint field, double* positions, ulong count, double* @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_world_field_grid(ulong host, uint field, uint* outDims, out double outCell, float* values, ulong capacity, out ulong outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_cpu_field_read(ulong host, byte* containerId, ulong instanceId, uint field, uint first, NativeCpuParticleSnapshot* @out, uint capacity, out uint outWritten);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_world_field_gpu_data(ulong host, byte* containerId, ulong instanceId, int step, uint* @out, uint capacity, out uint outWords);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_surface_rows(ulong host, byte* containerId, ulong instanceId, uint set, ulong known, float* @out, uint capacity, out ulong outRevision, out uint outPoints, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_field_source(ulong host, uint source, byte** tags, uint tagCount, double* points, ulong* ids, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_gpu_field_source_collected(ulong host, uint source, out uint outCollected);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_fluid_field_source(ulong host, uint source, byte** tags, uint tagCount, double* domainToEffect, double* boxMin, double* boxSize, uint* dims, float* cells);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fluid_field_source_readers(ulong host, uint source, out uint outReaders);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_particle_field_source(ulong host, uint source, uint field, uint* dims, uint* cells);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_particle_field_source_collected(ulong host, uint source, out uint outCollected);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_field_source_draw_matrix(ulong host, uint source, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_field_source_scope(ulong host, uint kind, uint source, byte* containerId, ulong instanceId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_field_origin(ulong host, byte* containerId, ulong instanceId, double* outOrigin);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid2d_validate(NativeFluid2DSettings* settings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid3d_validate(NativeFluid3DSettings* settings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid3d_nodes(NativeFluid3DSettings* settings, out NativeFluid3DNodes outNodes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_box_lights_create(out IntPtr outLights);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_box_lights_destroy(IntPtr lights);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_box_lights_update(IntPtr lights, ulong world, ulong without, double* boxToWorld, float* size, double time, out NativeBoxLights outLights);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid3d_light(NativeFluid3DSettings* settings, NativeSceneLight* scene, NativeBoxLights* lights, double* boxToWorld, ref NativeFluid3DLightPlan inOutPlan);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid3d_draw(NativeFluid3DSettings* settings, NativeFluid3DDrawView* view, ref NativeFluid3DDraw outDraw);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_memory_refusal(byte* effect, uint effectLength, ulong held, ulong wanted, byte* text, uint capacity, out uint outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid2d_field_grid(NativeFluid2DSettings* settings, uint reader, ref NativeFluidFieldGrid outGrid);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid3d_field_grid(NativeFluid3DSettings* settings, uint reader, ref NativeFluidFieldGrid outGrid);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_bytes(NativeFluidGridKey* key, out ulong outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_pool_create(IntPtr allocate, IntPtr destroy, IntPtr context, out IntPtr outPool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_fluid_grid_pool_destroy(IntPtr pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_pool_set_limits(IntPtr pool, ulong capacity, ulong idleLimit);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_pool_acquire(IntPtr pool, NativeFluidGridKey* key, out ulong outGrid, out uint outOutcome);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_pool_release(IntPtr pool, NativeFluidGridKey* key, ulong grid);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_pool_forget(IntPtr pool, NativeFluidGridKey* key);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_pool_prewarm(IntPtr pool, NativeFluidGridKey* key, uint count, out uint outIdle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_pool_trim(IntPtr pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid_grid_pool_statistics(IntPtr pool, ref NativeFluidGridPoolStatistics outStatistics);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_field_grid_dims(double* half, double cell, uint* dims);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_field_scatter(float* g, float* value, uint* dims, uint* cells, ulong cellWordCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_field_grid_from_simulation(double* drawMatrix, double* boxMin, double cell, float* rows);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_particle_field(IntPtr payload, uint program, uint index, ref NativeGpuParticleField outField);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_world_field_set_consumer_matrix(uint* words, uint wordCount, double* matrix);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_world_field_fluid_grids(uint* words, uint wordCount, NativeWorldFieldFluidGrid* grids, uint capacity, out uint outCount, out uint outBlockWords);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_world_field_place_fluid_grid(uint* words, uint wordCount, uint index, double* domainToEffect, double* boxMin, double* boxSize, uint* dims);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_sdf_shapes_distance(NativeSdfShape* shapes, uint shapeCount, double* positions, ulong count, double* @out);

        // liberafx/GlobalGameIo.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_create(out ulong outGlobals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_release(ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_convert_list(byte* json, ulong byteCount, byte* block, ulong capacity, out ulong outSize, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_load_list(ulong globals, byte* block, ulong byteCount, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_set_coordinate_basis(ulong globals, NativeCoordinateBasis* basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_find(ulong globals, byte* name, uint kind, byte* outId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_describe(ulong globals, byte* id, out uint outKind, out uint outType, out uint outListed, byte* name, ulong capacity, out ulong outLength);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_set_property(ulong globals, byte* id, uint spatialKind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_get_property(ulong globals, byte* id, uint spatialKind, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_clear_property(ulong globals, byte* id);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_fire_signal(ulong globals, byte* id, uint spatialKind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_next_signal(ulong globals, ref NativeGlobalSignal outSignal, out uint outHasSignal);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_signal_property(ulong globals, NativeGlobalSignal* signal, byte* name, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_global_io_statistics(ulong globals, ref NativeGlobalIoStatistics @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_global_io(ulong world, ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_skip_global_signals(ulong world);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_global_io(ulong host, ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_skip_global_signals(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_hand_over_global_signals(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_uses_global_io(ulong host, out uint outUses);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_global_io_mismatches(ulong host, out uint outCount);

        // liberafx/Readbacks.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_give(ulong world, uint tag, IntPtr bytes, ulong size);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_source_create(ulong world, ulong host, NativeGpuSourceInput* input, out IntPtr outSource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_gpu_source_release(IntPtr source);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_source_place(IntPtr source, double* matrix);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_source_forget(IntPtr source);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_publish_gpu_sources(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_source_state(IntPtr source, ref NativeGpuSourceState outState);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_source_take_lost(IntPtr source, out uint outLost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern float libera_gpu_source_fastest(IntPtr source);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_readback_create(ulong world, ulong bytes, out IntPtr outReadback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_readback_release(IntPtr readback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_readback_ask(IntPtr readback, uint wanted, double* stamp, out uint outTag);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_readback_forget(IntPtr readback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_readback_consume(IntPtr readback, IntPtr bytes, ulong capacity, double* stamp, out uint outLatency, out uint outFresh);

        // liberafx/renderer/Procedural.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material(ulong host, byte* containerId, ulong instanceId, byte* systemId, uint first, NativeCpuParticleMaterialValues* values, uint capacity, out uint outWritten);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material_mapped(ulong host, byte* containerId, ulong instanceId, byte* systemId, uint first, uint* customSlots, NativeCpuParticleMaterialValues* values, uint capacity, out uint outWritten);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_custom_texture_layout(ulong particles, uint channels, uint maxDimension, out uint outWidth, out uint outHeight, out ulong outFloats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material_custom(ulong host, byte* containerId, ulong instanceId, byte* systemId, uint first, uint* slots, uint slotCount, float* values, uint capacity, out uint outWritten);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_model_write(NativeProceduralModelView* view, NativeCoordinateBasis* basis, NativeProceduralModelTarget* target, ref NativeProceduralModelWritten inOutWritten, out uint outWrote, float* outBox);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_geometry_plan_create(byte* packet, uint size, out IntPtr outInstance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_geometry_plan_evaluate(IntPtr instance, double time, out uint outChanged);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_geometry_plan_view(IntPtr instance, out NativeProceduralModelView outView);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_geometry_plan_release(IntPtr instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_pixel_validate(NativeProceduralPixelProgram* program, float* rows, uint rowCount, out uint outUsesTime);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_procedural_pixel_uses_time(NativeProceduralPixelProgram* program, float* rows, uint rowCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_procedural_pixel_row_can_change(NativeProceduralPixelProgram* program, float* rows, uint rowCount, uint constantRow);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_procedural_pixel_particle_rows(NativeProceduralPixelProgram* program, float* rows, uint rowCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_procedural_pixel_has_operation(NativeProceduralPixelProgram* program, float* rows, uint rowCount, uint operation, uint variant);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_procedural_pixel_bake_lines(NativeProceduralPixelProgram* program, float* rows, uint rowCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_pixel_sample(NativeProceduralPixelProgram* program, float* rows, uint rowCount, float u, float v, double time, IntPtr sampleTexture, IntPtr context, float* rgba);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_pixel_sample_particle(NativeProceduralPixelProgram* program, float* rows, uint rowCount, float u, float v, double time, IntPtr sampleTexture, IntPtr context, NativeParticleMaterialValues* particle, float* rgba);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_pixel_sample_particle_custom(NativeProceduralPixelProgram* program, float* rows, uint rowCount, float u, float v, double time, IntPtr sampleTexture, IntPtr context, NativeParticleMaterialValues* particle, float* extraCustom, uint extraCount, float* rgba);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_pixel_draw_lines(NativeProceduralPixelProgram* program, float* rows, uint rowCount, double time, uint firstLine, uint lineCount, IntPtr sampleTexture, IntPtr context, float* rgba);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_pixel_draw_sized_lines(NativeProceduralPixelProgram* program, float* rows, uint rowCount, double time, uint width, uint height, uint firstLine, uint lineCount, IntPtr sampleTexture, IntPtr context, NativeParticleMaterialValues* particle, float* rgba);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_procedural_pixel_repeat_cells(uint size, uint sixFold);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_pixel_repeat(NativeProceduralPixelProgram* start, float* startRows, uint startRowCount, NativeProceduralPixelProgram* next, float* nextRows, uint nextRowCount, uint size, uint sixFold, uint keepsStart, uint steps, uint threads, float* rgba, ulong capacity, out uint outSteps);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_procedural_count(IntPtr description, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_procedural(IntPtr description, uint index, ref NativeProceduralResource outResource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_procedural_identity(IntPtr description, uint index, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_procedural_asset_name(IntPtr description, uint index, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_procedural_left_out(IntPtr description, uint index, byte* effect, byte* text, uint capacity, out uint outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_adapter_create(IntPtr description, uint index, out IntPtr outAdapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_procedural_adapter_destroy(IntPtr adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_adapter_update(IntPtr adapter, ulong host, NativeAdapterScope* scope, double time, out uint outDirty);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_adapter_model(IntPtr adapter, out NativeProceduralModelView outView);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_adapter_message(IntPtr adapter, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_adapter_pixel(IntPtr adapter, out NativeProceduralPixelProgram* outProgram, out float* outRows, out uint outRowCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_procedural_texture_problem(uint resolution, uint deviceMaximum, ulong availableBytes, byte* text, uint capacity, out uint outBytes);

        // liberafx/renderer/RenderGraph.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_create(byte* bytes, ulong size, out IntPtr @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_destroy(IntPtr graph);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_info(IntPtr graph, out uint outStride, out uint outOutputCount, out uint outCustomSlotCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_output(IntPtr graph, uint index, out NativeRenderGraphOutput @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_set_view(IntPtr graph, double* cameraToWorld, double* projection);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_set_context(IntPtr graph, double* drawMatrix, double drawScale);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_set_quality(IntPtr graph, byte availability, byte tier, byte source, ulong frameSerial);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_set_finish_state(IntPtr graph, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_reads_time(IntPtr graph, out uint outReadsTime);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_set_clock(IntPtr graph, NativeScopeClock* clock);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_graph_evaluate(IntPtr graph, NativeRenderParticle* particles, ulong count, double* custom, ulong customStride, double* @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_sort(uint mode, uint method, uint resolution, double* cameraToWorld, double* outputs, ulong stride, ulong positionOffset, NativeRenderParticle* particles, ulong count, float* keys, uint* work, uint* order);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern ulong libera_particle_sort_work_words(uint mode, uint method, uint resolution, ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_particle_sort_plan(uint mode, uint method, uint resolution, double* cameraToWorld, double* boxCentre, double* boxExtent, uint* plan);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_render(ulong host, byte* containerId, ulong instanceId, byte* systemId, uint first, NativeRenderParticle* particles, uint capacity, out uint outWritten, double* custom, uint customStride);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_render_graph(IntPtr description, uint draw, byte* destination, ulong capacity, out ulong outByteCount);

        // liberafx/renderer/Sprite.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_sample_sprite_atlas(double frame, uint columns, uint rows, out NativeAtlasFrame outFrame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_sample_sprite_rect(uint frameIndex, float u, float v, float width, float height, out NativeAtlasFrame outFrame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_sample_sprite_sequence(double frameInput, double elapsedSeconds, double fps, double* durationFrames, uint frameCount, uint startFrame, uint endFrame, uint loop, uint playing, out uint outFrameIndex);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_make_sprite_quad(NativeAtlasFrame* frame, float width, float height, NativeSpriteVertex* outVertices);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_cpu_sprite_gpu(IntPtr description, uint draw, ref NativeDrawCpuSpriteGpu outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_cpu_sprite_gpu_pack(NativeCpuSpriteGpuInput* inputs, uint inputCount, uint particleLayout, NativeRenderParticle* particles, ulong count, double* custom, uint customSlots, uint* particleWords);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_cpu_sprite_gpu_position_box(NativeRenderParticle* particles, ulong count, double* rows, out NativeCpuSpriteGpuBox outBox);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_cpu_sprite_gpu_reach(float* instances, ulong count, double* meshCentre, double* meshExtent, NativeCpuSpriteGpuBox* positions, out double outReach);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_cpu_sprite_gpu_size_reach(uint sizeSource, double* sizeConstant, NativeRenderParticle* particles, ulong count, double sizeScale, double lengthScale, out double outReach);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_sprite_animation_create(double* values, ulong valueCount, uint partCount, out IntPtr outAnimation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_sprite_animation_from_draw(IntPtr description, uint draw, out IntPtr outAnimation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_particle_sprite_animation_destroy(IntPtr animation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_sprite_animation_info(IntPtr animation, ref NativeParticleSpriteAnimationInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_sprite_animation_texture_matches(IntPtr animation, uint width, uint height, out uint outMatches);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_sprite_animation_sample(IntPtr animation, uint part, double age, uint frameBlend, ref NativeParticleSpriteSample outSample);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_particle_sprite_animation_sample_many(IntPtr animation, uint part, double* ages, uint count, uint frameBlend, NativeParticleSpriteSample* samples);

        // liberafx/renderer/Ribbon.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_ribbon_uv_repeats(uint uvMode);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_generate(NativeRibbonPoint* points, uint pointCount, NativeRibbonOptions* options, NativeSpriteVertex* vertices, uint vertexCapacity, uint* indices, uint indexCapacity, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_generate_ribbon(NativeRibbonPoint* points, uint pointCount, NativeRibbonOptions* options, uint ribbonMode, NativeSpriteVertex* vertices, uint vertexCapacity, uint* indices, uint indexCapacity, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_generate_ribbon_normals(NativeRibbonPoint* points, uint pointCount, float* normals, NativeRibbonOptions* options, uint ribbonMode, NativeSpriteVertex* vertices, uint vertexCapacity, uint* indices, uint indexCapacity, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_generate_strip(NativeRibbonPoint* points, uint pointCount, float* normals, float* widthDirections, NativeRibbonOptions* options, uint ribbonMode, uint stripFlags, NativeSpriteVertex* vertices, uint vertexCapacity, uint* indices, uint indexCapacity, float* surfaceNormals, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_strip_rings(NativeRibbonPoint* points, uint pointCount, uint stripFlags, uint* rings, uint capacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_tangents(NativeRibbonPoint* points, uint pointCount, float* tangents);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_tangents_strip(NativeRibbonPoint* points, uint pointCount, uint stripFlags, float* tangents);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_ribbon_history_reset(ref NativeRibbonHistory inOutHistory);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_history_update(ref NativeRibbonHistory inOutHistory, NativeRibbonTimedPoint* storage, uint capacity, double time, NativeRibbonHistoryLimits* limits, NativeRibbonPoint* point);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_history_copy(NativeRibbonHistory* history, NativeRibbonTimedPoint* storage, uint capacity, NativeRibbonPoint* points, uint pointCapacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_create(NativeRibbonTopologyDesc* desc, out IntPtr outOutput);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_ribbon_topology_destroy(IntPtr topology);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_set_program(IntPtr topology, IntPtr bytes, uint size);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_set_broken_links(IntPtr topology, ulong* pairs, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_set_surface(IntPtr topology, uint* edges, uint count, uint points, uint own);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_ribbon_topology_reset(IntPtr topology);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_update(IntPtr topology, double time, NativeCpuParticleSnapshot* particles, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_set_values(IntPtr topology, float* values, uint count, uint stride);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_set_groups(IntPtr topology, float* groups, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_ribbon_topology_reads_timing(IntPtr topology);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_set_timing(IntPtr topology, NativeCpuParticleTiming* timing, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_point_values(IntPtr topology, float* values, uint capacity, out uint outFloats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_strips(IntPtr topology, out NativeRibbonPoint* outPoints, out uint outPointCount, out uint* outStarts, out uint outStripCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_strip_flags(IntPtr topology, out uint* outFlags, out uint outStripCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_generate(IntPtr topology, NativeRibbonOptions* options, uint ribbonMode, float widthScale, float* tint, NativeSpriteVertex* vertices, uint vertexCapacity, uint* indices, uint indexCapacity, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_generate_points(IntPtr topology, NativeRibbonPoint* points, uint pointCount, float* normals, NativeRibbonOptions* options, uint ribbonMode, float widthScale, float* tint, NativeSpriteVertex* vertices, uint vertexCapacity, uint* indices, uint indexCapacity, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_generate_strips(IntPtr topology, NativeRibbonPoint* points, uint pointCount, float* normals, float* widthDirections, NativeRibbonOptions* options, uint ribbonMode, uint stripFlags, float widthScale, float* tint, NativeSpriteVertex* vertices, uint vertexCapacity, uint* indices, uint indexCapacity, float* surfaceNormals, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_description_draw_ribbon(IntPtr description, uint draw, ref NativeDrawRibbon outRibbon);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern byte* libera_topology_fallback_name(uint fallback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_compute_prepare(IntPtr topology, double time, NativeCpuParticleSnapshot* particles, uint count, out NativeTopologyComputeFrame* outFrame, out uint outFallback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_topology_compute_complete(IntPtr topology, NativeTopologyComputeReadback* readback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_ribbon_topology_compute_abandon(IntPtr topology);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_create(IntPtr description, uint draw, out IntPtr outAdapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_ribbon_adapter_destroy(IntPtr adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_reset(IntPtr adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_update(IntPtr adapter, ulong host, NativeAdapterScope* scope, double time, NativeRibbonCamera* camera);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_geometry(IntPtr adapter, out NativeSpriteVertex* outVertices, out uint* outIndices, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_build_view(IntPtr adapter, uint slot, NativeRibbonCamera* camera, out NativeSpriteVertex* outVertices, out uint* outIndices, out NativeRibbonCounts outCounts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_set_build_mesh(IntPtr adapter, byte build);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_build_pending(IntPtr adapter, ulong host, NativeAdapterScope* scope, NativeRibbonCamera* camera);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_set_particle_values(IntPtr adapter, byte enabled);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_particle_values(IntPtr adapter, uint slot, ref NativeRibbonParticleValues outValues);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_set_surface_normals(IntPtr adapter, byte enabled);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_surface_normals(IntPtr adapter, uint slot, out float* outNormals, out uint outVertexCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_camera(IntPtr adapter, NativeRibbonHostCamera* camera, ref NativeRibbonCamera outCamera);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_decide_strip(IntPtr adapter, byte off, byte camera, byte unseen, out uint outBuild);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_strip_info(IntPtr adapter, uint slot, ref NativeRibbonStripInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_write_strip(IntPtr adapter, uint slot, NativeRibbonStripTarget* target, float* outBox);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_wants_topology_compute(IntPtr adapter, ulong host, out uint outWants);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_take_fallback(IntPtr adapter, out uint outFallback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_render_input_read(ulong host, NativeAdapterScope* scope, byte* source, uint component, uint width, double* outValues);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_set_topology_compute(IntPtr adapter, NativeTopologyComputeExecutor* executor);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_ribbon_adapter_topology_status(IntPtr adapter, ref NativeTopologyStatus outStatus);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_topology_backend(ulong host, out uint outBackend);

        // liberafx/GpuWork.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_work_topology_sizes(NativeGpuWorkTopology* topology, ref NativeGpuWorkTopologySizes outSizes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_work_fluid2d_needs_step(NativeFluid2DSettings* settings, ref NativeGpuWorkFluid2DState inOutState, uint readers, uint lost, out uint outNeeds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_work_fluid2d_waits(NativeFluid2DSettings* settings, ref NativeGpuWorkFluid2DState inOutState, uint readers, uint whole, out uint outWaits);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid2d_pace(NativeFluid2DSettings* settings, ref NativeGpuWorkFluid2DState inOutState, ulong picture, ref double inOutDelta, out uint outHeld);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fluid3d_pace(NativeFluid3DSettings* settings, ref NativeGpuWorkFluid3DState inOutState, ulong picture, ref double inOutDelta, out uint outHeld);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_fluids_finished();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_work_fluid3d_needs_step(NativeFluid3DSettings* settings, uint* words, uint wordCount, float* domainToEffect, ref ulong inOutShape, out uint outNeeds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_work_create(out ulong outWork);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_work_release(ulong work);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_work_make(ulong work, NativeGpuWorkInputs* inputs, NativeGpuWorkList* outList);

        // liberafx/GpuFrame.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_system_create(ulong host, NativeGpuSystemInput* input, byte* effect, out IntPtr outSystem, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_gpu_system_release(IntPtr system);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_memory_take(ulong host, ulong bytes, ulong resource, byte* effect, out IntPtr outShare, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_memory_take_fluid(ulong host, IntPtr payload, uint kind, uint index, byte* effect, out IntPtr outShare, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_effect_memory_release(IntPtr share);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_bytes(IntPtr payload, out ulong outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_frames_create(out IntPtr outFrames);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_gpu_frames_release(IntPtr frames);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_frames_begin(IntPtr frames);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_add_gpu_frame(ulong host, IntPtr frames, NativeGpuFrameInput* input, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_frames_end(IntPtr frames);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_frames_take(IntPtr frames, out NativeGpuFrame* outFrame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_frames_give(IntPtr frames, NativeGpuFrame* frame, ulong number);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_frame_view(NativeCoordinateBasis* basis, double* effectOrigin, NativeGpuFrameCamera* camera, out NativeGpuFrameView outView);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_frame_depth(NativeCoordinateBasis* basis, double* effectOrigin, float* draw, NativeGpuFrameDepth* picture, out float outRows);

        // liberafx/GpuPool.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_pools_create(out ulong outPools);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_pools_release(ulong pools);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_pools_take(ulong pools, NativeGpuPoolProgram* program, out NativeGpuPoolSlot outSlot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_pools_drop(ulong pools, NativeGpuPoolSlot* slot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_pools_give_back(ulong pools, NativeGpuPoolSlot* slot, double now);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_pools_trim(ulong pools, double now, double hold, out uint* outChunks, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_pools_totals(ulong pools, ref NativeGpuPoolTotals outTotals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_gpu_spawn_clock_runs(NativeGpuSpawnClock* clock, double moved);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_spawn_clock_add_burst(ref NativeGpuSpawnClock inOutClock, uint count, uint capacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_spawn_clock_clear_burst(ref NativeGpuSpawnClock inOutClock);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_spawn_clock_step(ref NativeGpuSpawnClock inOutClock, uint capacity, double rate, double seconds, out NativeGpuSpawnStep outStep);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_spawn_clock_place(ref NativeGpuSpawnClock inOutClock, uint capacity, uint start, uint count, out NativeGpuSpawnStep outStep);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_spawn_clock_stop(ref NativeGpuSpawnClock inOutClock);

        // liberafx/Vm.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_instance_create(ulong program, out ulong outInstance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_instance_release(ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_instance_set_time_context(ulong instance, double effectTime, double frameDelta);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_instance_set_quality(ulong instance, byte availability, byte tier, byte source, ulong frameSerial);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_bind_value(ulong instance, byte* nodeId, out uint outBinding);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_bind_parameter(ulong instance, byte* nodeId, uint inputSlot, uint component, out uint outBinding);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_value_type(ulong instance, uint binding, out NativeValueType outType);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_parameter_type(ulong instance, uint binding, out NativeValueType outType);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_value_read_int32(ulong instance, uint binding, out int outValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_parameter_get_int32(ulong instance, uint binding, out int outValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_parameter_set_int32(ulong instance, uint binding, int value);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_parameter_get(ulong instance, uint binding, out double outValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_parameter_set(ulong instance, uint binding, double value);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_values_read(ulong instance, uint* bindings, uint count, NativeValue* outValues);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_evaluate(ulong instance, double time, uint* bindings, uint count, NativeValue* outValues);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_start(ulong instance, double duration, uint infinite, byte* onStartNodeId, uint instructionBudget, out NativeLifetimeSample outSample);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_start_captured(ulong instance, byte* lifeNodeId, byte* onStartNodeId, uint instructionBudget, out NativeLifetimeSample outSample);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_advance(ulong instance, double elapsed, out NativeLifetimeSample outSample);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_drain(ulong instance, double elapsed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_schedule(ulong instance, double time, ulong token);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_next_scheduled(ulong instance, out NativeScheduledEvent outEvent, out uint outHasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_take_scheduled(ulong instance, out NativeScheduledEvent outEvent, out uint outHasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_next_deferred_signal(ulong instance, out double outTime, out uint outHasSignal);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_dispatch_deferred_signal(ulong instance, double time, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_request_natural_end(ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_destroy(ulong instance, byte* nodeId, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_finish(ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_stop(ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_pool_create(ulong program, byte* containerId, uint maxActive, ulong memoryBudgetBytes, uint eventCapacity, out ulong outPool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_pool_create_ex(ulong program, byte* containerId, uint maxActive, ulong memoryBudgetBytes, uint eventCapacity, uint maxCaptureLanes, out ulong outPool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_pool_release(ulong pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_spawn(ulong pool, double time, NativeGeneratorCapture* captures, uint count, out ulong outInstance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_enqueue_spawn(ulong pool, double time, NativeGeneratorCapture* captures, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_enqueue_spawn_ex(ulong pool, double time, NativeGeneratorCapture* captures, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_process_spawns(ulong pool, uint maxCommands, out uint outProcessed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_configure_lifecycle(ulong pool, NativeGeneratorLifecycle* lifecycle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_start(ulong pool, ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_finalize(ulong pool, ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_stop(ulong pool, ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_reset(ulong pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_set_live(ulong pool, ulong instance, NativeGeneratorCapture* values, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_set_captured(ulong pool, ulong instance, NativeGeneratorCapture* values, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_set_signal_outputs(ulong pool, byte* nodeIds, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_dispatch_signal(ulong pool, byte* nodeId, double time, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_next_signal_event(ulong pool, out NativeGeneratorSignalEvent outEvent, out uint outHasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_set_time_context(ulong pool, ulong instance, double effectTime, double frameDelta);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_evaluate(ulong pool, ulong instance, double time);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_next_deferred_signal(ulong pool, ulong instance, out double outTime, out uint outHasSignal);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_dispatch_deferred_signal(ulong pool, ulong instance, double time, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_elapsed(ulong pool, ulong instance, out double outElapsed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_owner_destroy(ulong pool, ulong instance, byte* nodeId, double time, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_lifetime(ulong pool, ulong instance, out NativeLifetimeSample outSample);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_value(ulong pool, ulong instance, byte* nodeId, out NativeValue outValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_generator_next_event(ulong pool, out NativeGeneratorEvent outEvent, out uint outHasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_dispatch_signal(ulong instance, byte* nodeId, double time, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_dispatch_signal(ulong instance, byte* nodeId, double time, uint instructionBudget);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_vm_operation_count();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_vm_operation_info(ushort op, out NativeVmOperationInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_vm_evaluate(ushort op, float* inputs, uint inputWords, float* result, uint resultWords, uint lanes, out uint outFailedLane);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_builtin_node_evaluate(byte* typeId, float* inputs, uint inputWords, float* outputs, uint outputWords);

        // liberafx/StateSignals.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_state_signals_create(out ulong outSignals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_state_signals_release(ulong signals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_state_signals_set_heard(ulong signals, uint heard);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_state_signals_collect(ulong signals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_state_signals_next_state(ulong signals, ref NativeStateSignal outSignal, out uint outHasSignal);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_state_signals_next_gone(ulong signals, ref NativeStateSignal outSignal, out uint outHasSignal);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_state_signals_find(ulong signals, ulong effectId, out ulong outHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_effect_id(ulong host, out ulong outId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_state_signals(ulong host, ulong signals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_owner_state(ulong host, uint ownerHidden, uint paused);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_end_play(ulong host, uint reason);

        // liberafx/Player.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_create(NativeStageOptions* options, out ulong outStage);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_set_globals(ulong stage, ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_find_player(ulong stage, ulong effectId, out ulong outPlayer);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_release(ulong stage);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_create(ulong stage, ulong user, out ulong outPlayer);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_release(ulong player);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_set_heard(ulong player, uint kinds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_play(ulong player, out uint outNeedsHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_begin(ulong player, ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_fail(ulong player, NativeResult why, byte* message);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_stop(ulong player, byte* signalName);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_finish(ulong player, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_set_paused(ulong player, uint paused);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_drop_events(ulong player);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_hold(ulong player, uint on);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_state(ulong player, ref NativePlayerState outState);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_last_error(ulong player, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_game_call_check(NativeGameCall* call);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_player_refused(ulong player, NativeGameCall* call, NativeResult why, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_add(ulong stage, ulong world, NativeStageAdd* add);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_begin_frame(ulong stage, ulong world, double worldDelta, out NativeStageItem* outItems, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_begin_step(ulong stage, ulong world, ulong* players, uint playerCount, double delta, uint flags, out NativeStageItem* outItems, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_advance(ulong stage);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_gather(ulong stage, ulong player);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_scopes(ulong stage, ulong player, out NativeStageScope* outScopes, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_next_event(ulong stage, ref NativePlayerEvent outEvent, out uint outHasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_event_property(ulong stage, byte* name, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_event_property_by_id(ulong stage, ulong name, double* values, out uint outWidth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_event_message(ulong stage, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_stage_end_frame(ulong stage);

        // liberafx/PointSets.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_shared_points(ulong world, ulong publisher, byte* name, double* positions, ulong* ids, uint count, byte** attributeNames, uint attributeCount, float* values, NativeCoordinateBasis* basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_remove_shared_point_publisher(ulong world, ulong publisher);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_shared_point_schema(ulong world, byte* name, byte** attributeNames, uint attributeCount, uint explicitSchema);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_shared_point_stats(ulong world, byte* name, ref NativeSharedPointStats outStats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_dangling_shared_reads(ulong world, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_dangling_shared_read(ulong world, uint index, byte* name, uint capacity, out uint outLength);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_freeze(ulong host, uint index, float* points, ulong pointCapacity, out ulong outPointFloats, uint* indices, ulong indexCapacity, out ulong outIndexCount, out uint outPrimitive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_point_set_table_read(byte* table, ulong tableBytes, uint index, float* points, ulong pointCapacity, out ulong outPointFloats, uint* indices, ulong indexCapacity, out ulong outIndexCount, out uint outPrimitive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_mesh_identities(ulong host, byte* buffer, uint capacity, out uint outBytes, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh(ulong host, byte* identity, NativeProceduralModelVertex* vertices, uint vertexCount, uint* indices, uint indexCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_message(ulong host, byte* buffer, uint capacity, out uint outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_take_point_set_assets_turn(ulong host, out uint outNow);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_texture_identities(ulong host, byte* buffer, uint capacity, out uint outBytes, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_texture(ulong host, byte* identity, uint width, uint height, byte* rgba, uint srgb);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_point_set_curve_preview(float* knots, uint count, uint type, uint closed, float* samples, uint capacity, out uint outFloats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_point_set_curve_handles(float* knots, uint count, uint closed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_point_set_fill_preview(float* knots, uint count, uint* stripKnots, byte* stripFlags, uint strips, uint type, uint everyInnerLine, float precision, float distance, uint* outResult);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_point_set_attributes_preview(byte* rule, uint ruleBytes, float* vertices, uint count, float* colors, float* normals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_skinned_mesh_identities(ulong host, byte* buffer, uint capacity, out uint outBytes, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_skin(ulong host, byte* identity, ushort* bones, float* weights, uint vertexCount, uint boneCount, byte* boneNames, uint boneNamesBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_pose(ulong host, byte* identity, float* matrices, uint boneCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_sections(ulong host, byte* identity, uint* first, uint sectionCount, byte* names, uint namesBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_morphs(ulong host, byte* identity, float* deltas, uint vertexCount, uint morphCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_morph_weights(ulong host, byte* identity, float* weights, uint morphCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_curve_slots(ulong host, byte* buffer, uint capacity, uint* maxima, uint maximaCapacity, out uint outBytes, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_curve(ulong host, byte* slot, uint index, uint type, uint closed, float* knots, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_point_slots(ulong host, byte* buffer, uint capacity, out uint outBytes, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_points(ulong host, byte* slot, NativeProceduralModelVertex* vertices, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_bone_slots(ulong host, byte* buffer, uint capacity, out uint outBytes, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_bones(ulong host, byte* slot, byte* list, byte* names, uint namesBytes, uint* bones, out uint outCount, byte* message, uint messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_bone_turns(ulong host, byte* slot, out uint outWanted);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_bone_pose(ulong host, byte* slot, float* matrices, uint count, float* bones, float* rest);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_effect_world_set_shared_points_by_id(ulong world, ulong publisher, ulong name, double* positions, ulong* ids, uint count, ulong* attributes, uint attributeCount, float* values, NativeCoordinateBasis* basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_pose_by_id(ulong host, ulong identity, float* matrices, uint boneCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_morph_weights_by_id(ulong host, ulong identity, float* weights, uint morphCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_curve_by_id(ulong host, ulong slot, uint index, uint type, uint closed, float* knots, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_points_by_id(ulong host, ulong slot, NativeProceduralModelVertex* vertices, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_point_set_bone_turns_by_id(ulong host, ulong slot, out uint outWanted);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_bone_pose_by_id(ulong host, ulong slot, float* matrices, uint count, float* bones, float* rest);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_gpu_point_set_read_back(ulong host, byte* containerId, ulong instanceId, uint set, out uint outWanted);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_point_set(ulong host, byte* containerId, ulong instanceId, uint set, uint* words, ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_point_set_reference_particles(IntPtr particles, uint slots, uint points, uint events, uint* @out, ulong capacity, out ulong outWords);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_point_set_reference_topology(float* points, uint built, uint pointCapacity, uint* segments, uint segmentCount, uint pointLimit, uint primitiveLimit, uint* @out, ulong capacity, out ulong outWords);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_point_set_publish(IntPtr payload, uint program, uint index, ref NativeGpuPointSetPublish outPublish);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_gpu_payload_fluid3d_events(IntPtr payload, uint fluid, uint index, ref NativeGpuPointSetPublish outPublish, out float outAmount, out float outFromSpeed, out uint outFoam);

        // liberafx/renderer/DrawBatches.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_batches_create(out IntPtr outBatches);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_draw_batches_destroy(IntPtr batches);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_batches_need_material(IntPtr batches, NativeDrawBatchInput* input, byte* needed, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_batches_joins_at_once(IntPtr batches, ulong chain, out byte outJoins);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_batches_group(IntPtr batches, NativeDrawBatchInput* input, ref NativeDrawBatchOutput outOutput);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_batches_failed(IntPtr batches, ulong id);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_draw_batches_clear(IntPtr batches);

        // liberafx/renderer/VertexAnimation.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_vertex_animation_create(NativeVertexAnimationSource* source, out IntPtr outAnimation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_vertex_animation_read(byte* bytes, ulong size, out IntPtr outAnimation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_vertex_animation_info(IntPtr animation, out NativeVertexAnimationInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_vertex_animation_bytes(IntPtr animation, out byte* outBytes, out ulong outSize);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_vertex_animation_pose(IntPtr animation, float frame, out NativeProceduralModelView outView);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_vertex_animation_texture(IntPtr animation, NativeCoordinateBasis* basis, out NativeVertexAnimationTexture outTexture, out NativeProceduralModelView outMesh);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_vertex_animation_release(IntPtr animation);

        // liberafx/renderer/Metaball.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_build(float* spheres, float* shapes, uint count, float isoLevel, float voxelSize, int maxGridResolution, float* vertices, uint vertexCapacity, out uint outVertexCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_memory_create(out IntPtr outMemory);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_metaball_memory_destroy(IntPtr memory);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_memory_must_build(IntPtr memory, float* spheres, float* shapes, uint count, float isoLevel, float voxelSize, int maxGridResolution, double* place, uint placeCount, out uint outMustBuild);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_memory_built(IntPtr memory);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_memory_set_threads(IntPtr memory, NativeThreads* threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_memory_build(IntPtr memory, out uint outVertexCount, out uint outIndexCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_memory_read(IntPtr memory, float* vertices, uint vertexCapacity, uint* indices, uint indexCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_memory_same(IntPtr memory, IntPtr other, out uint outIsSame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_metaball_tri_table(int* table, uint capacity);

        // liberafx/renderer/Project.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_renderer_frame_create(IntPtr description, uint draw, out IntPtr outFrame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_renderer_frame_destroy(IntPtr frame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_renderer_frame_update(IntPtr frame, ulong host, NativeAdapterScope* scope, NativeRendererView* view, ref NativeRendererFrameInfo outInfo);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_renderer_frame_column(IntPtr frame, uint index, ref NativeRendererColumn outColumn);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_renderers_register(NativeRendererDescriptor* descriptors, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_renderers_find(byte* name, ulong nameLength, byte* typeId, ref NativeRendererDescriptor outFound);

        // liberafx/renderer/Light.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_light_card_create(IntPtr description, uint draw, out IntPtr outCard);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_light_card_create_gpu(uint lightType, uint maximum, out IntPtr outCard);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_light_card_destroy(IntPtr card);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_light_card_update(IntPtr card, ulong host, NativeAdapterScope* scope, NativeLightCardInput* input, ref NativeLightCardOutput outOutput);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern double libera_light_falloff(double distance, double radius, double minimum);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_fake_light_rows(NativeLight* lights, uint count, double* toCamera, double unitsPerMetre, float* rows, uint used, uint capacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_fake_light_room(uint cpuLights, ulong gpuParticles, out byte* outNotice);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fake_light_constants(NativeFakeLightView* view, float* constants);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_fake_light_next(ulong camera, ulong frame, double resolution, uint seen, double* projection, ref NativeFakeLightView inOutView, float* constants, out uint outDraw);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern double libera_fake_light_used(ulong camera);

        // liberafx/renderer/Decal.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_decal_boxes(NativeDecalRows* rows, NativeDecalBox* outBoxes, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern int libera_decal_sort_order(int globalOrder, uint order);

        // liberafx/Statistics.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern byte* libera_profile_event_name(uint @event);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_instance_set_profiling(ulong instance, NativeProfilingHooks* hooks);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_statistics(ulong host, ref NativeEffectStatistics outStatistics);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_counters(ulong host, ulong* counters, uint capacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_instance_limit_report(ulong host, uint memory, out NativeInstanceLimitReport @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_instance_limit_text(NativeInstanceLimitReport* report, uint memory, byte* group, byte* setting, byte* text, uint capacity, out uint outBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_preview_report(ulong host, NativeResult error, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_gpu_births(ulong host, uint burst, byte* containerId, byte* nodeId, double value, out double @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_copy_group_name(ulong host, byte* containerId, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_cost_timing(ulong host, uint on);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_cost_timing(ulong host, ref NativeCostTiming outCostTiming);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_system_statistics(ulong host, IntPtr systems, uint stride, uint capacity, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern byte* libera_cpu_batch_fallback_name(uint fallback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern byte* libera_cpu_group_fallback_name(uint fallback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_take_statistics_turn(ulong host, out uint outNow);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_report_engine_statistics(ulong host, NativeEngineStatistics* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_add_engine_count(ulong host, uint counter, ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fluid_left_out(ulong host, uint width, uint height, uint depth, ulong cap);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_model_without_material(ulong host, byte* mesh, uint slot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_fluid_held_back(ulong host, uint width, uint height, uint depth);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern uint libera_limit_count();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_limit_info(uint index, out byte* outId, out uint outLimitClass, out byte* outTitle, out byte* outValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_statistics_counter_info(uint counter, out byte* outId, out byte* outKind, out byte* outLimit, out byte outEngine);

        // liberafx/Live.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_debug_attach(ulong instance, byte* invitation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_debug_schedule(ulong instance, double time);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_debug_finish(ulong instance, uint* bindings, uint count, NativeValue* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_debug_detach(ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_debug_generation(ulong host, out ulong outGeneration);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_debug_attach(ulong host, ulong generation, byte* container, ulong instance, byte* invitation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_debug_submit(ulong host, byte operation, double time, double frameDelta, byte* container, ulong instance, byte* node, byte* name);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_debug_poll(ulong host, out NativeResult outResult);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_debug_detach(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_spawnable_host_set_debug_hook(ulong host, ulong generation, byte* container, ulong instance, IntPtr beforeNode, IntPtr context);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_instance_set_debug_hook(ulong instance, IntPtr beforeNode, IntPtr context);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_create(NativeLiveGameLimits* limits, NativeLiveGameEngine* engine, out IntPtr @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_live_game_destroy(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_session_id(IntPtr game, out ulong outHigh, out ulong outLow);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_submit_create(IntPtr game, byte* bytes, ulong count, byte* label, ulong labelLength, out ulong outRequest);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_submit_replace(IntPtr game, NativeLiveGameTarget target, byte* bytes, ulong count, uint restart, out ulong outRequest);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_submit_destroy(IntPtr game, NativeLiveGameTarget target, out ulong outRequest);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_submit_finish(IntPtr game, NativeLiveGameTarget target, double seconds, out ulong outRequest);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_take_completion(IntPtr game, ulong request, ref NativeLiveGameCompletion @out, byte* error, ulong errorCapacity, out ulong outErrorBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_process(IntPtr game, uint limit);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_instance_count(IntPtr game, out uint outCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_instance(IntPtr game, uint index, ref NativeLiveGameInstance @out, byte* label, ulong labelCapacity, out ulong outLabelBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_find(IntPtr game, NativeLiveGameTarget target, out ulong outPlayback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_attach_debug_draw(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_disconnect_debug_draw(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_close(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_shutdown(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_endpoint_open(IntPtr game, byte* root, ulong rootLength, byte* engine, ulong engineLength, uint processId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_endpoint_pump(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_endpoint_close(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_game_endpoint_text(IntPtr game, uint which, byte* destination, ulong capacity, out ulong outByteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_decode_frame(byte* data, ulong byteCount, ref NativePreviewFrame outFrame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_cursor_create(out ulong outCursor);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_cursor_release(ulong cursor);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_cursor_validate(ulong cursor, NativePreviewFrame* frame, out uint outVerdict);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_cursor_commit(ulong cursor, NativePreviewFrame* frame, out uint outVerdict);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_cursor_reset(ulong cursor);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_cursor_state(ulong cursor, out ulong outSequence, out uint outHasProgram);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_dispatch(NativePreviewFrame* frame, NativePreviewAdapter* adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_clock_create(out ulong outClock);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_clock_release(ulong clock);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_clock_set_time(ulong clock, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_clock_next(ulong clock, double effectTimeSeconds, uint steps, double milliseconds, out uint outOrder, out double outDelta);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_clock_is_behind(ulong clock, double effectTimeSeconds, out uint outBehind);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_parse_invitation(byte* json, ulong length, ref NativePreviewInvitation outInvitation, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_preview_validate_live_restart(byte* bytes, ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_session_validate_live_restart(byte* bytes, ulong byteCount);
    }
}
