using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #139: procedural resources through the C ABI (liberafx/Renderer.h). Core reads and checks them with the
    // render configuration (libera_render_describe) and evaluates them (libera_procedural_adapter_*); Unity uploads.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaProceduralVertex
    {
        public Vector3 position, normal;
        public Vector4 tangent;
        public Vector2 uv, uv2;
        public Color color;
    }
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaProceduralView
    {
        public IntPtr vertices, indices;
        public uint vertexCount, indexCount;
        public ulong definitionId, vertexRevision, indexRevision;
        public Vector3 boundsMin, boundsMax, pivot;
    }
    // LiberaProceduralModelWritten: what a mesh holds of a model; all zero: nothing yet.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeProceduralModelWritten
    {
        public ulong vertexRevision, indexRevision;
        public uint vertexCount, indexCount;
        public Vector3 pivot;
        public uint reserved;
    }
    // LiberaProceduralModelTarget: where Core writes a model, and how a vertex looks there.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeProceduralModelTarget
    {
        internal const uint WroteVertices = 1, WroteTriangles = 2; // LIBERA_PROCEDURAL_WROTE_*
        public uint structSize, vertexStride;
        public void* vertices;
        public uint* indices;
        public uint position, normal, tangent, color, uv, uv2, frontAlongNormal, reserved;
    }
    // LiberaProceduralPixelProgram: the header of a pixel program. Its rows are four floats each.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaPixelProgram
    {
        public uint magic, version, kind, resolution, blend, doubleSided;
        public float emission, cutoff;
        public uint stepCount, constantRows;
        public int output;
        public uint registerCount;
    }

    // LiberaProceduralResource.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeProceduralResource
    {
        public uint structSize, kind;
        public fixed byte nodeId[16];
        public uint resolution, blend, doubleSided;
        public float emission;
        public uint textureCount, inputCount;
        public byte* textureProducers; // textureCount ids of 16 bytes
        public uint constant;
        public float cutoff;
        public ulong retainedBytes;
        public uint* textureOutputs; // textureCount numbers: 0 a Procedural Texture, or NativeDescriptions.Output* of a fluid (#488)
    }

    internal static unsafe class LiberaProceduralNative
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        // The limit material-textures (LIBERA_PIXEL_MAX_TEXTURES); Tools/Write-LimitsHeader.py writes it.
        internal const int MaxMaterialTextures = 12;
        internal const uint KindModel = 0, KindTexture = 1, KindMaterial = 2, KindVertexAnimation = 3;

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_procedural_count(IntPtr description, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_procedural(IntPtr description, uint index,
            ref NativeProceduralResource resource);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_procedural_identity(IntPtr description, uint index,
            byte* destination, ulong capacity, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_render_description_procedural_asset_name(IntPtr description, uint index,
            byte* destination, ulong capacity, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_procedural_adapter_create(IntPtr description, uint index, out IntPtr adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_procedural_adapter_destroy(IntPtr adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_procedural_adapter_update(IntPtr adapter, ulong host, ref NativeAdapterScope scope,
            double time, out uint dirty);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_procedural_adapter_model(IntPtr adapter, out LiberaProceduralView view);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_procedural_model_write(ref LiberaProceduralView view, ref CoordinateBasis basis,
            ref NativeProceduralModelTarget target, ref NativeProceduralModelWritten written, out uint wrote, float* box);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_procedural_adapter_message(IntPtr adapter, byte* destination, ulong capacity, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libera_procedural_adapter_pixel(IntPtr adapter, out LiberaPixelProgram* program,
            out Vector4* rows, out uint rowCount);

        /// <summary>#341: the value rows a GPU ribbon's points need for this pixel program: 0 none, 1 standard, 2 Custom too.</summary>
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_procedural_pixel_particle_rows(LiberaPixelProgram* program, Vector4* rows, uint rowCount);

        // PixelOperation of LbPixelProgram.h; the LOD Fade is a variant of Particle.
        internal const uint OperationParticle = 1046, ParticleLodFade = 2, OperationDepthFade = 1051, AnyVariant = uint.MaxValue;

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_procedural_pixel_has_operation(LiberaPixelProgram* program, Vector4* rows, uint rowCount,
            uint operation, uint variant);

        /// <summary>The lines of a texture that one dispatch draws, so that a long bake does not hold the GPU too long.</summary>
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_procedural_pixel_bake_lines(LiberaPixelProgram* program, Vector4* rows, uint rowCount);

        internal static void Check(int result, string call)
        {
            if (result != 0) throw new InvalidOperationException("Procedural " + call + " failed: " + (NativeResult)result);
        }

        internal static void ValidateLayout()
        {
            if (sizeof(NativeProceduralResource) != 80 || sizeof(NativeAdapterScope) != 32 ||
                sizeof(LiberaPixelProgram) != 48 || sizeof(LiberaProceduralVertex) != 72 ||
                sizeof(NativeProceduralModelWritten) != 40 || sizeof(NativeProceduralModelTarget) != 56)
                throw new InvalidOperationException("Procedural C ABI layout mismatch.");
        }
    }

    /// <summary>LIBERA_PROCEDURAL_BLEND_*: how a Procedural Material goes onto what is behind it.</summary>
    internal enum LiberaFxProceduralBlend { Alpha, Additive, Opaque, Masked }

    /// <summary>A procedural resource as Core describes it (libera_render_description_procedural).</summary>
    internal sealed class LiberaFxProceduralDefinition
    {
        internal uint index;
        internal string nodeId, kind; // kind: "ProceduralModel", "ProceduralTexture", "ProceduralMaterial" or "VertexAnimation"
        internal int resolution;
        internal LiberaFxProceduralBlend blend;
        internal float cutoff;
        internal bool doubleSided;
        /// <summary>Drawn with the opaque scene, writing depth (#343).</summary>
        internal bool Solid => blend >= LiberaFxProceduralBlend.Opaque;
        /// <summary>Surface.lsl's surface (procedural_adapter::surfaceValue).</summary>
        internal float Surface => blend == LiberaFxProceduralBlend.Masked ? cutoff : blend == LiberaFxProceduralBlend.Opaque ? -1f : -2f;
        internal float emission;
        internal string[] textures = Array.Empty<string>(); // material slots: the Procedural Texture or fluid feeding each, or null
        internal uint[] fluidOutputs = Array.Empty<uint>(); // of each slot: 0, or the output of the fluid that it shows (#488)
        internal string identity;                    // constant resources only (textures included), else null
        internal ulong retainedBytes;
        /// <summary>#351: the LiberaVertexAnimation (LiberaFxProceduralDescription.Open), which the description frees.</summary>
        internal IntPtr animation;
        internal bool IsModel => kind == "ProceduralModel" || kind == "VertexAnimation";
        /// <summary>#357: the asset that shows a constant texture (LiberaFxEffectAsset.Textures), or null: it is baked.</summary>
        internal Texture2D file;
        /// <summary>#357: a short text for the identity, as the assets made from a texture record it; null when it is not constant.</summary>
        internal string Content => identity == null ? null : content ??= Hash(Convert.FromBase64String(identity));
        private string content;

        internal static string Hash(byte[] bytes)
        {
            using var sha = System.Security.Cryptography.SHA256.Create();
            return BitConverter.ToString(sha.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
        }
    }

    /// <summary>
    /// The procedural resources of one prepared scope. Keeps Core's render description alive: each spawned scope
    /// creates its own adapters (libera_procedural_adapter_create) from it.
    /// </summary>
    internal sealed unsafe class LiberaFxProceduralDescription : IDisposable
    {
        private NativeRenderDescription description;
        internal readonly LiberaFxProceduralDefinition[] resources;

        private LiberaFxProceduralDescription(NativeRenderDescription description, LiberaFxProceduralDefinition[] resources)
        {
            this.description = description;
            this.resources = resources;
        }

        ~LiberaFxProceduralDescription() => Free();

        public void Dispose()
        {
            Free();
            GC.SuppressFinalize(this);
        }

        private void Free()
        {
            foreach (var definition in resources)
            {
                if (definition.animation != IntPtr.Zero) LiberaFxVertexAnimation.libera_vertex_animation_release(definition.animation);
                definition.animation = IntPtr.Zero;
            }
            description?.Dispose();
            description = null;
        }

        /// <summary>#351: the Vertex Animations come from the package that the host has read.</summary>
        internal void Open(NativeInstance.NativeSpawnableHostBase host)
        {
            foreach (var definition in resources)
                if (definition.kind == "VertexAnimation" && definition.animation == IntPtr.Zero)
                    definition.animation = LiberaFxVertexAnimation.Open(host, Convert.FromBase64String(definition.identity));
        }

        internal IntPtr Handle => description != null ? description.Handle : throw new ObjectDisposedException(nameof(LiberaFxProceduralDescription));

        /// <summary>The name for an asset that is made from this resource: the name of its node, as a file can have it.</summary>
        internal string AssetName(LiberaFxProceduralDefinition definition)
        {
            var index = (uint)Array.IndexOf(resources, definition);
            var query = LiberaProceduralNative.libera_render_description_procedural_asset_name(Handle, index, null, 0, out var bytes);
            if (query != NativeDescriptions.InsufficientWork) LiberaProceduralNative.Check(query, "asset name");
            var name = new byte[bytes];
            fixed (byte* destination = name)
                LiberaProceduralNative.Check(LiberaProceduralNative.libera_render_description_procedural_asset_name(
                    Handle, index, destination, bytes, out bytes), "asset name");
            return System.Text.Encoding.UTF8.GetString(name);
        }

        /// <summary>The render configuration's procedural resources; null when it has none.</summary>
        internal static LiberaFxProceduralDescription Read(byte[] renderBytes)
        {
            if (renderBytes == null || renderBytes.Length == 0) return null;
            return Read(NativeRenderDescription.Describe(renderBytes, false));
        }

        /// <summary>The same of a description, which it takes over.</summary>
        internal static LiberaFxProceduralDescription Read(NativeRenderDescription description)
        {
            try
            {
                LiberaProceduralNative.ValidateLayout();
                LiberaProceduralNative.Check(LiberaProceduralNative.libera_render_description_procedural_count(description.Handle,
                    out var count), "description");
                if (count == 0)
                {
                    description.Dispose();
                    return null;
                }
                var resources = new LiberaFxProceduralDefinition[count];
                for (var index = 0u; index < count; ++index)
                {
                    var info = new NativeProceduralResource { structSize = (uint)sizeof(NativeProceduralResource) };
                    LiberaProceduralNative.Check(LiberaProceduralNative.libera_render_description_procedural(description.Handle,
                        index, ref info), "description");
                    if (info.structSize < sizeof(NativeProceduralResource))
                        throw new InvalidOperationException("The native library liberafx_native is older than this LIBERA FX package. Install both from the same release, and start Unity again.");
                    var definition = new LiberaFxProceduralDefinition
                    {
                        index = index, nodeId = NativeDescriptions.Guid(info.nodeId),
                        kind = info.kind == LiberaProceduralNative.KindModel ? "ProceduralModel"
                            : info.kind == LiberaProceduralNative.KindTexture ? "ProceduralTexture"
                            : info.kind == LiberaProceduralNative.KindVertexAnimation ? "VertexAnimation" : "ProceduralMaterial",
                        resolution = (int)info.resolution, blend = (LiberaFxProceduralBlend)info.blend, cutoff = info.cutoff, doubleSided = info.doubleSided != 0,
                        emission = info.emission, retainedBytes = info.retainedBytes
                    };
                    if (info.textureCount > 0)
                    {
                        definition.textures = new string[info.textureCount];
                        definition.fluidOutputs = new uint[info.textureCount];
                    }
                    for (var slot = 0; slot < definition.textures.Length; ++slot)
                    {
                        if (((ulong*)info.textureProducers)[slot * 2] == 0 && ((ulong*)info.textureProducers)[slot * 2 + 1] == 0) continue;
                        definition.textures[slot] = NativeDescriptions.Guid(info.textureProducers + slot * 16);
                        definition.fluidOutputs[slot] = info.textureOutputs[slot];
                    }
                    if (info.constant != 0)
                    {
                        // The size query answers LIBERA_INSUFFICIENT_WORK with the byte count (the usual copy rule).
                        var query = LiberaProceduralNative.libera_render_description_procedural_identity(
                            description.Handle, index, null, 0, out var bytes);
                        if (query != NativeDescriptions.InsufficientWork) LiberaProceduralNative.Check(query, "identity");
                        var identity = new byte[bytes];
                        fixed (byte* destination = identity)
                            LiberaProceduralNative.Check(LiberaProceduralNative.libera_render_description_procedural_identity(
                                description.Handle, index, destination, bytes, out bytes), "identity");
                        definition.identity = Convert.ToBase64String(identity);
                    }
                    resources[index] = definition;
                }
                return new LiberaFxProceduralDescription(description, resources);
            }
            catch
            {
                description.Dispose();
                throw;
            }
        }
    }
}
