using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #139: procedural resources through the C ABI (liberafx/Renderer.h). Core reads and checks them with the
    // render configuration (libera_render_describe) and evaluates them (libera_procedural_adapter_*); Unity uploads.
    internal static unsafe class LiberaProceduralNative
    {
        // The limit material-textures (LIBERA_PIXEL_MAX_TEXTURES); Tools/Write-LimitsHeader.py writes it.
        internal const int MaxMaterialTextures = 12;
        internal const uint KindModel = 0, KindTexture = 1, KindMaterial = 2, KindVertexAnimation = 3, KindEngineTexture = 4;

        // PixelOperation of LbPixelProgram.h; the LOD Fade is a variant of Particle.
        internal const uint OperationParticle = 1046, ParticleLodFade = 2, OperationDepthFade = 1051, AnyVariant = uint.MaxValue;

        internal static void Check(NativeResult result, string call)
        {
            if (result != 0) throw new InvalidOperationException("Procedural " + call + " failed: " + (NativeResult)result);
        }

        /// <summary>Null: this device can make a texture of this side. Otherwise Core's words. Unity knows only the whole graphics memory.</summary>
        internal static string TextureProblem(int resolution)
        {
            var text = stackalloc byte[512];
            Check(LiberaNative.libera_procedural_texture_problem((uint)resolution, (uint)SystemInfo.maxTextureSize,
                (ulong)Math.Max(0, SystemInfo.graphicsMemorySize) << 20, text, 512, out var length), "texture");
            return length == 0 ? null : System.Text.Encoding.UTF8.GetString(text, (int)Math.Min(length, 511));
        }

        /// <summary>A test sets it, to play as on a device that cannot make the picture of a Procedural Texture.</summary>
        internal static bool noPictures;

        /// <summary>This device makes the pictures of Procedural Textures while the game runs.</summary>
        internal static bool MakesPictures => !noPictures && SystemInfo.supportsComputeShaders &&
            SystemInfo.SupportsRenderTextureFormat(RenderTextureFormat.ARGBHalf) && SystemInfo.SupportsRandomWriteOnRenderTextureFormat(RenderTextureFormat.ARGBHalf);

        /// <summary>#645: without them, and without a file, a material reads nothing in the place of the picture, and the effect plays. Core says
        /// it in one line for each card.</summary>
        internal static void LeaveOutPictures(LiberaFxProceduralDescription description, string effectName)
        {
            if (description == null || MakesPictures) return;
            var text = stackalloc byte[1024];
            foreach (var definition in description.resources)
            {
                if (definition.kind != "ProceduralTexture" || definition.file) continue;
                definition.file = Texture2D.blackTexture; // transparent, as for a fluid without a picture
                fixed (byte* effect = System.Text.Encoding.UTF8.GetBytes((effectName ?? "") + "\0"))
                    Check(LiberaNative.libera_render_description_procedural_left_out(description.Handle, definition.index, effect, text, 1024, out var length), "texture");
                if (text[0] != 0) Debug.LogWarning("LIBERA FX: " + Marshal.PtrToStringUTF8((IntPtr)text));
            }
        }
    }

    /// <summary>LIBERA_PROCEDURAL_BLEND_*: how a Procedural Material goes onto what is behind it.</summary>
    internal enum LiberaFxProceduralBlend { Alpha, Additive, Opaque, Masked }

    /// <summary>A procedural resource as Core describes it (libera_render_description_procedural).</summary>
    internal sealed class LiberaFxProceduralDefinition
    {
        internal uint index;
        internal string nodeId, kind; // kind: "ProceduralModel", "ProceduralTexture", "ProceduralMaterial", "VertexAnimation" or "EngineTexture"
        internal int resolution;
        internal LiberaFxProceduralBlend blend;
        internal float cutoff;
        internal bool doubleSided, receivesFog;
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
        /// <summary>#357: the asset that shows a constant texture (LiberaFxEffectAsset.Textures), or null: it is baked. Of an Engine Texture always.</summary>
        internal Texture file;
        /// <summary>#647: the texture in the project that an Engine Texture names.</summary>
        internal string path;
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
                if (definition.animation != IntPtr.Zero) LiberaNative.libera_vertex_animation_release(definition.animation);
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
            var query = LiberaNative.libera_render_description_procedural_asset_name(Handle, index, null, 0, out var bytes);
            if (query != NativeResult.InsufficientWork) LiberaProceduralNative.Check(query, "asset name");
            var name = new byte[bytes];
            fixed (byte* destination = name)
                LiberaProceduralNative.Check(LiberaNative.libera_render_description_procedural_asset_name(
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
                LiberaProceduralNative.Check(LiberaNative.libera_render_description_procedural_count(description.Handle,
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
                    LiberaProceduralNative.Check(LiberaNative.libera_render_description_procedural(description.Handle,
                        index, ref info), "description");
                    if (info.structSize < sizeof(NativeProceduralResource))
                        throw new InvalidOperationException("The native library liberafx_native is older than this LIBERA FX package. Install both from the same release, and start Unity again.");
                    var definition = new LiberaFxProceduralDefinition
                    {
                        index = index, nodeId = NativeDescriptions.Guid(info.nodeId),
                        kind = info.kind == LiberaProceduralNative.KindModel ? "ProceduralModel"
                            : info.kind == LiberaProceduralNative.KindTexture ? "ProceduralTexture"
                            : info.kind == LiberaProceduralNative.KindVertexAnimation ? "VertexAnimation"
                            : info.kind == LiberaProceduralNative.KindEngineTexture ? "EngineTexture" : "ProceduralMaterial",
                        path = info.kind == LiberaProceduralNative.KindEngineTexture ? Marshal.PtrToStringUTF8((IntPtr)info.path) : null,
                        resolution = (int)info.resolution, blend = (LiberaFxProceduralBlend)info.blend, cutoff = info.cutoff,
                        doubleSided = (info.flags & LiberaNative.LIBERA_PROCEDURAL_DOUBLE_SIDED) != 0, receivesFog = (info.flags & LiberaNative.LIBERA_PROCEDURAL_IGNORES_FOG) == 0,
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
                        var query = LiberaNative.libera_render_description_procedural_identity(
                            description.Handle, index, null, 0, out var bytes);
                        if (query != NativeResult.InsufficientWork) LiberaProceduralNative.Check(query, "identity");
                        var identity = new byte[bytes];
                        fixed (byte* destination = identity)
                            LiberaProceduralNative.Check(LiberaNative.libera_render_description_procedural_identity(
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

namespace LiberaFx
{
    using LiberaFx.Unity;

    internal unsafe partial struct NativeProceduralModelTarget
    {
        internal const uint WroteVertices = 1, WroteTriangles = 2; // LIBERA_PROCEDURAL_WROTE_*
    }
}
