using System;
using System.Collections.Generic;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    // A GPU program's resource slot as Core read it (libera_gpu_payload_resource): kind, register, the engine texture
    // identity (empty when a fluid output feeds it) and, for a Field2D slot, whether it reads a Fluid 3D volume.
    public sealed class LiberaGpuResourceMetadata
    {
        public string id, kind;
        public int register;
        public string path;
    }

    // What the GPU runtime needs of a program besides its packets, read and checked by Core (liberafx/engine/Gpu/LbGpuPayload.h).
    // The shaders are the shared interpreter (Resources/LiberaGpuParticle.compute, shader SDK module GpuParticle).
    public sealed class LiberaGpuMetadata
    {
        public int capacity;
        public uint particleLayout; // which rows a particle has (LiberaGpuLayout)
        internal uint remembers; // NativeGpuWorkStepValues.remembers
        public string programId, contentHash;
        public bool hasSpawnRate, dynamicSpawnRate;
        public float spawnRate;
        public LiberaGpuResourceMetadata[] resources = Array.Empty<LiberaGpuResourceMetadata>();
        // #108, #469: the Constraints after Update, in the order they run (LiberaGpuConstraints.cs).
        public LiberaGpuConstraintMetadata[] constraints = Array.Empty<LiberaGpuConstraintMetadata>();
        // #274 / #278: why this program cannot run with others (Core LIBERA_GPU_BATCH_FALLBACK_*; 0 = it can, so its
        // systems live in the shared GPU pools, LiberaGpuPool.cs). Programs not read from a payload never join.
        internal uint batchFallback = 2;

        public const int MaxParticles = 1000000;
        public bool AuthoredSpawnRate => hasSpawnRate;
    }

    /// <summary>
    /// One GPU Particle for the shared interpreter: metadata, the Spawn and Update LGPK register packets and the
    /// renderer's compiled Render Graph, all read and validated by Core (libera_gpu_payload_*).
    /// </summary>
    public sealed class LiberaGpuProgram
    {
        internal const int BlockBytes = 64;
        internal const uint Missing = 0xffffffffu;
        public LiberaGpuMetadata Metadata { get; }
        // Packets as uint4 words (16 bytes each), Spawn then Update.
        internal readonly uint[][] kernelWords = new uint[2][];
        internal readonly int[] registerCounts = new int[2];
        internal readonly uint[] renderWords;
        internal readonly int renderRegisters, renderStride;
        internal readonly LiberaFxMaterialParameters materialParameters; // #300 (null: none)
        // #327: the project's node packs whose shader functions the packets call, and the table of the interpreter their numbers belong to (null: none).
        internal readonly LiberaFxNodePackUse[] nodePacks;
        internal readonly string interpreter;
        // Float offsets of position, right, up, size and color in a Render Graph output row.
        internal readonly int[] renderSlots = new int[5];
        // A GPU Model Renderer: float offsets of position, xAxis, yAxis, zAxis, scale and color instead. Its model and
        // materials come from the renderer binding; it has no texture.
        internal readonly int[] modelSlots = new int[6];
        // A GPU Metaball Renderer: float offsets of position, radius, weight, color.
        internal readonly int[] metaballSlots = new int[4];
        // #175 a GPU Decal Renderer: float offsets of position, xAxis, yAxis, zAxis, size and color; its rows are read
        // back and placed as URP decals (LiberaGpuParticleRuntime.Decal.cs).
        internal readonly int[] decalSlots = new int[6];
        internal readonly int[] lightSlots = new int[4]; // position, color, brightness, radius
        public bool IsModel { get; }
        public bool IsMetaball { get; }
        public bool IsDecal { get; }
        /// <summary>#150 a GPU Light Renderer: its rows are lights (LiberaGpuParticleRuntime.Light.cs).</summary>
        public bool IsLight { get; }
        /// <summary>Not drawn per camera with the particles: what it shows are decals or lights of the scene.</summary>
        internal bool LandsOnScene => IsDecal || IsLight;
        internal bool EngineLights { get; }
        internal uint LightMaximum { get; }
        internal uint LightViewDependent { get; }
        public double DecalMaxAngle { get; } = 180;
        /// <summary>#285: what a decal's Render Graph reads of the camera (LIBERA_VIEW_DEPENDENT_* bits).</summary>
        internal uint DecalViewDependent { get; }
        // #168 Sprite / Model: the per-particle draw order (0 none, 1 view depth, 2 distance, 3 oldest, 4 youngest first).
        public uint SortMode { get; }
        // #226 the method (0 exact, 1 cells, 2 buckets), its resolution and the renderer's Fixed box (effect space) the
        // approximate methods cut; SortBox false = no Fixed box, sorted exactly.
        public uint SortMethod { get; }
        public uint SortResolution { get; }
        public bool SortBox { get; }
        internal readonly double[] sortBoxCenter = new double[3], sortBoxExtent = new double[3];
        public bool HasRenderGraph => renderWords != null;
        // Texture2D resources: never sampled by the simulation and never bound (a sprite's or model's textures come
        // through its material).
        internal string[] UnboundTextures()
        {
            var ids = new List<string>();
            foreach (var resource in Metadata.resources)
                if (resource.kind == "Texture2D") ids.Add(resource.id);
            return ids.ToArray();
        }

        static readonly string[] ResourceKinds = { "Texture2D", "SceneDepth" };

        unsafe LiberaGpuProgram(NativeGpuPayload payload, uint index, uint rendererIndex, string effect)
        {
            var info = new NativeGpuProgramInfo { structSize = (uint)sizeof(NativeGpuProgramInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_program(payload.Handle, index, ref info),
                "libera_gpu_payload_program");
            var metadata = new LiberaGpuMetadata
            {
                capacity = (int)info.capacity,
                particleLayout = info.particleLayout,
                programId = payload.String(LiberaNative.LIBERA_GPU_STRING_PROGRAM_ID, index),
                contentHash = payload.String(LiberaNative.LIBERA_GPU_STRING_CONTENT_HASH, index),
                hasSpawnRate = (info.flags & LiberaNative.LIBERA_GPU_PROGRAM_HAS_SPAWN_RATE) != 0,
                dynamicSpawnRate = (info.flags & LiberaNative.LIBERA_GPU_PROGRAM_DYNAMIC_SPAWN_RATE) != 0,
                spawnRate = (float)info.spawnRate,
                batchFallback = info.batchFallback,
                resources = new LiberaGpuResourceMetadata[info.resourceCount]
            };
            for (var slot = 0u; slot < info.resourceCount; ++slot)
            {
                var resource = new NativeGpuResourceInfo { structSize = (uint)sizeof(NativeGpuResourceInfo) };
                NativeDescriptions.Require(LiberaNative.libera_gpu_payload_resource(payload.Handle, index, slot, ref resource),
                    "libera_gpu_payload_resource");
                metadata.resources[slot] = new LiberaGpuResourceMetadata
                {
                    id = payload.String(LiberaNative.LIBERA_GPU_STRING_RESOURCE_ID, index, slot),
                    kind = ResourceKinds[resource.kind],
                    register = (int)resource.slot,
                    path = payload.String(LiberaNative.LIBERA_GPU_STRING_RESOURCE_PATH, index, slot)
                };
            }
            metadata.constraints = new LiberaGpuConstraintMetadata[info.constraintCount];
            for (uint constraint = 0; constraint < info.constraintCount; ++constraint)
            {
                var c = new NativeGpuConstraints { structSize = (uint)sizeof(NativeGpuConstraints) };
                NativeDescriptions.Require(LiberaNative.libera_gpu_payload_constraints(payload.Handle, index, constraint, ref c),
                    "libera_gpu_payload_constraints");
                var shapes = new Vector4[c.shapeCount * 2];
                for (var lane = 0; lane < shapes.Length * 4; ++lane) shapes[lane / 4][lane % 4] = c.shapes[lane];
                metadata.constraints[constraint] = new LiberaGpuConstraintMetadata
                {
                    iterations = (int)c.iterations, substeps = (int)c.substeps, compliance = c.compliance,
                    bendCompliance = c.bendCompliance, damping = c.damping, breakStretch = c.breakStretch,
                    collideRadius = c.collideRadius, collideFriction = c.collideFriction, shapes = shapes,
                    idOffset = (int)c.idOffset, prevOffset = (int)c.prevOffset, linkOffset = (int)c.linkOffset,
                    restOffset = (int)c.restOffset, invMassOffset = (int)c.invMassOffset,
                    restScaleOffset = c.restScaleOffset, tensionOffset = c.tensionOffset,
                    scratchFloat4PerParticle = (int)c.scratchFloat4PerParticle
                };
            }
            Metadata = metadata;
            nodePacks = payload.NodePacks(index, info.nodePackCount, effect);
            interpreter = nodePacks.Length == 0 ? null : LiberaFxProjectShaders.Current;
            for (var stage = 0u; stage < 2u; ++stage)
            {
                var kernel = new NativeGpuKernelInfo { structSize = (uint)sizeof(NativeGpuKernelInfo) };
                NativeDescriptions.Require(LiberaNative.libera_gpu_payload_kernel(payload.Handle, index, stage, ref kernel),
                    "libera_gpu_payload_kernel");
                registerCounts[stage] = (int)kernel.registers;
                kernelWords[stage] = Words(payload.Values<byte>(LiberaNative.LIBERA_GPU_VALUES_KERNEL_PACKET, index, stage));
                metadata.remembers |= (kernelWords[stage][14] >> 1 & 1u) << (int)stage;
            }
            if (rendererIndex >= info.rendererCount) return;
            var renderer = new NativeGpuRendererInfo { structSize = (uint)sizeof(NativeGpuRendererInfo) };
            NativeDescriptions.Require(LiberaNative.libera_gpu_payload_renderer(payload.Handle, index, rendererIndex, ref renderer),
                "libera_gpu_payload_renderer");
            if (renderer.kind > LiberaNative.LIBERA_GPU_RENDERER_LIGHT) // #302: never drawn as another kind
                throw new NotSupportedException("Unknown GPU renderer kind " + renderer.kind + ".");
            IsModel = renderer.kind == LiberaNative.LIBERA_GPU_RENDERER_MODEL;
            IsMetaball = renderer.kind == LiberaNative.LIBERA_GPU_RENDERER_METABALL;
            IsDecal = renderer.kind == LiberaNative.LIBERA_GPU_RENDERER_DECAL;
            IsLight = renderer.kind == LiberaNative.LIBERA_GPU_RENDERER_LIGHT;
            if (IsLight)
            {
                EngineLights = renderer.lightType != 0;
                LightMaximum = renderer.lightMaximum;
                LightViewDependent = renderer.viewDependent;
            }
            if (IsDecal)
            {
                DecalMaxAngle = renderer.decalMaxAngle;
                DecalViewDependent = renderer.viewDependent;
            }
            SortMode = IsMetaball || LandsOnScene || renderer.sortMode > 4 ? 0u : renderer.sortMode;
            SortMethod = SortMode == 0 ? 0u : renderer.sortMethod;
            SortResolution = renderer.sortResolution;
            SortBox = renderer.boundsMode == 1;
            for (var lane = 0; lane < 3; ++lane)
            {
                sortBoxCenter[lane] = renderer.boundsCenter[lane];
                sortBoxExtent[lane] = renderer.boundsExtent[lane];
            }
            var slots = IsMetaball ? metaballSlots : IsDecal ? decalSlots : IsLight ? lightSlots : IsModel ? modelSlots : renderSlots;
            for (var slot = 0; slot < slots.Length; ++slot) slots[slot] = renderer.renderSlots[slot];
            renderStride = (int)renderer.renderStride;
            renderRegisters = (int)renderer.renderRegisters;
            if (!IsMetaball && !LandsOnScene) materialParameters = LiberaFxMaterialParameters.Read(payload, index, rendererIndex);
            renderWords = Words(payload.Values<byte>(LiberaNative.LIBERA_GPU_VALUES_RENDERER_RENDER_GRAPH, index, rendererIndex));
        }

        /// <summary>Program index of a payload Core read, drawn by its renderer rendererIndex.</summary>
        internal static LiberaGpuProgram FromCore(NativeGpuPayload payload, uint index, uint rendererIndex, string effect = "") =>
            new LiberaGpuProgram(payload, index, rendererIndex, effect);

        /// <summary>
        /// One program on its own: the bytes of a .lfxgpu file (an LFGE block with one program),
        /// read and checked by Core (libera_gpu_payload_read_program) with the program rules of a package scope.
        /// </summary>
        public static LiberaGpuProgram Parse(byte[] bundle)
        {
            if (bundle == null || bundle.Length == 0) throw new ArgumentException("GPU bundle is empty.");
            try
            {
                using var payload = NativeGpuPayload.ReadProgram(bundle);
                if (payload.Info.programCount != 1) throw new ArgumentException("A GPU bundle holds one program.");
                var program = FromCore(payload, 0, 0);
                if (!program.HasRenderGraph) throw new ArgumentException("A GPU bundle needs one renderer binding.");
                return program;
            }
            catch (InvalidOperationException error)
            {
                throw new ArgumentException(error.Message, error);
            }
        }

        internal static uint[] Words(byte[] bytes)
        {
            var words = new uint[bytes.Length / 4];
            Buffer.BlockCopy(bytes, 0, words, 0, words.Length * 4);
            return words;
        }
    }
}
