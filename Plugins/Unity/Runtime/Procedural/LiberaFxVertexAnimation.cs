using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // LiberaVertexAnimationInfo and LiberaVertexAnimationTexture (liberafx/renderer/VertexAnimation.h).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeVertexAnimationInfo
    {
        public uint movement, vertexCount, indexCount, pieceCount, frameCount;
        public float frameRate;
        public uint loop, textureWidth, textureHeight, reserved;
        public Vector3 boundsMin, boundsMax;
        public fixed byte sourceHash[32];
    }
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeVertexAnimationTexture
    {
        public IntPtr texels;
        public uint width, height, rowsPerFrame, reserved;
        public Vector3 boxMin, boxSize;
    }

    /// <summary>
    /// The movement of a Vertex Animation (#351, docs/design/vertex-animation.md) in the host's axes and units. For a CPU model
    /// the compute step that writes its copies reads it (LiberaCpuModelExpand.compute), for a GPU model its shader
    /// (LiberaProceduralGpuModel.shader). A
    /// buffer has the texels, because a compute shader reads them one by one: no device lacks the format.
    /// </summary>
    internal sealed unsafe class LiberaFxVertexAnimation : IDisposable
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_spawnable_host_vertex_animation(ulong host, byte* key, out IntPtr animation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_vertex_animation_info(IntPtr animation, out NativeVertexAnimationInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_vertex_animation_texture(IntPtr animation, ref CoordinateBasis basis,
            out NativeVertexAnimationTexture texture, out LiberaProceduralView mesh);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_vertex_animation_release(IntPtr animation);

        private static readonly int TexelsId = Shader.PropertyToID("_Movement"), ShapeId = Shader.PropertyToID("_MovementShape"), BoxMinId = Shader.PropertyToID("_MovementBoxMin"),
            BoxSizeId = Shader.PropertyToID("_MovementBoxSize");
        private readonly int width;
        private readonly Vector4 shape; // frames, rows a frame, loops, pieces
        private ComputeBuffer texels;
        /// <summary>Around every vertex in every frame.</summary>
        internal readonly Bounds bounds;
        internal long Bytes => texels == null ? 0 : (long)texels.count * texels.stride;

        /// <summary>The animation of the host's package with this key; the caller releases it.</summary>
        internal static IntPtr Open(NativeInstance.NativeSpawnableHostBase host, byte[] key)
        {
            if (key == null || key.Length != 16) throw new InvalidOperationException("A Vertex Animation has no key.");
            IntPtr animation;
            fixed (byte* data = key)
                LiberaProceduralNative.Check(libera_spawnable_host_vertex_animation(host.RuntimeHandle, data, out animation), "vertex animation");
            return animation;
        }

        /// <summary>mesh: the resting mesh in effect axes; it stays until the next call with the animation or its release.</summary>
        internal LiberaFxVertexAnimation(IntPtr animation, CoordinateBasis basis, out LiberaProceduralView mesh)
        {
            if (sizeof(NativeVertexAnimationInfo) != 96 || sizeof(NativeVertexAnimationTexture) != 48)
                throw new InvalidOperationException("Vertex Animation C ABI layout mismatch.");
            if (!SystemInfo.supportsComputeShaders) throw new NotSupportedException("A Vertex Animation needs compute shaders.");
            LiberaProceduralNative.Check(libera_vertex_animation_info(animation, out var info), "vertex animation");
            LiberaProceduralNative.Check(libera_vertex_animation_texture(animation, ref basis, out var texture, out mesh), "vertex animation");
            width = (int)texture.width;
            shape = new Vector4(info.frameCount, texture.rowsPerFrame, info.loop, info.movement);
            bounds = new Bounds(texture.boxMin + texture.boxSize * .5f, texture.boxSize);
            var data = new ulong[checked(width * (int)texture.height)];
            fixed (ulong* target = data) Buffer.MemoryCopy((void*)texture.texels, target, data.LongLength * 8, data.LongLength * 8);
            texels = new ComputeBuffer(data.Length, 8);
            texels.SetData(data);
        }

        internal void Bind(ComputeShader shader, int kernel)
        {
            if (texels == null) throw new ObjectDisposedException(nameof(LiberaFxVertexAnimation));
            shader.SetBuffer(kernel, TexelsId, texels);
            shader.SetVector(ShapeId, shape);
            shader.SetVector(BoxMinId, BoxMin);
            shader.SetVector(BoxSizeId, bounds.size);
        }

        /// <summary>For a draw whose shader moves the vertices itself (LiberaModelMovement.hlsl).</summary>
        internal void Bind(MaterialPropertyBlock block)
        {
            if (texels == null) throw new ObjectDisposedException(nameof(LiberaFxVertexAnimation));
            block.SetBuffer(TexelsId, texels);
            block.SetVector(ShapeId, shape);
            block.SetVector(BoxMinId, BoxMin);
            block.SetVector(BoxSizeId, bounds.size);
        }

        private Vector4 BoxMin => new Vector4(bounds.min.x, bounds.min.y, bounds.min.z, width);

        public void Dispose()
        {
            texels?.Release();
            texels = null;
        }
    }
}
