// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>The GPU particle record (docs/design/particle-layout.md), in bytes.</summary>
    internal static class LiberaGpuLayout
    {
        internal const int ParticleStride = 80;
        internal const int ParticleWords = 20;
        /// <summary>A particle buffer has rows of 16 bytes as its elements, so many for each particle.</summary>
        internal const int RowStride = 16, ParticleRows = 5;
        internal static ComputeBuffer NewParticles(int count) => new ComputeBuffer(checked(count * ParticleRows), RowStride);
        internal static int ParticleCount(ComputeBuffer buffer) => buffer.count / ParticleRows;
        /// <summary>The rows of one uploaded CPU particle; its layout word says which.</summary>
        internal static int UploadRows(uint layout) => (int)(layout & 15u);
        internal const int PositionOffset = 0;
        internal const int VelocityOffset = 16;
        internal const int ColorOffset = 32;
        internal const int SizeOffset = 48;
        internal const int RotationOffset = 56;
        internal const int AgeOffset = 12;
        internal const int LifetimeOffset = 28;
        internal const int AliveOffset = 68;
        internal const int SeedOffset = 64;
        internal const int Custom0Offset = 60;
        internal const int Custom1Offset = 72;
        internal const int Custom2Offset = 76;
        /// <summary>The rows of an instance, RowStride each: Vector4 in a buffer.</summary>
        internal const int InstanceRows = 4, InstanceTransform0 = 0, InstanceTransform1 = 1, InstanceTransform2 = 2, InstanceColor = 3;
        /// <summary>The rows of the second buffer of a sprite, RowStride each: Vector4 in a buffer.</summary>
        internal const int SpriteChannelsRows = 4, SpriteChannelsRectCurrent = 0, SpriteChannelsRectNext = 1, SpriteChannelsFlipbook = 2, SpriteChannelsParticle = 3;
    }

    /// <summary>One GPU particle, as ComputeBuffer.GetData and SetData copy it. Read and write the values; the rows can
    /// change.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct LiberaGpuParticle
    {
        Vector4 positionAge;
        Vector4 velocityLifetime;
        Vector4 color;
        Vector4 sizeRotation;
        uint seedAliveX, seedAliveY, seedAliveZ, seedAliveW;
        public Vector3 Position
        {
            readonly get => new Vector3(positionAge.x, positionAge.y, positionAge.z);
            set { positionAge.x = value.x; positionAge.y = value.y; positionAge.z = value.z; }
        }
        public Vector3 Velocity
        {
            readonly get => new Vector3(velocityLifetime.x, velocityLifetime.y, velocityLifetime.z);
            set { velocityLifetime.x = value.x; velocityLifetime.y = value.y; velocityLifetime.z = value.z; }
        }
        public Vector4 Color
        {
            readonly get => color;
            set => color = value;
        }
        public Vector2 Size
        {
            readonly get => new Vector2(sizeRotation.x, sizeRotation.y);
            set { sizeRotation.x = value.x; sizeRotation.y = value.y; }
        }
        public float Rotation
        {
            readonly get => sizeRotation.z;
            set => sizeRotation.z = value;
        }
        public float Age
        {
            readonly get => positionAge.w;
            set => positionAge.w = value;
        }
        public float Lifetime
        {
            readonly get => velocityLifetime.w;
            set => velocityLifetime.w = value;
        }
        public bool Alive
        {
            readonly get => seedAliveY != 0;
            set => seedAliveY = value ? 1u : 0u;
        }
        public uint Seed
        {
            readonly get => seedAliveX;
            set => seedAliveX = value;
        }
        public float Custom0
        {
            readonly get => sizeRotation.w;
            set => sizeRotation.w = value;
        }
        public float Custom1
        {
            readonly get => BitConverter.Int32BitsToSingle((int)seedAliveZ);
            set => seedAliveZ = (uint)BitConverter.SingleToInt32Bits(value);
        }
        public float Custom2
        {
            readonly get => BitConverter.Int32BitsToSingle((int)seedAliveW);
            set => seedAliveW = (uint)BitConverter.SingleToInt32Bits(value);
        }
    }
}
