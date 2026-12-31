using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139 the C views of liberafx/Gpu.h and liberafx/Renderer.h: Core reads a scope's
    // GPU work and render configuration, applies every engine-neutral rule and returns plain values. Unity only
    // resolves the identity strings (textures, materials, meshes) and creates its GPU state and draws. Layouts are
    // generated, and so are the reads (LiberaCalls.generated.cs): each throws with the name of the function that failed.

    internal static unsafe class NativeDescriptions
    {
        // LIBERA_VIEW_DEPENDENT_VIEW_ROWS | _PROJECTION | _SORT (#285): what a CPU card evaluates again for another camera.
        internal const uint ViewDependentPerCamera = LiberaNative.LIBERA_VIEW_DEPENDENT_VIEW_ROWS | LiberaNative.LIBERA_VIEW_DEPENDENT_PROJECTION |
            LiberaNative.LIBERA_VIEW_DEPENDENT_SORT;

        internal static string Message(byte* buffer)
        {
            var length = 0;
            while (length < 1024 && buffer[length] != 0) ++length;
            return Encoding.UTF8.GetString(buffer, length);
        }

        internal static void Require(NativeResult result, string what)
        {
            if (result != NativeResult.Ok) throw Failed(result, what);
        }

        internal static InvalidOperationException Failed(NativeResult result, string what) => new InvalidOperationException(what + " failed (" + result + ").");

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

        internal static byte[] Bytes(byte* bytes, int count = 16) => new ReadOnlySpan<byte>(bytes, count).ToArray();

        /// <summary>count rows of 16 GUID bytes (Draw / Emitter Matrix rows, discontinuity rows).</summary>
        internal static byte[][] Rows(byte* bytes, int count)
        {
            var rows = new byte[count][];
            for (var row = 0; row < count; ++row) rows[row] = Bytes(bytes + row * 16);
            return rows;
        }

        internal static bool IsZero(byte* bytes)
        {
            ReadOnlySpan<byte> zero = stackalloc byte[16];
            return zero.SequenceEqual(new ReadOnlySpan<byte>(bytes, 16));
        }
    }

    /// <summary>One scope's GPU payload read by Core (libera_gpu_payload_read); immutable, destroyed once.</summary>
    internal sealed unsafe partial class NativeGpuPayload : IDisposable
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
            if (result != NativeResult.Ok || handle == IntPtr.Zero)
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
            if (result != NativeResult.Ok || handle == IntPtr.Zero)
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
            if (result != NativeResult.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("GPU program rejected by Core (" + result + "): " + NativeDescriptions.Message(message));
            return new NativeGpuPayload(handle);
        }

        /// <summary>#327: the operators of the project's interpreter, for payloads read from now on; null: none. Returns Core's reason, or null.</summary>
        internal static string SetProjectOperators(byte[] list)
        {
            var message = stackalloc byte[1024];
            message[0] = 0;
            fixed (byte* block = list)
                return LiberaNative.libera_gpu_set_project_operators(block, (ulong)(list?.Length ?? 0), message, 1024) == NativeResult.Ok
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
            if (result == NativeResult.Ok) return null;
            var reason = NativeDescriptions.Message(message);
            return reason.Length > 0 ? reason : result.ToString();
        }

        /// <summary>#327: the project's node packs whose functions a program runs. effect: its name in the log line.</summary>
        internal LiberaFxNodePackUse[] NodePacks(uint program, uint count, string effect)
        {
            if (count == 0) return Array.Empty<LiberaFxNodePackUse>();
            var packs = new LiberaFxNodePackUse[count];
            for (var index = 0u; index < count; ++index)
                packs[index] = new LiberaFxNodePackUse
                {
                    Id = String(LiberaNative.LIBERA_GPU_STRING_NODE_PACK, program, index),
                    ExportedVersion = String(LiberaNative.LIBERA_GPU_STRING_NODE_PACK_EXPORTED, program, index),
                    Version = String(LiberaNative.LIBERA_GPU_STRING_NODE_PACK_RUNNING, program, index),
                    notice = NodePackNotice(program, index, effect ?? "")
                };
            return packs;
        }

        internal IntPtr Handle => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(NativeGpuPayload));

        // What is prepared from it keeps it (a play's sources, constraints and ribbons name entries of it), and nobody disposes that.
        ~NativeGpuPayload() => Free();

        public void Dispose()
        {
            Free();
            GC.SuppressFinalize(this);
        }

        private void Free()
        {
            if (handle == IntPtr.Zero) return;
            LiberaNative.libera_gpu_payload_destroy(handle);
            handle = IntPtr.Zero;
        }
    }

    /// <summary>A render configuration described by Core (libera_render_describe); immutable, destroyed once.</summary>
    internal sealed unsafe partial class NativeRenderDescription : IDisposable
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
            if (result != NativeResult.Ok || handle == IntPtr.Zero)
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
            if (result != NativeResult.Ok || handle == IntPtr.Zero)
                throw new InvalidOperationException("Render configuration rejected by Core (" + result + "): " +
                    NativeDescriptions.Message(message));
            return new NativeRenderDescription(handle);
        }

        internal IntPtr Handle => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(NativeRenderDescription));

        /// <summary>#146/#185 the scope's quality / LOD table, or null when no draw is limited.</summary>
        internal LiberaFxLodLevels Levels()
        {
            NativeInstance.Check(LiberaNative.libera_lod_levels_create(Handle, out var levels));
            return levels == IntPtr.Zero ? null : new LiberaFxLodLevels(levels, (int)LodDefaultTier());
        }

        internal byte[] RenderGraph(uint draw) => DrawRenderGraph(draw) is { Length: > 0 } graph ? graph : null;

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
