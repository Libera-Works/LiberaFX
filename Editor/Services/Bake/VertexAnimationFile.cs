using System.Runtime.InteropServices;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Services.Bake;

/// <summary>
/// The file of a vertex animation (LFBK, kind 5; bake.md, section 2.2). Core writes and reads it
/// (Core/include/liberafx/renderer/VertexAnimation.h), so there is one form of it, and the picture shows what the engines draw.
/// </summary>
internal sealed class VertexAnimationFile : IDisposable
{
    public sealed record Details(bool Pieces, int Vertices, int Triangles, int PieceCount, int Frames, float FrameRate, bool Loop,
        int TextureWidth, int TextureHeight, float[] BoundsMin, float[] BoundsMax)
    {
        /// <summary>The length in seconds: a loop goes on from its last frame to its first.</summary>
        public float Seconds => FrameRate > 0 ? (Loop ? Frames : Frames - 1) / FrameRate : 0;
        public long TextureBytes => (long)TextureWidth * TextureHeight * 8;
    }

    private readonly nint _library;
    private nint _animation;
    public Details Info { get; }

    private VertexAnimationFile(string library, Func<nint, nint> open)
    {
        _library = NativeLibrary.Load(library);
        try
        {
            _animation = open(_library);
            var info = Marshal.AllocHGlobal(InfoBytes);
            try
            {
                Check(Export<GetInfo>("libera_vertex_animation_info")(_animation, info));
                int Whole(int at) => Marshal.ReadInt32(info, at);
                float[] Three(int at)
                {
                    var values = new float[3];
                    Marshal.Copy(info + at, values, 0, 3);
                    return values;
                }
                Info = new(Whole(0) == 1, Whole(4), Whole(8) / 3, Whole(12), Whole(16), BitConverter.Int32BitsToSingle(Whole(20)), Whole(24) != 0,
                    Whole(28), Whole(32), Three(40), Three(52));
            }
            finally { Marshal.FreeHGlobal(info); }
        }
        catch
        {
            Dispose();
            throw;
        }
    }

    /// <summary>Reads a file; one that is damaged or beyond the limits is an InvalidDataException.</summary>
    public static VertexAnimationFile Read(byte[] bytes, string library) => new(library, handle =>
    {
        Check(Export<ReadFile>(handle, "libera_vertex_animation_read")(bytes, (ulong)bytes.Length, out var animation));
        return animation;
    });

    /// <summary>The file of some frames.</summary>
    public static byte[] Make(VertexAnimationFrames frames, byte[] sourceHash, string library)
    {
        if (sourceHash.Length != 32) throw new ArgumentException("A source hash has 32 bytes.", nameof(sourceHash));
        var pinned = new List<GCHandle>();
        nint Pin(Array values)
        {
            if (values.Length == 0) return 0;
            pinned.Add(GCHandle.Alloc(values, GCHandleType.Pinned));
            return pinned[^1].AddrOfPinnedObject();
        }
        try
        {
            var source = new Source
            {
                Vertices = Pin(frames.Vertices), Indices = Pin(frames.Indices), Positions = Pin(frames.Positions), Normals = Pin(frames.Normals),
                PieceOf = Pin(frames.PieceOf), Pivots = Pin(frames.Pivots), Poses = Pin(frames.Poses),
                Movement = frames.Pieces ? 1u : 0u, VertexCount = (uint)frames.Vertices.Length / 12, IndexCount = (uint)frames.Indices.Length,
                PieceCount = (uint)frames.Pivots.Length / 3, FrameCount = (uint)frames.Frames, FrameRate = frames.FrameRate, Loop = frames.Loop ? 1u : 0u,
                SourceHash = sourceHash
            };
            using var made = new VertexAnimationFile(library, handle =>
            {
                Check(Export<Create>(handle, "libera_vertex_animation_create")(in source, out var animation));
                return animation;
            });
            Check(made.Export<GetBytes>("libera_vertex_animation_bytes")(made._animation, out var bytes, out var size));
            var result = new byte[size];
            Marshal.Copy(bytes, result, 0, result.Length);
            return result;
        }
        finally { foreach (var handle in pinned) handle.Free(); }
    }

    /// <summary>The mesh at a frame, as the engines' shaders draw it.</summary>
    public ProceduralMeshPreviewFrame Pose(float frame)
    {
        var view = Marshal.AllocHGlobal(88);
        try
        {
            Check(Export<GetPose>("libera_vertex_animation_pose")(_animation, frame, view));
            return ProceduralMeshPreview.FromView(view);
        }
        finally { Marshal.FreeHGlobal(view); }
    }

    public void Dispose()
    {
        if (_animation != 0) Export<Release>("libera_vertex_animation_release")(_animation);
        _animation = 0;
        NativeLibrary.Free(_library);
    }

    private static void Check(int result)
    {
        if (result != 0) throw new InvalidDataException(result == 2 ? "The Vertex Animation is damaged or beyond the limits." : $"The native library refused the Vertex Animation ({result}).");
    }

    private T Export<T>(string name) where T : Delegate => Export<T>(_library, name);
    private static T Export<T>(nint library, string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));

    private const int InfoBytes = 96;
    [StructLayout(LayoutKind.Sequential)]
    private struct Source
    {
        public nint Vertices, Indices, Positions, Normals, PieceOf, Pivots, Poses;
        public uint Movement, VertexCount, IndexCount, PieceCount, FrameCount;
        public float FrameRate;
        public uint Loop, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 32)] public byte[] SourceHash;
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(in Source source, out nint animation);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReadFile([In] byte[] bytes, ulong size, out nint animation);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetInfo(nint animation, nint info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetBytes(nint animation, out nint bytes, out ulong size);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetPose(nint animation, float frame, nint view);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Release(nint animation);
}
