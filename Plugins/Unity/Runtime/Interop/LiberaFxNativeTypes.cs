using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;

[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("LiberaFx.Unity.Contracts")]

namespace LiberaFx.Unity
{
    public enum SpawnableTemplatePayloadKind : uint
    {
        RenderConfiguration, GpuContainers, GpuPrograms = 2
    }

    public enum SpawnableHostEventKind : uint
    {
        Spawn = 1, Stop = 2, Destroy = 3, Signal = 4, ForceTerminated = 5
    }

    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 40)]
    public struct NativeValue
    {
        [FieldOffset(0)] public double X;
        [FieldOffset(8)] public double Y;
        [FieldOffset(16)] public double Z;
        [FieldOffset(24)] public double W;
        [FieldOffset(32)] public uint ComponentCount;
        [FieldOffset(36)] public uint Reserved;
    }

    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 32)]
    public struct NativeLifetimeSample
    {
        [FieldOffset(0)] public double Age;
        [FieldOffset(8)] public double Remaining;
        [FieldOffset(16)] public double NormalizedAge;
        [FieldOffset(24)] public uint Expired;
        [FieldOffset(28)] public uint Infinite;
    }

    [StructLayout(LayoutKind.Explicit, Pack = 4, Size = 20)]
    public struct AtlasFrame
    {
        [FieldOffset(0)] public uint FrameIndex;
        [FieldOffset(4)] public float U;
        [FieldOffset(8)] public float V;
        [FieldOffset(12)] public float Width;
        [FieldOffset(16)] public float Height;
    }

    [StructLayout(LayoutKind.Explicit, Pack = 4, Size = 36)]
    public struct SpriteVertex
    {
        [FieldOffset(0)] public float X;
        [FieldOffset(4)] public float Y;
        [FieldOffset(8)] public float Z;
        [FieldOffset(12)] public float U;
        [FieldOffset(16)] public float V;
        [FieldOffset(20)] public float R;
        [FieldOffset(24)] public float G;
        [FieldOffset(28)] public float B;
        [FieldOffset(32)] public float A;
    }

    [StructLayout(LayoutKind.Sequential)]

    public sealed class SpawnableHostEvent
    {
        public uint Kind { get; }
        public SpawnableHostEventKind EventKind => (SpawnableHostEventKind)Kind;
        public byte[] ContainerId { get; }
        public ulong InstanceId { get; }
        public double Time { get; }
        public ulong Seed { get; }
        public byte[] SignalNodeId { get; }
        /// <summary>Spawn: the parent template's instance that spawned this one (0 = the effect root).</summary>
        public ulong ParentInstanceId { get; }

        internal SpawnableHostEvent(uint kind, byte[] containerId, ulong instanceId,
            double time, ulong seed, byte[] signalNodeId, ulong parentInstanceId = 0)
        {
            ParentInstanceId = parentInstanceId;
            Kind = kind;
            ContainerId = containerId;
            InstanceId = instanceId;
            Time = time;
            Seed = seed;
            SignalNodeId = signalNodeId;
        }
    }

    // What needs Unity is in LiberaFxGameIoEvent.Unity.cs: LiberaFx.InteropTests compiles this file without it.
    public sealed partial class LiberaFxGameIoEvent
    {
        public byte[] ContainerId { get; }
        public ulong InstanceId { get; }
        public uint PortIndex { get; }
        public string Name => NameId.Text;
        /// <summary>#593: the name with its number: compare it with a LiberaFxName that you keep.</summary>
        public LiberaFxName NameId { get; }
        public byte Kind { get; }
        public byte Width { get; }
        public bool IsColor { get; }
        public double[] Values { get; }
        /// <summary>#290: where an Output Signal was sent, in Unity world coordinates: its Position pin, else the instance of
        /// the Spawnable Group it came from, else the effect's place. Zero for a property.</summary>
        public double[] Position { get; }

        internal readonly NativeGameIoEvent Native;

        internal LiberaFxGameIoEvent(byte[] containerId, ulong instanceId, uint portIndex,
            byte kind, byte width, bool isColor, double[] values, LiberaFxName portName, double[] position, NativeGameIoEvent native)
        {
            Native = native;
            ContainerId = containerId;
            InstanceId = instanceId;
            PortIndex = portIndex;
            NameId = portName;
            Kind = kind;
            Width = width;
            IsColor = isColor;
            Values = values;
            Position = position;
        }
    }

    public static class NativeAbi
    {
        // These records are public with names of their own and are cast at the call (docs/design/generated-csharp.md).
        // InteropContractTests compares their members too; all others are generated.
        public static unsafe void ValidateLayout()
        {
            if (sizeof(NativeValue) != sizeof(LiberaFx.NativeValue) || sizeof(NativeLifetimeSample) != sizeof(LiberaFx.NativeLifetimeSample) ||
                sizeof(AtlasFrame) != sizeof(NativeAtlasFrame) || sizeof(SpriteVertex) != sizeof(NativeSpriteVertex) ||
                sizeof(EffectTimeSnapshot) != sizeof(NativeEffectTimeSnapshot) || sizeof(FixedStepInfo) != sizeof(NativeFixedStepInfo) ||
                sizeof(CoordinateBasis) != sizeof(NativeCoordinateBasis))
                throw new TypeLoadException("LiberaFx POD layout does not match the native C ABI.");
        }
    }

    public sealed class NativeSignal
    {
        internal readonly byte[] Id;

        public NativeSignal(string nodeGuid)
        {
            var hex = Guid.Parse(nodeGuid).ToString("N");
            Id = new byte[16];
            for (var i = 0; i < 16; ++i)
                Id[i] = byte.Parse(hex.Substring(i * 2, 2), NumberStyles.HexNumber, CultureInfo.InvariantCulture);
        }

        // Scoped CPU topology calls use canonical UUID order, not Guid.ToByteArray().
        public byte[] ToCanonicalBytes() => (byte[])Id.Clone();
    }
}

namespace LiberaFx
{
    // The numbers of a particle by name.
    internal unsafe partial struct NativeCpuParticleSnapshot
    {
        internal float PositionX => position[0];
        internal float PositionY => position[1];
        internal float PositionZ => position[2];
        internal float ColorR => color[0];
        internal float ColorG => color[1];
        internal float ColorB => color[2];
        internal float ColorA => color[3];
        internal float SizeX => size[0];
        internal float SizeY => size[1];
    }
}
