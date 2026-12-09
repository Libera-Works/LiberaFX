using System;
using System.Collections.Generic;
using System.Security.Cryptography;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    [Serializable] public sealed class LiberaGpuKernelMetadata
    {
        public string id, stage;
        public int threadsX, dispatchGroupsX;
        public string[] flowMapResourceIds;
    }
    [Serializable] public sealed class LiberaGpuFlowMetadata
    {
        public string id, kind, kernelId, resourceId;
    }
    [Serializable] public sealed class LiberaGpuFlowMapMetadata
    {
        public string axisU, axisV;
        public string encoding;
        public string coordinates;
        public float worldMinimumU, worldMaximumU, worldMinimumV, worldMaximumV;
    }
    [Serializable] public sealed class LiberaGpuFieldProviderMetadata
    {
        public string producerNodeId, outputId;
    }
    // A Field2D slot's contract (#82, Sample Field / Field Inside), as Unreal's ReadFieldSlot.
    [Serializable] public sealed class LiberaGpuFieldMetadata
    {
        public string semantic, valueType, unit, backend, sampling, outOfBounds, time;
        public LiberaGpuFieldProviderMetadata provider;

        static readonly string[] Semantics = { "Custom", "Velocity", "Density", "Temperature", "Distance", "Direction", "Tangent", "Influence" };
        static readonly string[] Types = { "Scalar", "Vector2", "Vector3", "Vector4" };
        static readonly string[] Units = { "None", "Normalized", "Metres", "MetresPerSecond", "Kelvin" };

        // The packet encoding (channel | outOfBounds << 4 | nearest << 8 | Fluid 3D volume << 9) and the sampled components.
        internal void Read(out uint encoding, out uint components, out bool volume)
        {
            if (string.IsNullOrEmpty(semantic) || string.IsNullOrEmpty(valueType) || string.IsNullOrEmpty(unit) ||
                string.IsNullOrEmpty(backend) || provider == null || string.IsNullOrEmpty(provider.outputId))
                throw new ArgumentException("Field2D resources require a field contract with a provider.");
            // Fluid 3D outputs (VolumeVelocity / VolumeDensity / VolumeTemperature) read the Published grid.
            volume = provider.outputId.StartsWith("Volume", StringComparison.Ordinal);
            var plane = volume ? provider.outputId.Substring(6) : provider.outputId;
            var semanticIndex = Array.IndexOf(Semantics, semantic);
            var typeIndex = Array.IndexOf(Types, valueType);
            var unitIndex = Array.IndexOf(Units, unit);
            var samplingIndex = string.IsNullOrEmpty(sampling) ? 0 : Array.IndexOf(new[] { "Linear", "Nearest" }, sampling);
            var policyIndex = string.IsNullOrEmpty(outOfBounds) ? 0 : Array.IndexOf(new[] { "Clamp", "Zero", "Default" }, outOfBounds);
            var channel = plane == "Velocity" ? 0 : plane == "Density" ? 2 : plane == "Temperature" ? 3 : -1;
            if (semanticIndex < 0 || typeIndex < 0 || unitIndex < 0 || samplingIndex < 0 || policyIndex < 0 || channel < 0)
                throw new ArgumentException("Unknown field semantic, type, unit, policy or provider output.");
            if (backend != "Gpu" || !string.IsNullOrEmpty(time) && time != "CurrentFrame")
                throw new ArgumentException("GPU particles read current-frame GPU fields only; previous-frame and CPU fields are not supported here.");
            components = (uint)typeIndex + 1;
            // Field Core descriptor rules (LbField validDescriptor): meaning, width and unit agree.
            var valid = semanticIndex switch
            {
                1 => (components == 2 || components == 3) && unitIndex == 3,
                2 => components == 1 && (unitIndex == 1 || unitIndex == 2 || unitIndex == 0),
                3 => components == 1 && (unitIndex == 4 || unitIndex == 1),
                4 => components == 1 && unitIndex == 2,
                5 or 6 => components == 3 && unitIndex == 0,
                7 => components == 1 && unitIndex == 1,
                _ => true
            };
            if (!valid || (channel == 0 ? (volume ? components != 3 : components != 2 && components != 3) : components != 1))
                throw new ArgumentException("Field contract and provider output disagree.");
            encoding = (uint)channel | (uint)policyIndex << 4 | (uint)samplingIndex << 8 | (volume ? 1u << 9 : 0u);
        }
    }
    [Serializable] public sealed class LiberaGpuResourceMetadata
    {
        public string id, kind;
        public int register;
        public LiberaGpuFlowMapMetadata flowMap;
        public LiberaGpuFieldMetadata field;
        [NonSerialized] internal uint fieldEncoding, fieldComponents;
        [NonSerialized] internal bool fieldVolume;
    }

    // Core GpuExportMetadata: what every engine needs besides the register packets. The shaders are
    // the shared interpreter (Resources/LiberaGpuParticle.compute, shader SDK module GpuParticle).
    [Serializable] public sealed class LiberaGpuMetadata
    {
        public int version, capacity, particleStride, customFloatStride;
        public string purpose, programId, contentHash;
        public bool runtimeExecuted;
        public bool emitterMatrix;
        public bool emitterDeltaMatrix;
        public bool hasSpawnRate;
        public bool dynamicSpawnRate;
        public float spawnRate;
        public LiberaGpuKernelMetadata[] kernels;
        public LiberaGpuFlowMetadata[] flow;
        public LiberaGpuResourceMetadata[] resources;
        // #108: the GPU constraint solver after Update (LiberaGpuConstraints.cs); null after Validate when absent.
        public LiberaGpuConstraintMetadata constraints;

        public const int MaxParticles = 1000000;
        public bool AuthoredSpawnRate => version == 3 || version >= 4 && hasSpawnRate;

        public static LiberaGpuMetadata Parse(string json)
        {
            if (string.IsNullOrEmpty(json)) throw new ArgumentException("GPU metadata is empty.");
            LiberaGpuMetadata m;
            try { m = JsonUtility.FromJson<LiberaGpuMetadata>(json); }
            catch (Exception e) { throw new ArgumentException("Invalid GPU metadata JSON.", e); }
            m?.Validate();
            return m ?? throw new ArgumentException("Invalid GPU metadata JSON.");
        }

        // One Spawn, one Update and one RenderSprite, like every engine's shared-interpreter backend.
        public void Validate()
        {
            if (version < 1 || version > 7 || purpose != "SourceExport" || runtimeExecuted || particleStride != 80 ||
                version <= 5 && (version == 5) != dynamicSpawnRate ||
                AuthoredSpawnRate && (float.IsNaN(spawnRate) || float.IsInfinity(spawnRate) || spawnRate < 0 || spawnRate > 1000000) ||
                customFloatStride < 0 || customFloatStride > 0 && version < 4)
                throw new ArgumentException("Unsupported GPU SourceExport metadata.");
            if (capacity <= 0 || capacity > MaxParticles)
                throw new ArgumentException("GPU capacity is invalid.");
            if ((ulong)capacity * (80UL + (uint)customFloatStride * 4UL) > 256UL * 1024 * 1024)
                throw new ArgumentException("GPU particle and custom attribute buffers exceed the memory budget.");
            // JsonUtility materializes an omitted section (all zero): absent means no solver.
            if (constraints != null && constraints.IsEmpty) constraints = null;
            constraints?.Validate(customFloatStride);
            if (string.IsNullOrEmpty(programId) || string.IsNullOrEmpty(contentHash) ||
                kernels == null || flow == null || resources == null)
                throw new ArgumentException("GPU metadata is missing required fields.");
            if (emitterDeltaMatrix)
                throw new NotSupportedException("Emitter delta matrices are not part of the shared GPU interpreter.");
            if (kernels.Length != 2 || flow.Length != 3)
                throw new NotSupportedException("The Unity GPU backend requires one Spawn, Update and RenderSprite flow.");
            for (var i = 0; i < 2; ++i)
            {
                var k = kernels[i];
                if (k == null || string.IsNullOrEmpty(k.id) || k.stage != (i == 0 ? "Spawn" : "Update") || k.threadsX != 64 ||
                    k.dispatchGroupsX != (capacity + 63) / 64)
                    throw new ArgumentException("GPU kernels must be Spawn then Update, 64 threads wide.");
                if (flow[i] == null || flow[i].kind != k.stage || flow[i].kernelId != k.id || !string.IsNullOrEmpty(flow[i].resourceId))
                    throw new NotSupportedException("Unsupported GPU Spawn → Update → RenderSprite flow.");
            }
            if (kernels[0].id == kernels[1].id || flow[2] == null || flow[2].kind != "RenderSprite" ||
                !string.IsNullOrEmpty(flow[2].kernelId))
                throw new NotSupportedException("Unsupported GPU Spawn → Update → RenderSprite flow.");
            // A render step has no texture: sprite and model textures come through their materials only
            // (sprite-materials.md); the program may still declare an unsampled Texture2D that nothing binds.
            if (!string.IsNullOrEmpty(flow[2].resourceId))
                throw new NotSupportedException("A GPU render step must not reference a texture (renderer bindings version 6).");
            var ids = new HashSet<string>(StringComparer.Ordinal);
            foreach (var step in flow)
                if (string.IsNullOrEmpty(step.id) || !ids.Add(step.id))
                    throw new ArgumentException("GPU flow IDs must be unique.");
            if (resources.Length > 64) throw new ArgumentException("GPU resource count is invalid.");
            var resourceIds = new HashSet<string>(StringComparer.Ordinal);
            for (var i = 0; i < resources.Length; ++i)
            {
                var r = resources[i];
                if (r == null || string.IsNullOrEmpty(r.id) || r.register != i || !resourceIds.Add(r.id) ||
                    r.kind != "FlowMap2D" && r.kind != "Field2D" && r.kind != "SceneDepth" && r.kind != "Texture2D")
                    throw new ArgumentException("GPU resources must be Texture2D, FlowMap2D, Field2D and SceneDepth slots.");
                if (r.kind == "Field2D")
                {
                    if (r.field == null) throw new ArgumentException("Field2D resources require a field contract with a provider.");
                    r.field.Read(out r.fieldEncoding, out r.fieldComponents, out r.fieldVolume);
                }
                else r.field = null;
                if (r.kind == "FlowMap2D")
                {
                    if (r.flowMap == null || !string.IsNullOrEmpty(r.flowMap.coordinates) && r.flowMap.coordinates != "WorldBounds" ||
                        !string.IsNullOrEmpty(r.flowMap.encoding) && r.flowMap.encoding != "SignedNormalized")
                        throw new ArgumentException("FlowMap2D sampling metadata is invalid.");
                }
                else r.flowMap = null; // JsonUtility materializes omitted nested objects.
            }
            foreach (var kernel in kernels)
                foreach (var id in kernel.flowMapResourceIds ?? Array.Empty<string>())
                    if (string.IsNullOrEmpty(id) || !resourceIds.Contains(id) ||
                        Array.Exists(resources, r => r.id == id && r.kind == "Texture2D"))
                        throw new ArgumentException("GPU kernel references a missing FlowMap2D resource.");
        }
    }

    [Serializable] public sealed class LiberaGpuKernelPacket
    {
        public string id, stage, base64;
    }
    [Serializable] public sealed class LiberaGpuRenderOutput
    {
        public string id, space;
        public int offset, width;
    }
    [Serializable] public sealed class LiberaGpuRenderGraph
    {
        public string base64;
        public int stride;
        public LiberaGpuRenderOutput[] outputs;
    }
    [Serializable] internal sealed class LiberaGpuDeliveryRenderer
    {
        public string flowId, renderer, material;
        public bool frameBlend;
        public double sizeScale;
        public LiberaGpuRenderGraph renderGraph;
    }
    [Serializable] internal sealed class LiberaGpuDeliveryDocument
    {
        public string canonicalJson;
        public LiberaGpuMetadata metadata;
        public LiberaGpuKernelPacket[] registerKernels;
        public int rendererBindingsVersion;
        public LiberaGpuDeliveryRenderer[] rendererBindings;
    }
    [Serializable] internal sealed class LiberaGpuPacketsDocument
    {
        public LiberaGpuKernelPacket[] kernels;
    }

    /// <summary>
    /// One validated GPU Particle for the shared interpreter: metadata, the Spawn and Update LGPK
    /// register packets, and the sprite's compiled Render Graph (renderer bindings v6).
    /// </summary>
    public sealed class LiberaGpuProgram
    {
        internal const int BlockBytes = 64, MaxRegisters = 128;
        internal const uint Missing = 0xffffffffu;
        public LiberaGpuMetadata Metadata { get; }
        // Packets as uint4 words (16 bytes each), Spawn then Update.
        internal readonly uint[][] kernelWords = new uint[2][];
        internal readonly int[] registerCounts = new int[2];
        internal readonly bool[] sampledResources;
        internal readonly uint[] renderWords;
        internal readonly int renderRegisters, renderStride;
        // Float offsets of position, right, up, size and color in a Render Graph output row.
        internal readonly int[] renderSlots = new int[5];
        // A GPU Model Renderer ("builtin:model"): float offsets of position, xAxis, yAxis, zAxis, scale
        // and color instead. Its model and materials come from the renderer binding; it has no texture.
        internal readonly int[] modelSlots = new int[6];
        // A GPU Metaball Renderer ("builtin:metaball"): float offsets of position, radius, weight, color.
        internal readonly int[] metaballSlots = new int[4];
        public bool IsModel { get; }
        public bool IsMetaball { get; }
        public bool HasRenderGraph => renderWords != null;
        // Texture2D resources: never sampled by the simulation and never bound (a sprite's or model's
        // textures come through its material).
        internal string[] UnboundTextures()
        {
            var ids = new List<string>();
            foreach (var resource in Metadata.resources)
                if (resource.kind == "Texture2D") ids.Add(resource.id);
            return ids.ToArray();
        }

        LiberaGpuProgram(LiberaGpuMetadata metadata, LiberaGpuKernelPacket[] kernels, LiberaGpuRenderGraph graph, bool model = false, bool metaball = false)
        {
            Metadata = metadata;
            IsModel = model;
            IsMetaball = metaball;
            sampledResources = new bool[metadata.resources.Length];
            if (kernels == null || kernels.Length != 2) throw new ArgumentException("A GPU program needs its Spawn and Update packets.");
            foreach (var kernel in kernels)
            {
                var stage = kernel?.stage == "Spawn" ? 0 : kernel?.stage == "Update" ? 1 : -1;
                if (stage < 0 || kernelWords[stage] != null || kernel.id != metadata.kernels[stage].id)
                    throw new ArgumentException("GPU packets disagree with their kernel metadata.");
                var bytes = Decode(kernel.base64, 4 * (((MaxRegisters + metadata.customFloatStride + 13L) * BlockBytes + 2) / 3));
                registerCounts[stage] = ValidatePacket(bytes, kernel.id, stage, metadata, sampledResources);
                kernelWords[stage] = Words(bytes);
            }
            var expected = new HashSet<string>(StringComparer.Ordinal);
            foreach (var k in metadata.kernels)
                foreach (var id in k.flowMapResourceIds ?? Array.Empty<string>()) expected.Add(id);
            for (var i = 0; i < sampledResources.Length; ++i)
                if (sampledResources[i] != expected.Contains(metadata.resources[i].id))
                    throw new ArgumentException("FlowMap packets disagree with kernel resource metadata.");
            if (graph == null) return;
            var render = Decode(graph.base64, 4L * 1024 * 1024);
            renderStride = graph.stride;
            renderRegisters = ValidateRenderGraph(render, graph, metaball ? metaballSlots : model ? modelSlots : renderSlots, model, metaball);
            renderWords = Words(render);
        }

        /// <summary>A packaged delivery: {canonicalJson, metadata, registerKernels, rendererBindingsVersion 6, rendererBindings}.</summary>
        public static LiberaGpuProgram Parse(string deliveryJson)
        {
            LiberaGpuDeliveryDocument document;
            try { document = JsonUtility.FromJson<LiberaGpuDeliveryDocument>(deliveryJson); }
            catch (Exception e) { throw new ArgumentException("Invalid GPU delivery JSON.", e); }
            if (document?.metadata == null || document.rendererBindings == null || document.rendererBindings.Length != 1)
                throw new ArgumentException("A GPU delivery needs metadata and one sprite renderer binding.");
            return Create(document.canonicalJson, document.metadata, document.registerKernels,
                document.rendererBindingsVersion, document.rendererBindings[0].flowId, document.rendererBindings[0].renderGraph,
                document.rendererBindings[0].renderer == "builtin:model",
                document.rendererBindings[0].renderer == "builtin:metaball");
        }

        /// <summary>Editor export files (metadata JSON + packets JSON) for simulation-only checks: no Render Graph, no draw.</summary>
        public static LiberaGpuProgram FromExport(string metadataJson, string packetsJson)
        {
            var metadata = LiberaGpuMetadata.Parse(metadataJson);
            LiberaGpuPacketsDocument packets;
            try { packets = JsonUtility.FromJson<LiberaGpuPacketsDocument>(packetsJson); }
            catch (Exception e) { throw new ArgumentException("Invalid GPU packets JSON.", e); }
            return new LiberaGpuProgram(metadata, packets?.kernels, null);
        }

        internal static LiberaGpuProgram Create(string canonicalJson, LiberaGpuMetadata metadata, LiberaGpuKernelPacket[] kernels,
            int rendererBindingsVersion, string rendererFlowId, LiberaGpuRenderGraph graph, bool model = false, bool metaball = false)
        {
            if (metadata == null) throw new ArgumentException("GPU metadata is missing.");
            metadata.Validate();
            if (string.IsNullOrEmpty(canonicalJson) || Sha256(canonicalJson) != metadata.contentHash)
                throw new ArgumentException("GPU canonical IR does not match its content hash.");
            // 6: sprites are quads drawn with a material (sprite-materials.md). Prerelease: older versions are
            // not read (version-policy).
            if (rendererBindingsVersion != 6)
                throw new NotSupportedException("The Unity GPU backend requires renderer bindings version 6 (sprites drawn with a material).");
            if (rendererFlowId != metadata.flow[2].id)
                throw new ArgumentException("The GPU renderer binding does not match the sprite flow.");
            if (graph == null || string.IsNullOrEmpty(graph.base64))
                throw new ArgumentException("A GPU sprite renderer requires its compiled Render Graph.");
            return new LiberaGpuProgram(metadata, kernels, graph, model, metaball);
        }

        internal static string Sha256(string text)
        {
            using var sha = SHA256.Create();
            return BitConverter.ToString(sha.ComputeHash(Encoding.UTF8.GetBytes(text))).Replace("-", "").ToLowerInvariant();
        }

        static byte[] Decode(string base64, long maxEncoded)
        {
            if (string.IsNullOrEmpty(base64) || base64.Length > maxEncoded)
                throw new ArgumentException("GPU packet is missing or exceeds the size limit.");
            byte[] bytes;
            try { bytes = Convert.FromBase64String(base64); }
            catch (FormatException e) { throw new ArgumentException("Invalid Base64 GPU packet.", e); }
            if (Convert.ToBase64String(bytes) != base64) throw new ArgumentException("Non-canonical Base64 GPU packet.");
            return bytes;
        }

        static uint[] Words(byte[] bytes)
        {
            var words = new uint[bytes.Length / 4];
            Buffer.BlockCopy(bytes, 0, words, 0, words.Length * 4);
            return words;
        }

        static uint Word(byte[] bytes, int offset) => BitConverter.ToUInt32(bytes, offset);

        static bool IsFloat(uint type) => type == 0 || type >= 4 && type <= 6;
        static uint Lanes(uint type) => type >= 4 && type <= 6 ? type - 2 : 1;

        // The LGPK layout the shared interpreter executes (see Godot validatePacket): header, SSA
        // registers followed by attribute stores, in-range operands and the supported opcodes.
        static int ValidatePacket(byte[] bytes, string id, int stage, LiberaGpuMetadata metadata, bool[] sampled)
        {
            if (bytes.Length < BlockBytes || bytes[0] != 'L' || bytes[1] != 'G' || bytes[2] != 'P' || bytes[3] != 'K')
                throw new ArgumentException("Kernel " + id + ": missing LGPK header.");
            var version = Word(bytes, 4);
            var count = Word(bytes, 12);
            var registers = Word(bytes, 16);
            var customStride = (uint)metadata.customFloatStride;
            if (version != 1 && version != 2 || Word(bytes, 8) != BlockBytes || Word(bytes, 20) != stage ||
                Word(bytes, 24) != 80 || Word(bytes, 28) != 48 || Word(bytes, 48) > 1 || Word(bytes, 52) != customStride ||
                version == 1 && customStride != 0 || Word(bytes, 56) != 0 || Word(bytes, 60) != 0 ||
                count < registers || (ulong)(count + 1) * BlockBytes != (ulong)bytes.Length)
                throw new ArgumentException("Kernel " + id + ": invalid LGPK layout or stage.");
            if (registers > MaxRegisters)
                throw new NotSupportedException("Kernel " + id + ": the shared interpreter supports at most 128 registers.");
            if ((ulong)metadata.capacity * registers * 16 > 512UL * 1024 * 1024)
                throw new NotSupportedException("Kernel " + id + ": GPU particle register budget exceeded.");
            for (var i = 0u; i < count; ++i)
            {
                var at = (int)(BlockBytes * (i + 1));
                var op = Word(bytes, at);
                var dst = Word(bytes, at + 4);
                var type = Word(bytes, at + 20);
                var aux = Word(bytes, at + 24);
                if (op == 52 || op == 53)
                {
                    // Sample Field / Field Inside (#82): a Float3 position into a Field2D slot whose contract fixes the encoding.
                    if (aux >= sampled.Length || metadata.resources[aux].kind != "Field2D" ||
                        (op == 53 ? type != 3 : !IsFloat(type) || Lanes(type) != metadata.resources[aux].fieldComponents) ||
                        Word(bytes, at + 48) != metadata.resources[aux].fieldEncoding)
                        throw new ArgumentException("Kernel " + id + ": field sampling packet disagrees with its field contract.");
                    for (var lane = 0; lane < 4; ++lane)
                        if ((Word(bytes, at + 32 + lane * 4) & 0x7f800000u) == 0x7f800000u || lane > 0 && Word(bytes, at + 48 + lane * 4) != 0)
                            throw new ArgumentException("Kernel " + id + ": invalid field default value.");
                    sampled[aux] = true;
                }
                else if (op == 54)
                {
                    // World Field (W6-1): a Float3 effect-space position; aux = Field index, Integer0 = output selector.
                    var selector = Word(bytes, at + 48);
                    // 4, 7, 10, 14, 20 are Float3; 23 (#103 carried colour) is Float4.
                    var vector = selector == 4 || selector == 7 || selector == 10 || selector == 14 || selector == 20;
                    if (aux >= 4096 || type != (selector == 23 ? 6u : vector ? 5u : 0u) || !(selector <= 4 || selector == 7 || selector == 10 ||
                        selector == 13 || selector == 14 || selector >= 17 && selector <= 20 || selector == 23))
                        throw new ArgumentException("Kernel " + id + ": invalid World Field instruction.");
                }
                else if (op >= 57 && op <= 59)
                {
                    // Point Sets: aux = set index (Sample, Count), Integer0 = domain or attribute, Float0 = random stream.
                    var selector = Word(bytes, at + 48);
                    var stream = BitConverter.Int32BitsToSingle((int)Word(bytes, at + 32));
                    // #105 curve picks: 2 curve, 3 sweep (Float0 = duration), 4 uniform; reads 6 Binormal, 7 Scale.
                    var valid = op == 57 ? aux < 64 && selector <= 4 && type == 6 &&
                            (selector <= 1 ? stream >= 0 && stream <= 1000 : selector == 3 ? stream > 0 && !float.IsInfinity(stream) : stream == 0)
                        : op == 58 ? aux == 0 && selector <= 7 && type == (selector <= 1 || selector >= 6 ? 5u : selector == 3 || selector == 4 ? 4u : 6u)
                        : aux < 64 && selector <= 1 && type == 0;
                    if (!valid) throw new ArgumentException("Kernel " + id + ": invalid Point Set instruction.");
                }
                else if (op == 55 || op == 56)
                {
                    // Scene Depth (W7c): aux = the SceneDepth slot, Integer0 = output, Float0 = thickness.
                    var selector = Word(bytes, at + 48);
                    var vector = op == 55 ? selector == 4 || selector == 7 : selector <= 1;
                    if (aux >= metadata.resources.Length || metadata.resources[aux].kind != "SceneDepth" ||
                        !(op == 55 ? selector == 1 || selector == 2 || selector == 4 || selector == 7 : selector <= 2) ||
                        type != (vector ? 5u : 0u) || !(BitConverter.Int32BitsToSingle((int)Word(bytes, at + 32)) > 0))
                        throw new ArgumentException("Kernel " + id + ": invalid Scene Depth instruction.");
                }
                else if (op > 43 || type > 6)
                    throw new NotSupportedException("Kernel " + id + ": unsupported opcode " + op + " or type " + type + ".");
                foreach (var offset in new[] { 8, 12, 16, 28 })
                {
                    if (op == 41 && offset == 28) continue; // Flow map axes, not a register.
                    var reference = Word(bytes, at + offset);
                    if (reference != Missing && reference >= Math.Min(i, registers))
                        throw new ArgumentException("Kernel " + id + ": invalid or forward register reference.");
                }
                if (i < registers && (op == 18 || dst != i) || i >= registers && (op != 18 || dst != Missing))
                    throw new ArgumentException("Kernel " + id + ": expected SSA instructions followed by stores.");
                if (op == 41)
                {
                    if (aux >= sampled.Length || metadata.resources[aux].kind != "FlowMap2D" || type != 4 && type != 5)
                        throw new ArgumentException("Kernel " + id + ": FlowMap instruction references an invalid texture slot.");
                    if (Word(bytes, at + 48) != 0) throw new ArgumentException("Kernel " + id + ": flow maps are signed normalized.");
                    sampled[aux] = true;
                }
                if (op == 0 && IsFloat(type))
                    for (var lane = 0u; lane < Lanes(type); ++lane)
                        if ((Word(bytes, at + 32 + (int)lane * 4) & 0x7f800000u) == 0x7f800000u)
                            throw new ArgumentException("Kernel " + id + ": invalid float immediate.");
            }
            return (int)registers;
        }

        static int ValidateRenderGraph(byte[] bytes, LiberaGpuRenderGraph graph, int[] slots, bool model, bool metaball = false)
        {
            var size = (ulong)bytes.Length;
            var count = size >= BlockBytes ? Word(bytes, 12) : 0u;
            var registers = size >= BlockBytes ? Word(bytes, 16) : 0u;
            if (graph.stride < 1 || graph.stride > 64 || graph.outputs == null ||
                size < BlockBytes || bytes[0] != 'L' || bytes[1] != 'G' || bytes[2] != 'P' || bytes[3] != 'K' ||
                Word(bytes, 8) != BlockBytes || Word(bytes, 20) != 2 || count == 0 || count > 8192 ||
                registers == 0 || registers > 8192 || size != BlockBytes + (ulong)count * BlockBytes)
                throw new ArgumentException("Invalid GPU Render Graph packet.");
            var writes = 0;
            for (var n = 0u; n < count; ++n)
            {
                var at = (int)(BlockBytes * (n + 1));
                var op = Word(bytes, at);
                var dst = Word(bytes, at + 4);
                var type = Word(bytes, at + 20);
                var aux = Word(bytes, at + 24);
                var references = true;
                foreach (var offset in new[] { 8, 12, 16, 28 })
                {
                    var reference = Word(bytes, at + offset);
                    references &= reference == Missing || reference < registers;
                }
                var knownOp = op <= 36 || op == 42 || op == 43;
                if (!knownOp || !references || type > 6 || op != 18 && dst >= registers ||
                    op == 1 && aux > 11 || op == 2 && aux != 1 && (aux < 13 || aux > 21) ||
                    op == 18 && aux + Lanes(type) > graph.stride)
                    throw new NotSupportedException("GPU Render Graph packet contains an unsupported instruction.");
                if (op == 18) ++writes;
            }
            var names = metaball ? new[] { "position", "radius", "weight", "color" }
                : model ? new[] { "position", "xAxis", "yAxis", "zAxis", "scale", "color" }
                : new[] { "position", "right", "up", "size", "color" };
            var colorSlot = names.Length - 1;
            var found = new bool[names.Length];
            foreach (var output in graph.outputs)
            {
                if (output == null || output.offset < 0 || output.width < 1 || output.offset + output.width > graph.stride)
                    throw new ArgumentException("Invalid GPU Render Graph output layout.");
                var slot = Array.IndexOf(names, output.id);
                if (slot < 0) continue;
                var expectedWidth = metaball ? (slot == 0 ? 3 : slot == 3 ? 4 : 1)
                    : (slot == colorSlot ? 4 : !model && slot == 3 ? 2 : 3);
                if (found[slot] || output.width != expectedWidth)
                    throw new ArgumentException("GPU Render Graph output does not match the " + (metaball ? "Metaball" : model ? "Model" : "Sprite") + " contract.");
                found[slot] = true;
                slots[slot] = output.offset;
            }
            if (writes == 0 || Array.IndexOf(found, false) >= 0)
                throw new ArgumentException(metaball ? "A GPU metaball Render Graph must declare position, radius, weight and color."
                    : model ? "A GPU model Render Graph must declare position, xAxis, yAxis, zAxis, scale and color."
                    : "A GPU sprite Render Graph must declare position, right, up, size and color.");
            return (int)registers;
        }
    }
}
