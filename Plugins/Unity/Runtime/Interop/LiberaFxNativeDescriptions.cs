using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139 the C views of liberafx/Gpu.h and liberafx/Renderer.h: Core reads a scope's
    // GPU program JSON and render configuration, applies every engine-neutral rule and returns plain values. Unity only
    // resolves the identity strings (textures, materials, meshes) and creates its GPU state and draws. Layouts are
    // checked against Core's sizeof values in NativeDescriptions.ValidateLayout. Results are LiberaResult codes (0 = Ok).

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuPayloadInfo
    {
        public uint structSize;
        public uint containerCount, programCount, fluid2DCount, fluid3DCount;
        public uint generatedDrawBindingCount, ancestorProducerCount, parentScopeCount;
        public uint sortGroupCount;
        public fixed int sortGroupGlobalOrder[16];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuProgramInfo
    {
        public uint structSize, flags;
        public fixed byte nodeId[16];
        public uint capacity, customFloatStride;
        public double spawnRate;
        public fixed byte spawnRateSource[16];
        public uint spawnRateComponent;
        public uint resourceCount, rendererCount, topologyDrawCount, particleFieldCount;
        public uint fieldSourceTagCount, fieldSourceSlots, batchFallback; // #274 LIBERA_GPU_BATCH_FALLBACK_*
        public double fieldSourceCell;
        public fixed byte drawMatrixRows[64];
        public fixed byte emitterMatrixRows[64];
        public fixed byte discontinuityRows[96];
        public fixed byte burstCountNode[16], burstValueNode[16];
        public uint pointSetPublishCount, nodePackCount; // #140, #327
        public uint eventSpawnSet, eventSpawnPerEvent; // #212
        public uint constraintCount, reserved; // #469
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuConstraints
    {
        public uint structSize, iterations, substeps;
        public float compliance, bendCompliance, damping, breakStretch;
        public float collideRadius, collideFriction;
        public uint shapeCount;
        public fixed float shapes[64]; // #193 Constraint Shapes, eight floats each
        public uint idOffset, prevOffset, linkOffset, restOffset, invMassOffset, restScaleOffset, tensionOffset;
        public uint scratchFloat4PerParticle, linkWordsPerParticle;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuKernelInfo
    {
        public uint structSize, instructions, registers, threadsX, dispatchGroupsX, packetBytes;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuResourceInfo
    {
        public uint structSize, kind, slot, flags, stages, output;
        public fixed byte producer[16];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuRendererInfo
    {
        public uint structSize, kind, flags, reserved0;
        public double sizeScale;
        public uint targetKind, slotBlend, sortGroup;
        public int globalOrder;
        public uint order;
        public uint boundsMode;
        public double boundsPadding;
        public fixed double boundsCenter[3], boundsExtent[3];
        public uint renderStride, renderInstructions, renderRegisters;
        public fixed int renderSlots[6];
        public uint metaballMaxGridResolution;
        public double metaballIsoLevel, metaballVoxelSize;
        public uint spriteAnimationVersion, spriteAnimationPartCount;
        public fixed byte proceduralMaterial[16], proceduralTexture[16], proceduralModel[16];
        public uint materialCount, textureCount, inputCount, modelMaterialCount, modelTextureCount, modelInputCount;
        public uint sortMode, reserved; // #168 0 none, 1 view depth, 2 distance, 3 oldest first, 4 youngest first
        public double decalMaxAngle; // #175 Decal: degrees, 180 = every surface
        public double softDistance, cameraFadeStart, cameraFadeLength; // #219 built-in sprite fades, metres
        public uint sortMethod, sortResolution; // #226 0 exact, 1 cells, 2 buckets; cells per axis or buckets
        public uint viewDependent, reserved1; // #285 LIBERA_VIEW_DEPENDENT_* bits; 0 = evaluate once, share between cameras
        public uint lightType, lightMaximum; // #150 Light: 0 fake, 1 engine; how many engine lights at once
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuTopologyInfo
    {
        public uint structSize, rule, flags;
        public fixed byte nodeId[16];
        public uint trailPoints, subdivisions, maxNeighbors, metric, falloff, aggregate, passes, uvMode;
        public float radius, maxDistance, blendWeight, filterLength;
        public float maxAge, maxSegment, tailWidth, tailAlpha, minDistance, width, sizeScale;
        public float maxLength; // #149 Trail: the kernels' Center.w
        public fixed float uv[4], center[3], up[3], tint[4];
        public uint customStride, customLinkTo, customWidth, customColor, customInstructions, customRegisters, customInputCount;
        public uint renderInstructions, renderRegisters;
        public fixed byte drawMatrixRows[64];
        public uint targetKind, slotBlend, sortGroup;
        public int globalOrder;
        public uint order, boundsMode;
        public double boundsPadding;
        public fixed double boundsCenter[3], boundsExtent[3];
        // #181 the Material pin: a Procedural Material's id or an Engine Material's list lengths, and a surface's vertex capacity.
        public fixed byte proceduralMaterial[16];
        public uint materialCount, textureCount, inputCount, surfaceVertices;
        public uint viewDependent; // #285 LIBERA_VIEW_DEPENDENT_* bits; 0 = evaluate once, share between cameras
        public float exposureCompensation; // without a material: 0 follows the camera's exposure, 1 cancels it
        public uint curve, renderStride; // #409 Interpolate: LIBERA_RIBBON_CURVE_*; #494 the Render Graph's output row in floats
        public uint constraint, group; // #469 a link topology: the Constraint it feeds, the Constraints before it
        public int surfaceSet; // #479 Surface Edges: a Point Set of the scope; -1 for the other rules
        public uint reserved;
    }

    // #140 (docs/design/gpu-point-set-sources.md §3): one Point Set this program publishes; topology 0xffffffff = particles.
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeGpuPointSetPublish
    {
        public uint structSize, set, topology, points, primitives, slots, regionWords, scratchWords, events;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuParticleField
    {
        public uint structSize, field, channel, customOffset, customWidth;
        public fixed uint dims[3];
        public fixed double boxMin[3];
        public double cell;
    }

    // LiberaGpuFluid2DSettings / LiberaGpuFluid3DSettings end with forces[8] (LiberaGpuFluidForce, 12 words each), kept
    // here as raw words.
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuFluid2DSettings
    {
        public uint structSize, version, width, height, pressureIterations, maximumSubsteps, sourceEnabled, model;
        public float domainWidth, domainHeight, maximumStep, velocityDissipation, densityDissipation;
        public float sourceX, sourceY, sourceRadius, sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy, vorticity;
        public float gravity, initialWaterDepth, maximumWaterSpeed, fuelBurnRate, ignitionTemperature, heatYield, coolingRate,
            sourceTemperature;
        public float colorR, colorG, colorB, colorA, exposureCompensation, fieldDepth;
        public uint forceCount;
        public int pushedBy;
        public uint stepOrder, inLoop;
        public fixed uint forces[8 * 12];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuFluid3DSettings
    {
        public uint structSize, version, model, width, height, depth, pressureIterations, maximumSubsteps, sourceEnabled, marchSteps;
        public float domainWidth, domainHeight, domainDepth, maximumStep, velocityDissipation, densityDissipation, buoyancy, vorticity;
        public float sourceX, sourceY, sourceZ, sourceRadius, sourceAmount, sourceVelocityX, sourceVelocityY, sourceVelocityZ;
        public float fuelBurnRate, ignitionTemperature, heatYield, coolingRate, sourceTemperature;
        public float gravity, initialWaterLevel, maximumWaterSpeed;
        public float colorR, colorG, colorB, colorA, absorption, emission, foam, publishThreshold, exposureCompensation;
        public uint forceCount;
        public int pushedBy;
        public uint stepOrder, inLoop;
        public fixed uint forces[8 * 12];
        public NativeFluid3DLight light;
        public float sourceSeconds;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuFluidInfo
    {
        public uint structSize, flags;
        public fixed byte nodeId[16];
        public double sizeScale;
        public fixed byte drawMatrixRows[64];
        public uint fieldTagCount, fieldFactor;
        public fixed uint fieldDims[3];
        public uint fieldSourceTagCount, fieldSourceSlots, reserved0;
        public fixed double fieldBoxMin[3], fieldBoxSize[3];
        public double fieldSourceCell;
        public fixed double fieldGpuBoxMin[3], fieldGpuBoxSize[3];
        public fixed uint fieldGpuDims[3];
        public uint surfaceEventCount;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuGeneratedDrawBinding
    {
        public uint structSize;
        public fixed byte nodeId[16], producer[16];
        public int slot, association, index;
        public uint output, mainTexture;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeGpuAncestorProducer
    {
        public uint structSize;
        public fixed byte nodeId[16];
        public uint kind, hasContainer;
        public fixed byte container[16];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeRenderDescriptionInfo
    {
        public uint structSize, drawCount, sortGroupCount;
        public fixed int sortGroupGlobalOrder[16];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeDrawInfo
    {
        public uint structSize, kind;
        public fixed byte nodeId[16];
        public uint flags;
        public uint targetKind, slotBlend, sortGroup;
        public int globalOrder;
        public uint order;
        public uint boundsMode, reserved0;
        public double boundsPadding;
        public fixed double boundsCenter[3], boundsExtent[3];
        public uint spriteAnimationVersion, spriteAnimationPartCount;
        public fixed int renderSlots[6];
        public double drawScale, textSize;
        public float metaballIsoLevel, metaballVoxelSize;
        public uint metaballMaxGridResolution, sortMode; // #168 sortMode: 0 none, 1 view depth, 2 distance, 3 oldest first, 4 youngest first
        public fixed byte drawMatrixRows[64];
        public fixed byte proceduralTexture[16], proceduralMaterial[16], proceduralModel[16];
        public double decalMaxAngle; // #171 Decal: degrees, 180 = every surface
        public double softDistance, cameraFadeStart, cameraFadeLength; // #219 built-in sprite fades, metres
        public uint sortMethod, sortResolution; // #226 0 exact, 1 cells, 2 buckets; cells per axis or buckets
        public uint viewDependent, reserved1; // #285 LIBERA_VIEW_DEPENDENT_* bits; 0 = evaluate once, share between cameras
        public fixed byte rendererType[16]; // #302 DrawProject: the typeId its code registers with
        public uint lightType, maxLights; // #150 DrawLight
        public fixed byte systemNodeId[16]; // the system whose particles it draws: the id of the particle count and reads

        internal byte[] SystemNodeIdBytes() { fixed (byte* id = systemNodeId) return NativeDescriptions.Bytes(id); }
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeDrawInput
    {
        public uint structSize, width, sourceComponent, hasSource, hasParameter, parameterVector;
        public fixed byte source[16];
        public fixed double defaults[4];
        public int parameterSlot, parameterAssociation, parameterIndex, reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeRenderTargetSlot
    {
        public uint structSize;
        public uint blend, inUse, depthTest, usedChannels, format;
        public fixed float clear[4];
        public fixed byte name[68];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeDrawResource
    {
        public uint structSize;
        public int slot, association, index;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeDrawRibbon
    {
        public uint structSize, history, particles, crossRibbon, capacity, hasSourceDrawRows;
        public int field;
        public uint loop; // #186: 1 closes every strip (the adapter reads it from Core's definition)
        public double maxAge;
        public fixed byte source[16];
        public fixed byte sourceDrawRows[64];
        // LiberaRibbonOptions starts with facing and uvMode; the rest of the options and the topology are Core's (the
        // ribbon adapter reads them).
        public uint facing, uvMode;
        public fixed byte optionsAndTopology[168];
    }

    internal static unsafe class NativeDescriptions
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        internal const int Ok = 0, InsufficientWork = 4; // LIBERA_OK, LIBERA_INSUFFICIENT_WORK (LiberaFX.h)

        // LIBERA_GPU_* (Gpu.h)
        internal const uint StageSpawn = 0, StageUpdate = 1;
        internal const uint ResourceTexture2D = 0, ResourceSceneDepth = 1;
        internal const uint OutputNone = 0, OutputDye = 1, OutputColor = 2, OutputField = 3;
        internal const uint RendererSprite = 0, RendererModel = 1, RendererMetaball = 2, RendererDecal = 3, RendererLight = 4;
        internal const uint ProducerFluid2D = 0, ProducerFluid3D = 1;
        internal const uint ProgramHasSpawnRate = 1u << 0, ProgramDynamicSpawnRate = 1u << 1,
            ProgramHasFieldSource = 1u << 3, ProgramHasDrawMatrix = 1u << 4, ProgramHasEmitterMatrix = 1u << 5,
            ProgramHasDiscontinuity = 1u << 6, ProgramHasBurstTrigger = 1u << 7,
            ProgramHasEventSpawn = 1u << 8; // #212
        internal const uint ResourceGenerated = 1u << 0;
        internal const uint RendererFrameBlend = 1u << 0, RendererHasSpriteAnimation = 1u << 1,
            RendererHasProceduralMaterial = 1u << 2, RendererHasProceduralTexture = 1u << 3, RendererHasModel = 1u << 4,
            RendererHasBounds = 1u << 6, RendererHasProceduralModel = 1u << 7;
        internal const uint TopologyIncludeSelf = 1u << 0, TopologyCameraFacing = 1u << 1, TopologyCrossRibbon = 1u << 2,
            TopologyHasCustom = 1u << 4, TopologyCustomWrap = 1u << 5,
            TopologyHasRenderGraph = 1u << 6, TopologyHasDrawMatrix = 1u << 7, TopologyHasBounds = 1u << 8,
            TopologyPublishOnly = 1u << 9, TopologyHasProceduralMaterial = 1u << 10,
            TopologyLoop = 1u << 11, // #186: the renderer's Loop
            TopologyLinks = 1u << 12, TopologyLinksBend = 1u << 13, // #193: a Constraint Solver link topology (Bend links)
            TopologyDirect = 1u << 14; // #286: drawn by a Direct Draw's card (its own Draw Matrix alone)
        internal const uint FluidHasDrawMatrix = 1u << 0, FluidAutomaticPlane = 1u << 1, FluidHasFieldSource = 1u << 2;
        internal const uint StringRenderView = 0, StringProgramId = 1, StringContentHash = 2, StringKernelId = 4,
            StringResourceId = 6, StringResourcePath = 7, StringRendererFlowId = 9, StringRendererMaterial = 10, StringRendererTargetSlot = 11,
            StringRendererModelAsset = 12, StringTopologyMaterial = 14, StringTopologyTargetSlot = 15,
            StringFieldSourceTag = 16, StringFluid2DMaterial = 17, StringFluid2DFieldTag = 18, StringFluid3DSourceTag = 19,
            StringFluid3DFieldTag = 20, StringGeneratedDrawName = 21, StringRendererMaterialParameter = 22, // #300
            StringNodePack = 23, StringNodePackExported = 24, StringNodePackRunning = 25, // #327
            StringFluid2DTexture = 26;
        internal const uint ValuesParentScopes = 1, ValuesKernelPacket = 2, ValuesRendererRenderGraph = 3,
            ValuesRendererSpriteAnimation = 4, ValuesTopologyCustomPacket = 5, ValuesTopologyCustomInputs = 6,
            ValuesTopologyRenderGraph = 7, ValuesRendererMaterialParameters = 8; // #300

        // LIBERA_DRAW_* (Renderer.h)
        internal const uint DrawSprite = 0, DrawModel = 1, DrawMetaball = 2, DrawRibbon = 3, DrawDebugText = 4, DrawDebugModel = 5, DrawDecal = 6,
            DrawProject = 7, // #302 a renderer of the project
            DrawLight = 8; // #150
        internal const uint TargetFramebuffer = 0, TargetRenderTexture = 1;
        // #285 LIBERA_VIEW_DEPENDENT_VIEW_ROWS | _PROJECTION | _SORT: what a CPU card evaluates again for another camera.
        internal const uint ViewDependentPerCamera = 1u | 2u | 4u;
        internal const uint BoundsAuto = 0, BoundsFixed = 1, BoundsCamera = 2;
        internal const uint DrawHasDrawMatrix = 1u << 0, DrawHasSpriteAnimation = 1u << 1, DrawHasProceduralTexture = 1u << 2,
            DrawHasProceduralMaterial = 1u << 3, DrawHasProceduralModel = 1u << 4, DrawFrameBlend = 1u << 5,
            DrawHasRenderGraph = 1u << 7;
        internal const uint DrawStringMaterial = 0, DrawStringTargetSlot = 1, DrawStringText = 2, DrawStringModelAsset = 3, DrawStringUnmerged = 6,
            DrawStringRenderer = 7; // #302
        internal const uint ListMaterials = 0, ListTextures = 1, ListInputs = 2, ListModelMaterials = 3, ListModelTextures = 4,
            ListModelInputs = 5, ListSpriteAnimation = 6, ListMaterialCustomSlots = 7, ListRibbonPoints = 8, ListRibbonProgram = 9,
            ListMaterialParameters = 12; // #300

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_read(byte* containers, ulong containerBytes, byte* programs,
            ulong programBytes, byte* renderConfiguration, ulong renderConfigurationBytes, uint featureLevel, out IntPtr payload, byte* message,
            ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_read_program(byte* delivery, ulong deliveryBytes, out IntPtr payload,
            byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_gpu_payload_destroy(IntPtr payload);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_set_project_operators(byte* json, ulong byteCount, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_node_pack_notice(IntPtr payload, uint program, uint index, byte* effect,
            byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_info(IntPtr payload, ref NativeGpuPayloadInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_program(IntPtr payload, uint program, ref NativeGpuProgramInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_constraints(IntPtr payload, uint program, uint constraint, ref NativeGpuConstraints constraints);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_kernel(IntPtr payload, uint program, uint stage, ref NativeGpuKernelInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_resource(IntPtr payload, uint program, uint resource, ref NativeGpuResourceInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_renderer(IntPtr payload, uint program, uint renderer, ref NativeGpuRendererInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_renderer_input(IntPtr payload, uint program, uint renderer, uint list,
            uint index, ref NativeDrawInput input);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_renderer_resource(IntPtr payload, uint program, uint renderer, uint list,
            uint index, ref NativeDrawResource resource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_renderer_list_string(IntPtr payload, uint program, uint renderer, uint list,
            uint index, uint part, byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_topology(IntPtr payload, uint program, uint draw, ref NativeGpuTopologyInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_topology_input(IntPtr payload, uint program, uint draw, uint list,
            uint index, ref NativeDrawInput input);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_topology_resource(IntPtr payload, uint program, uint draw, uint list,
            uint index, ref NativeDrawResource resource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_topology_list_string(IntPtr payload, uint program, uint draw, uint list,
            uint index, uint part, byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_particle_field(IntPtr payload, uint program, uint index, ref NativeGpuParticleField field);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_point_set_publish(IntPtr payload, uint program, uint index, ref NativeGpuPointSetPublish publish);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_fluid3d_events(IntPtr payload, uint fluid, uint index, ref NativeGpuPointSetPublish publish,
            out float amount, out float fromSpeed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_fluid(IntPtr payload, uint volume, uint fluid, ref NativeGpuFluidInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_fluid2d_settings(IntPtr payload, uint fluid, ref NativeGpuFluid2DSettings settings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_fluid3d_settings(IntPtr payload, uint fluid, ref NativeGpuFluid3DSettings settings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_generated_draw_binding(IntPtr payload, uint index, ref NativeGpuGeneratedDrawBinding binding);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_ancestor_producer(IntPtr payload, uint index, ref NativeGpuAncestorProducer producer);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_string(IntPtr payload, uint which, uint owner, uint index, uint part,
            byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_values(IntPtr payload, uint which, uint owner, uint index, void* destination,
            ulong capacity, out ulong count);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_describe(byte* json, ulong byteCount, uint includePreview, uint featureLevel, out IntPtr description,
            byte* message, ulong messageCapacity);
        // #574 the project's render target slots
        internal const int RenderTargetSlots = 8;
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_target_slots_view(byte* block, ulong byteCount, NativeRenderTargetSlot* slots, uint capacity,
            out uint count, byte* message, ulong messageCapacity);
#if UNITY_EDITOR
        internal const int RenderTargetSlotBlockBytes = 808;
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_target_slots_convert(byte* json, ulong byteCount, byte* block, uint capacity, out uint size,
            byte* message, ulong messageCapacity);
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern float libera_render_target_slot_scale(double scale);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_spawnable_host_render_description(ulong host, uint scope, uint includePreview, uint featureLevel,
            out IntPtr description, byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_spawnable_host_gpu_payload(ulong host, uint scope, uint featureLevel, out IntPtr payload,
            byte* message, ulong messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_effect_plan_hold(byte* bytes, ulong byteCount, out IntPtr plan);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_effect_plan_release(IntPtr plan);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_effect_plan_read_ahead(IntPtr plan, uint featureLevel, uint includePreview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_render_description_destroy(IntPtr description);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_info(IntPtr description, ref NativeRenderDescriptionInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_render_view(IntPtr description, byte* destination, ulong capacity,
            out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw(IntPtr description, uint draw, ref NativeDrawInfo info);
        // #146/#185 quality and LOD of draws (Renderer.h, Gpu.h).
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_lod_default_tier(IntPtr description, out uint tier);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_levels_entry(IntPtr description, uint draw, out int entry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_may_share_batch(IntPtr description, uint draw, uint gpuParticles, out uint may);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_gpu_payload_draw_levels_entry(IntPtr payload, uint program, uint kind, uint index,
            out int entry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_string(IntPtr description, uint draw, uint which,
            byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_render_graph(IntPtr description, uint draw, byte* destination,
            ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_list_count(IntPtr description, uint draw, uint list, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_input(IntPtr description, uint draw, uint list, uint index,
            ref NativeDrawInput input);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_resource(IntPtr description, uint draw, uint list, uint index,
            ref NativeDrawResource resource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_list_string(IntPtr description, uint draw, uint list,
            uint index, uint part, byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_values(IntPtr description, uint draw, uint list,
            void* destination, ulong capacity, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_draw_ribbon(IntPtr description, uint draw, ref NativeDrawRibbon ribbon);

        private static bool layoutChecked;

        // sizeof() of each C struct on 64-bit targets (Core writes only the fields that fit structSize, so a mismatch
        // would silently drop values).
        internal static void ValidateLayout()
        {
            if (layoutChecked) return;
            Check<NativeGpuPayloadInfo>(100); Check<NativeGpuProgramInfo>(376); Check<NativeGpuConstraints>(332);
            Check<NativeGpuKernelInfo>(24); Check<NativeGpuResourceInfo>(40); Check<NativeGpuRendererInfo>(304);
            Check<NativeGpuTopologyInfo>(408); Check<NativeGpuParticleField>(64); Check<NativeGpuPointSetPublish>(36); Check<NativeGpuFluid2DSettings>(540);
            Check<NativeGpuFluid3DSettings>(664); Check<NativeGpuFluidInfo>(248); Check<NativeGpuGeneratedDrawBinding>(56);
            Check<NativeGpuAncestorProducer>(44); Check<NativeRenderDescriptionInfo>(76); Check<NativeDrawInfo>(376);
            Check<NativeDrawInput>(88); Check<NativeDrawResource>(16); Check<NativeRenderTargetSlot>(108); Check<NativeDrawRibbon>(296);
            Check<NativeDrawCpuSpriteGpu>(80); Check<NativeCpuSpriteGpuInput>(16); Check<NativeCpuSpriteGpuBox>(56);
            Check<NativeMaterialParameterBlock>(28); Check<NativeMaterialParameterPass>(64);
            Check<NativeDrawBatchMember>(264); Check<NativeDrawBatchInput>(32); Check<NativeDrawBatch>(96); Check<NativeDrawBatchOutput>(72);
            layoutChecked = true;
        }

        private static void Check<T>(int expected) where T : struct
        {
            var actual = Marshal.SizeOf<T>();
            if (actual != expected)
                throw new InvalidOperationException(typeof(T).Name + " is " + actual + " bytes; the native layout is " + expected + ".");
        }

        internal static string Message(byte* buffer)
        {
            var length = 0;
            while (length < 1024 && buffer[length] != 0) ++length;
            return Encoding.UTF8.GetString(buffer, length);
        }

        // The usual copy rule: query the byte count, then copy.
        internal delegate int StringCall(byte* destination, ulong capacity, out ulong byteCount);

        internal static string ReadString(StringCall call, string what)
        {
            var result = call(null, 0, out var count);
            if (result != Ok && result != InsufficientWork) throw new InvalidOperationException(what + " failed (" + result + ").");
            if (count == 0) return string.Empty;
            var bytes = new byte[count];
            fixed (byte* destination = bytes)
            {
                result = call(destination, count, out count);
                if (result != Ok) throw new InvalidOperationException(what + " failed (" + result + ").");
            }
            return Encoding.UTF8.GetString(bytes, 0, (int)count);
        }

        internal delegate int ValuesCall(void* destination, ulong capacity, out ulong count);

        internal static T[] ReadValues<T>(ValuesCall call, string what) where T : unmanaged
        {
            var result = call(null, 0, out var count);
            if (result != Ok && result != InsufficientWork) throw new InvalidOperationException(what + " failed (" + result + ").");
            if (count == 0) return Array.Empty<T>();
            var values = new T[count];
            fixed (T* destination = values)
            {
                result = call(destination, count, out count);
                if (result != Ok) throw new InvalidOperationException(what + " failed (" + result + ").");
            }
            return values;
        }

        internal static void Require(int result, string what)
        {
            if (result != Ok) throw new InvalidOperationException(what + " failed (" + result + ").");
        }

        private static readonly char[] Hex = "0123456789abcdef".ToCharArray();

        /// <summary>Core's big-endian GUID bytes as the canonical lower-case GUID text.</summary>
        internal static string Guid(byte* bytes)
        {
            var text = new char[36];
            var at = 0;
            for (var index = 0; index < 16; ++index)
            {
                if (index == 4 || index == 6 || index == 8 || index == 10) text[at++] = '-';
                text[at++] = Hex[bytes[index] >> 4];
                text[at++] = Hex[bytes[index] & 15];
            }
            return new string(text);
        }

        internal static byte[] Bytes(byte* bytes, int count = 16)
        {
            var result = new byte[count];
            for (var index = 0; index < count; ++index) result[index] = bytes[index];
            return result;
        }

        /// <summary>count rows of 16 GUID bytes (Draw / Emitter Matrix rows, discontinuity rows).</summary>
        internal static byte[][] Rows(byte* bytes, int count)
        {
            var rows = new byte[count][];
            for (var row = 0; row < count; ++row) rows[row] = Bytes(bytes + row * 16);
            return rows;
        }

        internal static bool IsZero(byte* bytes)
        {
            for (var index = 0; index < 16; ++index)
                if (bytes[index] != 0) return false;
            return true;
        }
    }

    /// <summary>One scope's GPU payload read by Core (libera_gpu_payload_read); immutable, destroyed once.</summary>
    internal sealed unsafe class NativeGpuPayload : IDisposable
    {
        private IntPtr handle;
        internal NativeGpuPayloadInfo Info;

        private NativeGpuPayload(IntPtr handle)
        {
            this.handle = handle;
            Info.structSize = (uint)sizeof(NativeGpuPayloadInfo);
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_info(handle, ref Info), "libera_gpu_payload_info");
        }

        /// <summary>Reads containers, the program manifest and the render configuration of one scope (any may be empty).</summary>
        internal static NativeGpuPayload Read(byte[] containers, byte[] programs, byte[] renderConfiguration, uint featureLevel = 0)
        {
            NativeDescriptions.ValidateLayout();
            _ = LiberaFxProjectShaders.Current; // #327: Core knows the project's operators before a package names them
            containers ??= Array.Empty<byte>();
            programs ??= Array.Empty<byte>();
            renderConfiguration ??= Array.Empty<byte>();
            var message = stackalloc byte[1024];
            message[0] = 0;
            IntPtr handle;
            int result;
            fixed (byte* c = containers)
            fixed (byte* p = programs)
            fixed (byte* r = renderConfiguration)
                result = NativeDescriptions.libera_gpu_payload_read(c, (ulong)containers.Length, p, (ulong)programs.Length, r,
                    (ulong)renderConfiguration.Length, featureLevel, out handle, message, 1024);
            if (result != NativeDescriptions.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("GPU payload rejected by Core (" + result + "): " + NativeDescriptions.Message(message));
            return new NativeGpuPayload(handle);
        }

        /// <summary>#394: the same for a scope of the package that the host plays (0: the effect, 1 + i: template i); Core reads it once for
        /// all plays of the effect.</summary>
        internal static NativeGpuPayload Of(ulong host, uint scope, uint featureLevel = 0)
        {
            NativeDescriptions.ValidateLayout();
            _ = LiberaFxProjectShaders.Current;
            var message = stackalloc byte[1024];
            message[0] = 0;
            var result = NativeDescriptions.libera_spawnable_host_gpu_payload(host, scope, featureLevel, out var handle, message, 1024);
            if (result != NativeDescriptions.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("GPU payload rejected by Core (" + result + "): " + NativeDescriptions.Message(message));
            return new NativeGpuPayload(handle);
        }

        /// <summary>One program delivery on its own (a programs[i].delivery object or a standalone .lfxgpu bundle).</summary>
        internal static NativeGpuPayload ReadProgram(byte[] delivery)
        {
            NativeDescriptions.ValidateLayout();
            _ = LiberaFxProjectShaders.Current;
            delivery ??= Array.Empty<byte>();
            var message = stackalloc byte[1024];
            message[0] = 0;
            IntPtr handle;
            int result;
            fixed (byte* d = delivery)
                result = NativeDescriptions.libera_gpu_payload_read_program(d, (ulong)delivery.Length, out handle, message, 1024);
            if (result != NativeDescriptions.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("GPU program rejected by Core (" + result + "): " + NativeDescriptions.Message(message));
            return new NativeGpuPayload(handle);
        }

        /// <summary>#327: the operators of the project's interpreter, for payloads read from now on; null: none. Returns Core's reason, or null.</summary>
        internal static string SetProjectOperators(byte[] list)
        {
            var message = stackalloc byte[1024];
            message[0] = 0;
            fixed (byte* json = list)
                return NativeDescriptions.libera_gpu_set_project_operators(json, (ulong)(list?.Length ?? 0), message, 1024) == NativeDescriptions.Ok
                    ? null : NativeDescriptions.Message(message);
        }

        /// <summary>#327: the project's node packs whose functions a program runs. effect: its name in the log line.</summary>
        internal LiberaFxNodePackUse[] NodePacks(uint program, uint count, string effect)
        {
            if (count == 0) return Array.Empty<LiberaFxNodePackUse>();
            var packs = new LiberaFxNodePackUse[count];
            var name = System.Text.Encoding.UTF8.GetBytes((effect ?? "") + "\0");
            fixed (byte* text = name)
                for (var index = 0u; index < count; ++index)
                {
                    NativeDescriptions.libera_gpu_payload_node_pack_notice(Handle, program, index, text, null, 0, out var size);
                    var line = new byte[size];
                    fixed (byte* destination = line)
                        if (size != 0)
                            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_node_pack_notice(Handle, program, index, text,
                                destination, size, out size), "libera_gpu_payload_node_pack_notice");
                    packs[index] = new LiberaFxNodePackUse
                    {
                        Id = String(NativeDescriptions.StringNodePack, program, index),
                        ExportedVersion = String(NativeDescriptions.StringNodePackExported, program, index),
                        Version = String(NativeDescriptions.StringNodePackRunning, program, index),
                        notice = System.Text.Encoding.UTF8.GetString(line)
                    };
                }
            return packs;
        }

        internal NativeGpuProgramInfo Program(uint program)
        {
            var info = new NativeGpuProgramInfo { structSize = (uint)sizeof(NativeGpuProgramInfo) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_program(Handle, program, ref info), "libera_gpu_payload_program");
            return info;
        }

        internal NativeGpuResourceInfo Resource(uint program, uint resource)
        {
            var info = new NativeGpuResourceInfo { structSize = (uint)sizeof(NativeGpuResourceInfo) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_resource(Handle, program, resource, ref info),
                "libera_gpu_payload_resource");
            return info;
        }

        /// <summary>#146/#185 the quality / LOD entry of a renderer (kind 0) or topology draw (kind 1); -1 = none.</summary>
        internal int LevelsEntry(uint program, uint kind, uint index)
        {
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_draw_levels_entry(Handle, program, kind, index, out var entry),
                "libera_gpu_payload_draw_levels_entry");
            return entry;
        }

        internal NativeGpuRendererInfo Renderer(uint program, uint renderer)
        {
            var info = new NativeGpuRendererInfo { structSize = (uint)sizeof(NativeGpuRendererInfo) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_renderer(Handle, program, renderer, ref info),
                "libera_gpu_payload_renderer");
            return info;
        }

        internal NativeDrawInput RendererInput(uint program, uint renderer, uint list, uint index)
        {
            var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_renderer_input(Handle, program, renderer, list, index,
                ref input), "libera_gpu_payload_renderer_input");
            return input;
        }

        internal NativeDrawResource RendererResource(uint program, uint renderer, uint list, uint index)
        {
            var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_renderer_resource(Handle, program, renderer, list, index,
                ref resource), "libera_gpu_payload_renderer_resource");
            return resource;
        }

        internal NativeGpuTopologyInfo Topology(uint program, uint draw)
        {
            var info = new NativeGpuTopologyInfo { structSize = (uint)sizeof(NativeGpuTopologyInfo) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_topology(Handle, program, draw, ref info),
                "libera_gpu_payload_topology");
            return info;
        }

        internal NativeGpuParticleField ParticleField(uint program, uint index)
        {
            var field = new NativeGpuParticleField { structSize = (uint)sizeof(NativeGpuParticleField) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_particle_field(Handle, program, index, ref field),
                "libera_gpu_payload_particle_field");
            return field;
        }

        internal NativeGpuPointSetPublish PointSetPublish(uint program, uint index)
        {
            var publish = new NativeGpuPointSetPublish { structSize = (uint)sizeof(NativeGpuPointSetPublish) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_point_set_publish(Handle, program, index, ref publish),
                "libera_gpu_payload_point_set_publish");
            return publish;
        }

        /// <summary>#399: a Point Set that the water of a Fluid 3D fills.</summary>
        internal NativeGpuPointSetPublish Fluid3DEvents(uint fluid, uint index, out float amount, out float fromSpeed)
        {
            var publish = new NativeGpuPointSetPublish { structSize = (uint)sizeof(NativeGpuPointSetPublish) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_fluid3d_events(Handle, fluid, index, ref publish, out amount, out fromSpeed),
                "libera_gpu_payload_fluid3d_events");
            return publish;
        }

        /// <summary>volume 0: a Fluid 2D, 1: a Fluid 3D.</summary>
        internal NativeGpuFluidInfo Fluid(uint volume, uint fluid)
        {
            var info = new NativeGpuFluidInfo { structSize = (uint)sizeof(NativeGpuFluidInfo) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_fluid(Handle, volume, fluid, ref info), "libera_gpu_payload_fluid");
            return info;
        }

        internal NativeGpuFluid2DSettings Fluid2DSettings(uint fluid)
        {
            var settings = new NativeGpuFluid2DSettings { structSize = (uint)sizeof(NativeGpuFluid2DSettings) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_fluid2d_settings(Handle, fluid, ref settings),
                "libera_gpu_payload_fluid2d_settings");
            return settings;
        }

        internal NativeGpuFluid3DSettings Fluid3DSettings(uint fluid)
        {
            var settings = new NativeGpuFluid3DSettings { structSize = (uint)sizeof(NativeGpuFluid3DSettings) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_fluid3d_settings(Handle, fluid, ref settings),
                "libera_gpu_payload_fluid3d_settings");
            return settings;
        }

        internal NativeGpuGeneratedDrawBinding GeneratedDrawBinding(uint index)
        {
            var binding = new NativeGpuGeneratedDrawBinding { structSize = (uint)sizeof(NativeGpuGeneratedDrawBinding) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_generated_draw_binding(Handle, index, ref binding),
                "libera_gpu_payload_generated_draw_binding");
            return binding;
        }

        internal IntPtr Handle => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(NativeGpuPayload));

        internal string String(uint which, uint owner = 0, uint index = 0, uint part = 0)
        {
            var payload = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_gpu_payload_string(payload, which, owner, index, part, destination, capacity, out count),
                "libera_gpu_payload_string");
        }

        internal T[] Values<T>(uint which, uint owner = 0, uint index = 0) where T : unmanaged
        {
            var payload = Handle;
            return NativeDescriptions.ReadValues<T>((void* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_gpu_payload_values(payload, which, owner, index, destination, capacity, out count),
                "libera_gpu_payload_values");
        }

        // #181: a topology draw's Engine Material entries.
        internal NativeDrawInput TopologyInput(uint program, uint draw, uint list, uint index)
        {
            var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_topology_input(Handle, program, draw, list, index,
                ref input), "libera_gpu_payload_topology_input");
            return input;
        }

        internal NativeDrawResource TopologyResource(uint program, uint draw, uint list, uint index)
        {
            var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
            NativeDescriptions.Require(NativeDescriptions.libera_gpu_payload_topology_resource(Handle, program, draw, list, index,
                ref resource), "libera_gpu_payload_topology_resource");
            return resource;
        }

        internal string TopologyListString(uint program, uint draw, uint list, uint index, uint part)
        {
            var payload = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_gpu_payload_topology_list_string(payload, program, draw, list, index, part,
                    destination, capacity, out count), "libera_gpu_payload_topology_list_string");
        }

        internal string RendererListString(uint program, uint renderer, uint list, uint index, uint part)
        {
            var payload = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_gpu_payload_renderer_list_string(payload, program, renderer, list, index, part,
                    destination, capacity, out count), "libera_gpu_payload_renderer_list_string");
        }

        public void Dispose()
        {
            if (handle == IntPtr.Zero) return;
            NativeDescriptions.libera_gpu_payload_destroy(handle);
            handle = IntPtr.Zero;
        }
    }

    /// <summary>A render configuration described by Core (libera_render_describe); immutable, destroyed once.</summary>
    internal sealed unsafe class NativeRenderDescription : IDisposable
    {
        private IntPtr handle;
        internal NativeRenderDescriptionInfo Info;

        private NativeRenderDescription(IntPtr handle)
        {
            this.handle = handle;
            Info.structSize = (uint)sizeof(NativeRenderDescriptionInfo);
            NativeDescriptions.Require(NativeDescriptions.libera_render_description_info(handle, ref Info),
                "libera_render_description_info");
        }

        /// <summary>Describes a render configuration; includePreview keeps the preview-only debug draws, and what is off at featureLevel
        /// (NativeSpawnableHost.FeatureLevel; 0 = none) is left out.</summary>
        internal static NativeRenderDescription Describe(byte[] json, bool includePreview, uint featureLevel = 0)
        {
            NativeDescriptions.ValidateLayout();
            var message = stackalloc byte[1024];
            message[0] = 0;
            IntPtr handle;
            int result;
            fixed (byte* bytes = json)
                result = NativeDescriptions.libera_render_describe(bytes, (ulong)json.Length, includePreview ? 1u : 0u, featureLevel,
                    out handle, message, 1024);
            if (result != NativeDescriptions.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("Render configuration rejected by Core (" + result + "): " +
                    NativeDescriptions.Message(message));
            return new NativeRenderDescription(handle);
        }

        /// <summary>#394: the same for a scope of the package that the host plays (0: the effect, 1 + i: template i); Core reads it once for
        /// all plays of the effect.</summary>
        internal static NativeRenderDescription Of(ulong host, uint scope, bool includePreview, uint featureLevel = 0)
        {
            NativeDescriptions.ValidateLayout();
            var message = stackalloc byte[1024];
            message[0] = 0;
            var result = NativeDescriptions.libera_spawnable_host_render_description(host, scope, includePreview ? 1u : 0u, featureLevel,
                out var handle, message, 1024);
            if (result != NativeDescriptions.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("Render configuration rejected by Core (" + result + "): " +
                    NativeDescriptions.Message(message));
            return new NativeRenderDescription(handle);
        }

        internal IntPtr Handle => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(NativeRenderDescription));

        internal string RenderView()
        {
            var description = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_render_description_render_view(description, destination, capacity, out count),
                "libera_render_description_render_view");
        }

        /// <summary>#146/#185 a draw's quality / LOD entry; -1 = every tier and band.</summary>
        internal int LevelsEntry(uint draw)
        {
            NativeDescriptions.Require(NativeDescriptions.libera_render_description_draw_levels_entry(Handle, draw, out var entry),
                "libera_render_description_draw_levels_entry");
            return entry;
        }

        /// <summary>#265: whether this draw may be one with the same draw of other effects. gpuParticles: the scope has a GPU system.</summary>
        internal bool MayShareBatch(uint draw, bool gpuParticles)
        {
            NativeDescriptions.Require(NativeDescriptions.libera_render_description_draw_may_share_batch(Handle, draw, gpuParticles ? 1u : 0u, out var may),
                "libera_render_description_draw_may_share_batch");
            return may != 0;
        }

        /// <summary>#146/#185 the scope's quality / LOD table, or null when no draw is limited.</summary>
        internal LiberaFxLodLevels Levels()
        {
            NativeInstance.Check(NativeLod.libera_lod_levels_create(Handle, out var levels));
            if (levels == IntPtr.Zero) return null;
            NativeDescriptions.Require(NativeDescriptions.libera_render_description_lod_default_tier(Handle, out var defaultTier),
                "libera_render_description_lod_default_tier");
            return new LiberaFxLodLevels(levels, (int)defaultTier);
        }

        internal NativeDrawInfo Draw(uint draw)
        {
            var info = new NativeDrawInfo { structSize = (uint)sizeof(NativeDrawInfo) };
            NativeDescriptions.Require(NativeDescriptions.libera_render_description_draw(Handle, draw, ref info),
                "libera_render_description_draw");
            return info;
        }

        internal string DrawString(uint draw, uint which)
        {
            var description = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_render_description_draw_string(description, draw, which, destination, capacity, out count),
                "libera_render_description_draw_string");
        }

        internal byte[] RenderGraph(uint draw)
        {
            var description = Handle;
            var bytes = NativeDescriptions.ReadValues<byte>((void* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_render_description_draw_render_graph(description, draw, (byte*)destination, capacity,
                    out count), "libera_render_description_draw_render_graph");
            return bytes.Length == 0 ? null : bytes;
        }

        internal uint ListCount(uint draw, uint list)
        {
            NativeDescriptions.Require(NativeDescriptions.libera_render_description_draw_list_count(Handle, draw, list, out var count),
                "libera_render_description_draw_list_count");
            return count;
        }

        internal string ListString(uint draw, uint list, uint index, uint part)
        {
            var description = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_render_description_draw_list_string(description, draw, list, index, part, destination,
                    capacity, out count), "libera_render_description_draw_list_string");
        }

        internal T[] Values<T>(uint draw, uint list) where T : unmanaged
        {
            var description = Handle;
            return NativeDescriptions.ReadValues<T>((void* destination, ulong capacity, out ulong count) =>
                NativeDescriptions.libera_render_description_draw_values(description, draw, list, destination, capacity, out count),
                "libera_render_description_draw_values");
        }

        // A prepared renderer may keep the description, and nobody disposes a prepared renderer.
        ~NativeRenderDescription() => Free();

        public void Dispose()
        {
            Free();
            GC.SuppressFinalize(this);
        }

        private void Free()
        {
            if (handle != IntPtr.Zero) NativeDescriptions.libera_render_description_destroy(handle);
            handle = IntPtr.Zero;
        }
    }

    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            // #394: a scope of the package it plays (0: the effect, 1 + i: template i), read once for all plays of the effect.
            internal NativeRenderDescription RenderDescription(uint scope, bool includePreview) =>
                NativeRenderDescription.Of(handle, scope, includePreview);
            internal NativeGpuPayload GpuPayload(uint scope) => NativeGpuPayload.Of(handle, scope);
        }
    }
}
