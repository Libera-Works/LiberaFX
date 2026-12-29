// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>The GPU particle record (docs/design/particle-layout.md).</summary>
    internal static class LiberaGpuLayout
    {
        /// <summary>A particle buffer has rows of 16 bytes as its elements; the layout word of a program says which of them a particle has.</summary>
        internal const int RowStride = 16;
        /// <summary>A particle with every row: an event copy, a LiberaGpuParticle.</summary>
        internal const uint FullLayout = 196;
        internal const int FullRows = 4;
        internal static int Rows(uint layout) => (int)(layout & 63u);
        internal static ComputeBuffer NewParticles(int count, uint layout) => new ComputeBuffer(checked(count * Rows(layout)), RowStride);
        internal static int ParticleCount(ComputeBuffer buffer, uint layout) => buffer.count / Rows(layout);
        /// <summary>Reads particles of a program's buffer, for tests: a row that is not there has its defaults.</summary>
        internal static void Read(ComputeBuffer buffer, int first, LiberaGpuParticle[] particles, uint layout)
        {
            var rows = new Vector4[particles.Length * Rows(layout)];
            buffer.GetData(rows, 0, first * Rows(layout), rows.Length);
            for (var index = 0; index < particles.Length; ++index)
            {
                var at = index * Rows(layout);
                var particle = new LiberaGpuParticle();
                particle.row0 = rows[at++];
                particle.row1 = rows[at++];
                particle.row2 = (layout & 64u) != 0 ? rows[at++] : new Vector4(0, 0, 0, 0);
                particle.row3 = (layout & 128u) != 0 ? rows[at++] : new Vector4(1, 1, 1, 1);
                particles[index] = particle;
            }
        }
        /// <summary>The other way round: all particles of the buffer, their named attributes 0.</summary>
        internal static void Write(ComputeBuffer buffer, LiberaGpuParticle[] particles, uint layout)
        {
            var rows = new Vector4[particles.Length * Rows(layout)];
            for (var index = 0; index < particles.Length; ++index)
            {
                var at = index * Rows(layout);
                rows[at++] = particles[index].row0;
                rows[at++] = particles[index].row1;
                if ((layout & 64u) != 0) rows[at++] = particles[index].row2;
                if ((layout & 128u) != 0) rows[at++] = particles[index].row3;
            }
            buffer.SetData(rows);
        }
        /// <summary>The rows of an instance, RowStride each: Vector4 in a buffer.</summary>
        internal const int InstanceRows = 4, InstanceTransform0 = 0, InstanceTransform1 = 1, InstanceTransform2 = 2, InstanceColor = 3;
        /// <summary>The rows of the second buffer of a sprite, RowStride each: Vector4 in a buffer.</summary>
        internal const int SpriteChannelsRows = 4, SpriteChannelsRectCurrent = 0, SpriteChannelsRectNext = 1, SpriteChannelsFlipbook = 2, SpriteChannelsParticle = 3;
    }

    /// <summary>One GPU particle with every row, as ComputeBuffer.GetData copies an event copy and LiberaGpuLayout.Read a particle of a
    /// program. Read and write the values; the rows can change.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct LiberaGpuParticle
    {
        internal Vector4 row0, row1, row2, row3;
        public Vector3 Position
        {
            readonly get => new Vector3(row0.x, row0.y, row0.z);
            set { row0.x = value.x; row0.y = value.y; row0.z = value.z; }
        }
        public Vector3 Velocity
        {
            readonly get => new Vector3(row2.x, row2.y, row2.z);
            set { row2.x = value.x; row2.y = value.y; row2.z = value.z; }
        }
        public Vector4 Color
        {
            readonly get => row3;
            set => row3 = value;
        }
        public Vector2 Size
        {
            readonly get => new Vector2(row1.z, row1.w);
            set { row1.z = value.x; row1.w = value.y; }
        }
        public float Rotation
        {
            readonly get => row2.w;
            set => row2.w = value;
        }
        public float Age
        {
            readonly get => row0.w;
            set => row0.w = value;
        }
        public float Lifetime
        {
            readonly get => row1.x;
            set => row1.x = value;
        }
        /// <summary>A dead particle has a Lifetime of 0.</summary>
        public readonly bool Alive => Lifetime > 0;
        public uint Seed
        {
            readonly get => (uint)BitConverter.SingleToInt32Bits(row1.y);
            set => row1.y = BitConverter.Int32BitsToSingle((int)value);
        }
    }
}
