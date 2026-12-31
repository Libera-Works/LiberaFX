using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139 the C views of liberafx/Gpu.h and liberafx/Renderer.h: Core reads a scope's
    // GPU work and render configuration, applies every engine-neutral rule and returns plain values. Unity only
    // resolves the identity strings (textures, materials, meshes) and creates its GPU state and draws. Layouts are
    // generated. Results are LiberaResult codes (0 = Ok).

    internal static unsafe class NativeDescriptions
    {
        internal const NativeResult Ok = NativeResult.Ok, InsufficientWork = NativeResult.InsufficientWork;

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
            TopologyHasRenderGraph = 1u << 6, TopologyHasDrawMatrix = 1u << 7, TopologyHasLook = 1u << 15, TopologyHasBounds = 1u << 8,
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
            ValuesTopologyRenderGraph = 7, ValuesRendererMaterialParameters = 8, // #300
            ValuesTopologyPointValues = 9; // #225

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

        // #574 the project's render target slots
        internal const int RenderTargetSlots = 8;
#if UNITY_EDITOR
        internal const int RenderTargetSlotBlockBytes = 808;
#endif

        internal static string Message(byte* buffer)
        {
            var length = 0;
            while (length < 1024 && buffer[length] != 0) ++length;
            return Encoding.UTF8.GetString(buffer, length);
        }

        // The usual copy rule: query the byte count, then copy.
        internal delegate NativeResult StringCall(byte* destination, ulong capacity, out ulong byteCount);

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

        internal delegate NativeResult ValuesCall(void* destination, ulong capacity, out ulong count);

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

        internal static void Require(NativeResult result, string what)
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
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_info(handle, ref Info), "libera_gpu_payload_info");
        }

        /// <summary>Reads the GPU work (an LFGE block) and the render configuration of one scope; either may be empty.</summary>
        internal static NativeGpuPayload Read(byte[] gpu, byte[] renderConfiguration, uint featureLevel = 0)
        {
            _ = LiberaFxProjectShaders.Current; // #327: Core knows the project's operators before a package names them
            gpu ??= Array.Empty<byte>();
            renderConfiguration ??= Array.Empty<byte>();
            var message = stackalloc byte[1024];
            message[0] = 0;
            IntPtr handle;
            NativeResult result;
            fixed (byte* g = gpu)
            fixed (byte* r = renderConfiguration)
                result = LiberaNative.libera_gpu_payload_read(g, (ulong)gpu.Length, r, (ulong)renderConfiguration.Length, featureLevel, out handle, message, 1024);
            if (result != NativeDescriptions.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("GPU payload rejected by Core (" + result + "): " + NativeDescriptions.Message(message));
            return new NativeGpuPayload(handle);
        }

        /// <summary>#394: the same for a scope of the package that the host plays (0: the effect, 1 + i: template i); Core reads it once for
        /// all plays of the effect.</summary>
        internal static NativeGpuPayload Of(ulong host, uint scope, uint featureLevel = 0)
        {
            _ = LiberaFxProjectShaders.Current;
            var message = stackalloc byte[1024];
            message[0] = 0;
            var result = LiberaNative.libera_spawnable_host_gpu_payload(host, scope, featureLevel, out var handle, message, 1024);
            if (result != NativeDescriptions.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("GPU payload rejected by Core (" + result + "): " + NativeDescriptions.Message(message));
            return new NativeGpuPayload(handle);
        }

        /// <summary>One program on its own: the bytes of a .lfxgpu file.</summary>
        internal static NativeGpuPayload ReadProgram(byte[] gpu)
        {
            _ = LiberaFxProjectShaders.Current;
            gpu ??= Array.Empty<byte>();
            var message = stackalloc byte[1024];
            message[0] = 0;
            IntPtr handle;
            NativeResult result;
            fixed (byte* g = gpu)
                result = LiberaNative.libera_gpu_payload_read_program(g, (ulong)gpu.Length, out handle, message, 1024);
            if (result != NativeDescriptions.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("GPU program rejected by Core (" + result + "): " + NativeDescriptions.Message(message));
            return new NativeGpuPayload(handle);
        }

        /// <summary>#327: the operators of the project's interpreter, for payloads read from now on; null: none. Returns Core's reason, or null.</summary>
        internal static string SetProjectOperators(byte[] list)
        {
            var message = stackalloc byte[1024];
            message[0] = 0;
            fixed (byte* block = list)
                return LiberaNative.libera_gpu_set_project_operators(block, (ulong)(list?.Length ?? 0), message, 1024) == NativeDescriptions.Ok
                    ? null : NativeDescriptions.Message(message);
        }

        /// <summary>#589: the hashes of the shipped shader that a project's list was made from, and of the list itself. Returns Core's reason, or null.</summary>
        internal static string ProjectShadersIdentity(byte[] list, out string shipped, out string table)
        {
            byte* message = stackalloc byte[1024], first = stackalloc byte[65], second = stackalloc byte[9];
            message[0] = first[0] = second[0] = 0;
            NativeResult result;
            fixed (byte* block = list)
                result = LiberaNative.libera_gpu_project_shaders_identity(block, (ulong)(list?.Length ?? 0), first, 65, second, 9, message, 1024);
            shipped = NativeDescriptions.Message(first);
            table = NativeDescriptions.Message(second);
            if (result == NativeDescriptions.Ok) return null;
            var reason = NativeDescriptions.Message(message);
            return reason.Length > 0 ? reason : result.ToString();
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
                    LiberaNative.libera_gpu_payload_node_pack_notice(Handle, program, index, text, null, 0, out var size);
                    var line = new byte[size];
                    fixed (byte* destination = line)
                        if (size != 0)
                            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_node_pack_notice(Handle, program, index, text,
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
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_program(Handle, program, ref info), "libera_gpu_payload_program");
            return info;
        }

        internal NativeGpuResourceInfo Resource(uint program, uint resource)
        {
            var info = new NativeGpuResourceInfo { structSize = (uint)sizeof(NativeGpuResourceInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_resource(Handle, program, resource, ref info),
                "libera_gpu_payload_resource");
            return info;
        }

        /// <summary>#146/#185 the quality / LOD entry of a renderer (kind 0) or topology draw (kind 1); -1 = none.</summary>
        internal int LevelsEntry(uint program, uint kind, uint index)
        {
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_draw_levels_entry(Handle, program, kind, index, out var entry),
                "libera_gpu_payload_draw_levels_entry");
            return entry;
        }

        internal NativeGpuRendererInfo Renderer(uint program, uint renderer)
        {
            var info = new NativeGpuRendererInfo { structSize = (uint)sizeof(NativeGpuRendererInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_renderer(Handle, program, renderer, ref info),
                "libera_gpu_payload_renderer");
            return info;
        }

        internal NativeDrawInput RendererInput(uint program, uint renderer, uint list, uint index)
        {
            var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_renderer_input(Handle, program, renderer, list, index,
                ref input), "libera_gpu_payload_renderer_input");
            return input;
        }

        internal NativeDrawResource RendererResource(uint program, uint renderer, uint list, uint index)
        {
            var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_renderer_resource(Handle, program, renderer, list, index,
                ref resource), "libera_gpu_payload_renderer_resource");
            return resource;
        }

        internal NativeGpuTopologyInfo Topology(uint program, uint draw)
        {
            var info = new NativeGpuTopologyInfo { structSize = (uint)sizeof(NativeGpuTopologyInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_topology(Handle, program, draw, ref info),
                "libera_gpu_payload_topology");
            return info;
        }

        internal NativeGpuParticleField ParticleField(uint program, uint index)
        {
            var field = new NativeGpuParticleField { structSize = (uint)sizeof(NativeGpuParticleField) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_particle_field(Handle, program, index, ref field),
                "libera_gpu_payload_particle_field");
            return field;
        }

        internal NativeGpuPointSetPublish PointSetPublish(uint program, uint index)
        {
            var publish = new NativeGpuPointSetPublish { structSize = (uint)sizeof(NativeGpuPointSetPublish) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_point_set_publish(Handle, program, index, ref publish),
                "libera_gpu_payload_point_set_publish");
            return publish;
        }

        /// <summary>#399: a Point Set that the water of a Fluid 3D fills.</summary>
        internal NativeGpuPointSetPublish Fluid3DEvents(uint fluid, uint index, out float amount, out float fromSpeed)
        {
            var publish = new NativeGpuPointSetPublish { structSize = (uint)sizeof(NativeGpuPointSetPublish) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_fluid3d_events(Handle, fluid, index, ref publish, out amount, out fromSpeed),
                "libera_gpu_payload_fluid3d_events");
            return publish;
        }

        /// <summary>volume 0: a Fluid 2D, 1: a Fluid 3D.</summary>
        internal NativeGpuFluidInfo Fluid(uint volume, uint fluid)
        {
            var info = new NativeGpuFluidInfo { structSize = (uint)sizeof(NativeGpuFluidInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_fluid(Handle, volume, fluid, ref info), "libera_gpu_payload_fluid");
            return info;
        }

        internal NativeGpuFluid2DSettings Fluid2DSettings(uint fluid)
        {
            var settings = new NativeGpuFluid2DSettings { structSize = (uint)sizeof(NativeGpuFluid2DSettings) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_fluid2d_settings(Handle, fluid, ref settings),
                "libera_gpu_payload_fluid2d_settings");
            return settings;
        }

        internal NativeGpuFluid3DSettings Fluid3DSettings(uint fluid)
        {
            var settings = new NativeGpuFluid3DSettings { structSize = (uint)sizeof(NativeGpuFluid3DSettings) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_fluid3d_settings(Handle, fluid, ref settings),
                "libera_gpu_payload_fluid3d_settings");
            return settings;
        }

        internal NativeGpuGeneratedDrawBinding GeneratedDrawBinding(uint index)
        {
            var binding = new NativeGpuGeneratedDrawBinding { structSize = (uint)sizeof(NativeGpuGeneratedDrawBinding) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_generated_draw_binding(Handle, index, ref binding),
                "libera_gpu_payload_generated_draw_binding");
            return binding;
        }

        internal IntPtr Handle => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(NativeGpuPayload));

        internal string String(uint which, uint owner = 0, uint index = 0, uint part = 0)
        {
            var payload = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                LiberaNative.libera_gpu_payload_string(payload, which, owner, index, part, destination, capacity, out count),
                "libera_gpu_payload_string");
        }

        internal T[] Values<T>(uint which, uint owner = 0, uint index = 0) where T : unmanaged
        {
            var payload = Handle;
            return NativeDescriptions.ReadValues<T>((void* destination, ulong capacity, out ulong count) =>
                LiberaNative.libera_gpu_payload_values(payload, which, owner, index, (IntPtr)destination, capacity, out count),
                "libera_gpu_payload_values");
        }

        // #181: a topology draw's Engine Material entries.
        internal NativeDrawInput TopologyInput(uint program, uint draw, uint list, uint index)
        {
            var input = new NativeDrawInput { structSize = (uint)sizeof(NativeDrawInput) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_topology_input(Handle, program, draw, list, index,
                ref input), "libera_gpu_payload_topology_input");
            return input;
        }

        internal NativeDrawResource TopologyResource(uint program, uint draw, uint list, uint index)
        {
            var resource = new NativeDrawResource { structSize = (uint)sizeof(NativeDrawResource) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_topology_resource(Handle, program, draw, list, index,
                ref resource), "libera_gpu_payload_topology_resource");
            return resource;
        }

        internal string TopologyListString(uint program, uint draw, uint list, uint index, uint part)
        {
            var payload = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                LiberaNative.libera_gpu_payload_topology_list_string(payload, program, draw, list, index, part,
                    destination, capacity, out count), "libera_gpu_payload_topology_list_string");
        }

        internal string RendererListString(uint program, uint renderer, uint list, uint index, uint part)
        {
            var payload = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                LiberaNative.libera_gpu_payload_renderer_list_string(payload, program, renderer, list, index, part,
                    destination, capacity, out count), "libera_gpu_payload_renderer_list_string");
        }

        public void Dispose()
        {
            if (handle == IntPtr.Zero) return;
            LiberaNative.libera_gpu_payload_destroy(handle);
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
            NativeDescriptions.Require(LiberaNative.libera_render_description_info(handle, ref Info),
                "libera_render_description_info");
        }

        /// <summary>Describes a render configuration; includePreview keeps the preview-only debug draws, and what is off at featureLevel
        /// (NativeSpawnableHost.FeatureLevel; 0 = none) is left out.</summary>
        internal static NativeRenderDescription Describe(byte[] render, bool includePreview, uint featureLevel = 0)
        {
            var message = stackalloc byte[1024];
            message[0] = 0;
            IntPtr handle;
            NativeResult result;
            fixed (byte* bytes = render)
                result = LiberaNative.libera_render_describe(bytes, (ulong)render.Length, includePreview ? 1u : 0u, featureLevel,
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
            var message = stackalloc byte[1024];
            message[0] = 0;
            var result = LiberaNative.libera_spawnable_host_render_description(host, scope, includePreview ? 1u : 0u, featureLevel,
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
                LiberaNative.libera_render_description_render_view(description, destination, capacity, out count),
                "libera_render_description_render_view");
        }

        /// <summary>#146/#185 a draw's quality / LOD entry; -1 = every tier and band.</summary>
        internal int LevelsEntry(uint draw)
        {
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_levels_entry(Handle, draw, out var entry),
                "libera_render_description_draw_levels_entry");
            return entry;
        }

        /// <summary>#265: whether this draw may be one with the same draw of other effects. gpuParticles: the scope has a GPU system.</summary>
        internal bool MayShareBatch(uint draw, bool gpuParticles)
        {
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_may_share_batch(Handle, draw, gpuParticles ? 1u : 0u, out var may),
                "libera_render_description_draw_may_share_batch");
            return may != 0;
        }

        /// <summary>#146/#185 the scope's quality / LOD table, or null when no draw is limited.</summary>
        internal LiberaFxLodLevels Levels()
        {
            NativeInstance.Check(LiberaNative.libera_lod_levels_create(Handle, out var levels));
            if (levels == IntPtr.Zero) return null;
            NativeDescriptions.Require(LiberaNative.libera_render_description_lod_default_tier(Handle, out var defaultTier),
                "libera_render_description_lod_default_tier");
            return new LiberaFxLodLevels(levels, (int)defaultTier);
        }

        internal NativeDrawInfo Draw(uint draw)
        {
            var info = new NativeDrawInfo { structSize = (uint)sizeof(NativeDrawInfo) };
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw(Handle, draw, ref info),
                "libera_render_description_draw");
            return info;
        }

        internal string DrawString(uint draw, uint which)
        {
            var description = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                LiberaNative.libera_render_description_draw_string(description, draw, which, destination, capacity, out count),
                "libera_render_description_draw_string");
        }

        internal byte[] RenderGraph(uint draw)
        {
            var description = Handle;
            var bytes = NativeDescriptions.ReadValues<byte>((void* destination, ulong capacity, out ulong count) =>
                LiberaNative.libera_render_description_draw_render_graph(description, draw, (byte*)destination, capacity,
                    out count), "libera_render_description_draw_render_graph");
            return bytes.Length == 0 ? null : bytes;
        }

        internal uint ListCount(uint draw, uint list)
        {
            NativeDescriptions.Require(LiberaNative.libera_render_description_draw_list_count(Handle, draw, list, out var count),
                "libera_render_description_draw_list_count");
            return count;
        }

        internal string ListString(uint draw, uint list, uint index, uint part)
        {
            var description = Handle;
            return NativeDescriptions.ReadString((byte* destination, ulong capacity, out ulong count) =>
                LiberaNative.libera_render_description_draw_list_string(description, draw, list, index, part, destination,
                    capacity, out count), "libera_render_description_draw_list_string");
        }

        internal T[] Values<T>(uint draw, uint list) where T : unmanaged
        {
            var description = Handle;
            return NativeDescriptions.ReadValues<T>((void* destination, ulong capacity, out ulong count) =>
                LiberaNative.libera_render_description_draw_values(description, draw, list, (IntPtr)destination, capacity, out count),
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
            if (handle != IntPtr.Zero) LiberaNative.libera_render_description_destroy(handle);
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

namespace LiberaFx
{
    using LiberaFx.Unity;

    internal unsafe partial struct NativeDrawInfo
    {
        internal byte[] SystemNodeIdBytes() { fixed (byte* id = systemNodeId) return NativeDescriptions.Bytes(id); }
    }
}
