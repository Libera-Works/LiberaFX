// Research prototype only: Unity ignores directories ending in '~'.
// Not part of the package, not connected to a playback host or renderer.
using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity.Draft
{
    internal static unsafe class CpuRibbonInteropDraft
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct Limits
        {
            public ulong Events, Nodes, Edges, Groups, Paths, PathIndices, Points, Vertices, Indices;
            public ulong ProfileKeys, PreparedPoints;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct Scope
        {
            public ulong Instance;
            public fixed byte Container[16];
            public fixed byte System[16];
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct Key
        {
            public double Distance, Value, InSlope, OutSlope, InWeight, OutWeight;
            public uint Interpolation, Reserved;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct Plane
        {
            public uint Facing, UvMode;
            public float UpX, UpY, UpZ, CameraX, CameraY, CameraZ, RepeatLength;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct Path
        {
            public uint VertexOffset, VertexCount, IndexOffset, IndexCount;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 4)]
        internal struct Vertex
        {
            public float X, Y, Z, U, V, R, G, B, A;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct Packet
        {
            public ulong Epoch, Revision;
            public double EffectTime;
            public uint Mode, PathCount, VertexCount, IndexCount;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct Diagnostic
        {
            public uint Cause, Stage, Shortages, Flags;
            public ulong PendingEvents, LiveNodes, StreamsUsed, StreamCapacity, StreamsRequired;
            public ulong FirstRequiredPreparedPoints;
            public Limits Available, Required;
            public uint Profile, Reserved;
        }

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern uint libra_ribbon_draft_abi_version();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libra_ribbon_draft_acquire(ulong context, Scope* scope,
            uint relation, Limits* limits, ulong* lease);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libra_ribbon_draft_update(ulong context, ulong lease, double width,
            Plane* plane, uint mode, Key* keys, uint keyCount, uint minimumSegments, double maxNormalizedStep);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libra_ribbon_draft_grow(ulong context, ulong lease, Limits* limits);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libra_ribbon_draft_retry(ulong context, ulong lease);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libra_ribbon_draft_diagnostic(ulong context, ulong lease, Diagnostic* diagnostic);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libra_ribbon_draft_info(ulong context, ulong lease, Packet* packet);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_ribbon_draft_copy(ulong context, ulong lease, ulong epoch, ulong revision,
            Path* paths, uint pathCapacity, Vertex* vertices, uint vertexCapacity,
            uint* indices, uint indexCapacity, Packet* packet);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libra_ribbon_draft_retire(ulong context, ulong lease);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int libra_ribbon_draft_close(ulong context);

        internal sealed class CopiedPacket
        {
            internal Packet Info;
            internal Path[] Paths;
            internal Vertex[] Vertices;
            internal uint[] Indices;
        }

        internal static void ValidateLayout()
        {
            if (libra_ribbon_draft_abi_version() != 1 || sizeof(Limits) != 88 ||
                sizeof(Scope) != 40 || sizeof(Key) != 56 || sizeof(Plane) != 36 ||
                sizeof(Path) != 16 || sizeof(Vertex) != 36 || sizeof(Packet) != 40 ||
                sizeof(Diagnostic) != 248)
                throw new NotSupportedException("Unsupported CPU Ribbon draft ABI layout.");
        }

        // Must run on the serialized native host owner thread. Nothing is pinned
        // after this synchronous call; the renderer must separately track stale
        // packets, detach, render-thread work and GPU fences.
        internal static int Copy(ulong context, ulong lease, int maxPaths, int maxVertices, int maxIndices,
            out CopiedPacket copied)
        {
            copied = null;
            if (maxPaths < 0 || maxVertices < 0 || maxIndices < 0) throw new ArgumentOutOfRangeException();
            Packet info = default;
            int result = libra_ribbon_draft_info(context, lease, &info);
            if (result != 0) return result;
            if (info.PathCount > maxPaths || info.VertexCount > maxVertices || info.IndexCount > maxIndices)
                return 4; // LIBRA_INSUFFICIENT_WORK; never allocate beyond the adapter budget.
            var candidate = new CopiedPacket
            {
                Paths = new Path[(int)info.PathCount],
                Vertices = new Vertex[(int)info.VertexCount],
                Indices = new uint[(int)info.IndexCount]
            };
            Packet actual = default;
            fixed (Path* paths = candidate.Paths)
            fixed (Vertex* vertices = candidate.Vertices)
            fixed (uint* indices = candidate.Indices)
            {
                result = libra_ribbon_draft_copy(context, lease, info.Epoch, info.Revision,
                    paths, info.PathCount, vertices, info.VertexCount, indices, info.IndexCount, &actual);
            }
            if (result != 0) return result;
            candidate.Info = actual;
            copied = candidate;
            return 0;
        }
    }
}
