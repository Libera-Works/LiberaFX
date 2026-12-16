using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;

[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("LiberaFx.Unity.Contracts")]

namespace LiberaFx.Unity
{
    public enum NativeResult : int
    {
        Ok, InvalidArgument, InvalidBinary, UnsupportedBinary, InsufficientWork,
        Busy, QueueRejected, NotReady, NodeNotFound, DivideByZero, NonFinite,
        InvalidValueType, UnknownCustomNode, InvalidHandle, InstructionBudgetExceeded,
        OutOfMemory, InternalError, CounterOverflow = 17, ArithmeticOverflow = 18
    }

    public enum NativeValueType : int
    {
        None = 0, Float = 1, Int32 = 2, Vector2 = 3, Vector3 = 4,
        Vector4 = 5, Color = 6, Enum = 7, Matrix3x3 = 8, Matrix3x4 = 9, Matrix4x4 = 10, Unknown = 255
    }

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

    // liberafx::RenderParticle / LiberaRenderParticle: one particle as simulated.
    [StructLayout(LayoutKind.Sequential, Pack = 8, Size = 184)]
    internal unsafe struct NativeRenderParticle
    {
        public fixed double position[3];
        public fixed double velocity[3];
        public fixed double color[4];
        public fixed double size[2];
        public double age, life;
        public ulong id;
        public double rotation; // #127: roll in radians.
        public fixed double orientation[4]; // #127: quaternion (x, y, z, w), identity when unset.
        public fixed double tangent[3]; // #128: a ribbon point's strip direction (libera_ribbon_tangents), else zero.
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4, Size = 76)]
    internal unsafe struct NativeRenderGraphOutput
    {
        public fixed byte id[64];
        public uint offset, width, space;
    }

    // Float fields since #144 stage 4 (the particle storage is float).
    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 48)]
    internal struct NativeCpuParticleSnapshot
    {
        [FieldOffset(0)] public ulong Id;
        [FieldOffset(8)] public float PositionX;
        [FieldOffset(12)] public float PositionY;
        [FieldOffset(16)] public float PositionZ;
        [FieldOffset(20)] public float ColorR;
        [FieldOffset(24)] public float ColorG;
        [FieldOffset(28)] public float ColorB;
        [FieldOffset(32)] public float ColorA;
        [FieldOffset(36)] public float SizeX;
        [FieldOffset(40)] public float SizeY;
        [FieldOffset(44)] public float Reserved;
    }

    // Caller-owned copy in CPU simulation space. UUIDs use the same byte
    // order as NativeSignal.Id; the complete identity includes all fields.
    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 104)]
    public unsafe struct CpuTopologyNode
    {
        [FieldOffset(0)] public ulong Scope;
        [FieldOffset(8)] public fixed byte Owner[16];
        [FieldOffset(24)] public ulong Instance;
        [FieldOffset(32)] public ulong Generation;
        [FieldOffset(40)] public fixed byte System[16];
        [FieldOffset(56)] public ulong Particle;
        [FieldOffset(64)] public double PositionX;
        [FieldOffset(72)] public double PositionY;
        [FieldOffset(80)] public double PositionZ;
        [FieldOffset(88)] public ulong Group;
        [FieldOffset(96)] public long Order;

        public Guid OwnerId { get { fixed (byte* id = Owner) return ReadGuid(id); } }
        public Guid SystemId { get { fixed (byte* id = System) return ReadGuid(id); } }

        private static Guid ReadGuid(byte* id) => new Guid(
            id[0] << 24 | id[1] << 16 | id[2] << 8 | id[3],
            unchecked((short)(id[4] << 8 | id[5])), unchecked((short)(id[6] << 8 | id[7])),
            id[8], id[9], id[10], id[11], id[12], id[13], id[14], id[15]);
    }

    [StructLayout(LayoutKind.Explicit, Pack = 4, Size = 16)]
    public struct CpuTopologyJournalOptions
    {
        [FieldOffset(0)] public uint Version;
        [FieldOffset(4)] public uint EventCapacityPerSystem;
        [FieldOffset(8)] public uint MaxStreamsPerEpoch;
        [FieldOffset(12)] public uint Reserved;

        public static CpuTopologyJournalOptions Create(uint eventCapacityPerSystem, uint maxStreamsPerEpoch) =>
            new CpuTopologyJournalOptions { Version = 1, EventCapacityPerSystem = eventCapacityPerSystem,
                MaxStreamsPerEpoch = maxStreamsPerEpoch, Reserved = 0 };
    }

    // Kind: Birth=0, Death=1; position is simulation space and unused for Death.
    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 40)]
    public struct CpuTopologyLifecycleEvent
    {
        [FieldOffset(0)] public uint Kind;
        [FieldOffset(4)] public uint Reserved;
        [FieldOffset(8)] public ulong Particle;
        [FieldOffset(16)] public double PositionX;
        [FieldOffset(24)] public double PositionY;
        [FieldOffset(32)] public double PositionZ;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeCpuParticleTiming { public double Age, Life; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeCpuParticleMaterialValues
    {
        public NativeParticleFloat4 standard, color, custom0, custom1, custom2, custom3;
    }
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeParticleFloat4 { public float x, y, z, w; }

    // #112 Post Process (LiberaPostProcessEntry, 80 bytes): one Post Process Screen as seen by one camera.
    // values = the 16 parameters (deltas; 12-13 the blur centre in screen UV, top left origin), weight with the
    // distance and screen falloffs applied, mode 0 Blend / 1 Override.
    [StructLayout(LayoutKind.Sequential, Size = 80)]
    internal unsafe struct NativePostProcessEntry
    {
        public fixed float values[16];
        public float weight;
        public int priority;
        public uint mode;
        public uint reserved;
    }

    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 88)]
    public unsafe struct CpuParticleEvent
    {
        [FieldOffset(0)] private fixed byte systemId[16];
        [FieldOffset(16)] private fixed byte nodeId[16];
        [FieldOffset(32)] public ulong ParticleId;
        [FieldOffset(40)] public double Time;
        [FieldOffset(48)] public double X;
        [FieldOffset(56)] public double Y;
        [FieldOffset(64)] public double Z;
        [FieldOffset(72)] public double W;
        [FieldOffset(80)] public uint Kind;
        [FieldOffset(84)] public uint Width;

        public Guid SystemId { get { fixed (byte* id = systemId) return ReadGuid(id); } }
        public Guid NodeId { get { fixed (byte* id = nodeId) return ReadGuid(id); } }

        private static Guid ReadGuid(byte* id) => new Guid(
            id[0] << 24 | id[1] << 16 | id[2] << 8 | id[3],
            unchecked((short)(id[4] << 8 | id[5])), unchecked((short)(id[6] << 8 | id[7])),
            id[8], id[9], id[10], id[11], id[12], id[13], id[14], id[15]);
    }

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

    public sealed class GameIoEvent
    {
        public byte[] ContainerId { get; }
        public ulong InstanceId { get; }
        public uint PortIndex { get; }
        public string PortName { get; }
        public byte Kind { get; }
        public byte Width { get; }
        public bool IsColor { get; }
        public double[] Values { get; }

        internal GameIoEvent(byte[] containerId, ulong instanceId, uint portIndex,
            byte kind, byte width, bool isColor, double[] values, string portName = null)
        {
            ContainerId = containerId;
            InstanceId = instanceId;
            PortIndex = portIndex;
            PortName = portName;
            Kind = kind;
            Width = width;
            IsColor = isColor;
            Values = values;
        }
    }

    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 72)]
    internal unsafe struct NativeSpawnableHostEvent
    {
        [FieldOffset(0)] public uint Kind;
        [FieldOffset(4)] public uint Reserved;
        [FieldOffset(8)] public fixed byte ContainerId[16];
        [FieldOffset(24)] public ulong InstanceId;
        [FieldOffset(32)] public double Time;
        [FieldOffset(40)] public ulong Seed;
        [FieldOffset(48)] public fixed byte SignalNodeId[16];
        [FieldOffset(64)] public ulong ParentInstanceId;
    }

    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 160)]
    internal unsafe struct NativeGameIoEvent
    {
        [FieldOffset(0)] public fixed byte ContainerId[16];
        [FieldOffset(16)] public ulong InstanceId;
        [FieldOffset(24)] public uint PortIndex;
        [FieldOffset(28)] public byte Kind;
        [FieldOffset(29)] public byte Width;
        [FieldOffset(30)] public byte IsColor;
        [FieldOffset(31)] public byte Reserved;
        [FieldOffset(32)] public fixed double Values[16];
    }

    public static class NativeAbi
    {
        // Initialization-time contract test, never called by the frame loop.
        public static void ValidateLayout()
        {
            if (Marshal.SizeOf<NativeValue>() != 40 || Marshal.SizeOf<NativeLifetimeSample>() != 32 ||
                Marshal.OffsetOf<NativeLifetimeSample>(nameof(NativeLifetimeSample.Age)).ToInt32() != 0 ||
                Marshal.OffsetOf<NativeLifetimeSample>(nameof(NativeLifetimeSample.Remaining)).ToInt32() != 8 ||
                Marshal.OffsetOf<NativeLifetimeSample>(nameof(NativeLifetimeSample.NormalizedAge)).ToInt32() != 16 ||
                Marshal.OffsetOf<NativeLifetimeSample>(nameof(NativeLifetimeSample.Expired)).ToInt32() != 24 ||
                Marshal.OffsetOf<NativeLifetimeSample>(nameof(NativeLifetimeSample.Infinite)).ToInt32() != 28 ||
                Marshal.SizeOf<AtlasFrame>() != 20 ||
                Marshal.SizeOf<SpriteVertex>() != 36 ||
                Marshal.SizeOf<CpuParticleEvent>() != 88 ||
                Marshal.SizeOf<NativeCpuParticleSnapshot>() != 48 ||
                Marshal.SizeOf<CpuTopologyNode>() != 104 ||
                Marshal.SizeOf<CpuTopologyJournalOptions>() != 16 ||
                Marshal.OffsetOf<CpuTopologyJournalOptions>(nameof(CpuTopologyJournalOptions.EventCapacityPerSystem)).ToInt32() != 4 ||
                Marshal.OffsetOf<CpuTopologyJournalOptions>(nameof(CpuTopologyJournalOptions.MaxStreamsPerEpoch)).ToInt32() != 8 ||
                Marshal.OffsetOf<CpuTopologyJournalOptions>(nameof(CpuTopologyJournalOptions.Reserved)).ToInt32() != 12 ||
                Marshal.SizeOf<CpuTopologyLifecycleEvent>() != 40 ||
                Marshal.OffsetOf<CpuTopologyLifecycleEvent>(nameof(CpuTopologyLifecycleEvent.Particle)).ToInt32() != 8 ||
                Marshal.OffsetOf<CpuTopologyLifecycleEvent>(nameof(CpuTopologyLifecycleEvent.PositionX)).ToInt32() != 16 ||
                Marshal.OffsetOf<CpuTopologyLifecycleEvent>(nameof(CpuTopologyLifecycleEvent.PositionZ)).ToInt32() != 32 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.Scope)).ToInt32() != 0 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.Owner)).ToInt32() != 8 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.Instance)).ToInt32() != 24 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.Generation)).ToInt32() != 32 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.System)).ToInt32() != 40 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.Particle)).ToInt32() != 56 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.PositionX)).ToInt32() != 64 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.PositionY)).ToInt32() != 72 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.PositionZ)).ToInt32() != 80 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.Group)).ToInt32() != 88 ||
                Marshal.OffsetOf<CpuTopologyNode>(nameof(CpuTopologyNode.Order)).ToInt32() != 96 ||
                Marshal.SizeOf<NativeCpuParticleMaterialValues>() != 96 ||
                Marshal.OffsetOf<NativeCpuParticleMaterialValues>(nameof(NativeCpuParticleMaterialValues.custom0)).ToInt32() != 32 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.Id)).ToInt32() != 0 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.PositionX)).ToInt32() != 8 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.PositionY)).ToInt32() != 12 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.PositionZ)).ToInt32() != 16 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.ColorR)).ToInt32() != 20 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.ColorG)).ToInt32() != 24 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.ColorB)).ToInt32() != 28 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.ColorA)).ToInt32() != 32 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.SizeX)).ToInt32() != 36 ||
                Marshal.OffsetOf<NativeCpuParticleSnapshot>(nameof(NativeCpuParticleSnapshot.SizeY)).ToInt32() != 40 ||
                Marshal.OffsetOf<NativeValue>(nameof(NativeValue.X)).ToInt32() != 0 ||
                Marshal.OffsetOf<NativeValue>(nameof(NativeValue.Y)).ToInt32() != 8 ||
                Marshal.OffsetOf<NativeValue>(nameof(NativeValue.Z)).ToInt32() != 16 ||
                Marshal.OffsetOf<NativeValue>(nameof(NativeValue.W)).ToInt32() != 24 ||
                Marshal.OffsetOf<NativeValue>(nameof(NativeValue.ComponentCount)).ToInt32() != 32 ||
                Marshal.OffsetOf<NativeValue>(nameof(NativeValue.Reserved)).ToInt32() != 36 ||
                Marshal.OffsetOf<AtlasFrame>(nameof(AtlasFrame.FrameIndex)).ToInt32() != 0 ||
                Marshal.OffsetOf<AtlasFrame>(nameof(AtlasFrame.U)).ToInt32() != 4 ||
                Marshal.OffsetOf<AtlasFrame>(nameof(AtlasFrame.V)).ToInt32() != 8 ||
                Marshal.OffsetOf<AtlasFrame>(nameof(AtlasFrame.Width)).ToInt32() != 12 ||
                Marshal.OffsetOf<AtlasFrame>(nameof(AtlasFrame.Height)).ToInt32() != 16 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.X)).ToInt32() != 0 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.Y)).ToInt32() != 4 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.Z)).ToInt32() != 8 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.U)).ToInt32() != 12 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.V)).ToInt32() != 16 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.R)).ToInt32() != 20 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.G)).ToInt32() != 24 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.B)).ToInt32() != 28 ||
                Marshal.OffsetOf<SpriteVertex>(nameof(SpriteVertex.A)).ToInt32() != 32 ||
                Marshal.SizeOf<NativeSpawnableHostEvent>() != 72 ||
                Marshal.OffsetOf<NativeSpawnableHostEvent>(nameof(NativeSpawnableHostEvent.ParentInstanceId)).ToInt32() != 64 ||
                Marshal.OffsetOf<NativeSpawnableHostEvent>(nameof(NativeSpawnableHostEvent.ContainerId)).ToInt32() != 8 ||
                Marshal.OffsetOf<NativeSpawnableHostEvent>(nameof(NativeSpawnableHostEvent.InstanceId)).ToInt32() != 24 ||
                Marshal.OffsetOf<NativeSpawnableHostEvent>(nameof(NativeSpawnableHostEvent.Time)).ToInt32() != 32 ||
                Marshal.OffsetOf<NativeSpawnableHostEvent>(nameof(NativeSpawnableHostEvent.Seed)).ToInt32() != 40 ||
                Marshal.OffsetOf<NativeSpawnableHostEvent>(nameof(NativeSpawnableHostEvent.SignalNodeId)).ToInt32() != 48 ||
                Marshal.SizeOf<NativeGameIoEvent>() != 160 ||
                Marshal.OffsetOf<NativeGameIoEvent>(nameof(NativeGameIoEvent.Values)).ToInt32() != 32)
                throw new TypeLoadException("LiberaFx POD layout does not match the native C ABI.");
        }
    }

    internal static unsafe class Native
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern uint libera_abi_version();

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_sample_sprite_atlas(double frame, uint columns, uint rows, out AtlasFrame atlas);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_sample_sprite_composition(double elapsedSeconds, double fps, double durationFrames, uint loop, double* durations, uint frameCount, double* keys, uint keyCount, out uint frameIndex, double* pose);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_make_sprite_quad(in AtlasFrame atlas, float width, float height, SpriteVertex* vertices);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_create(byte* bytes, ulong count, uint maxActivePerTemplate, ulong memoryBudgetBytesPerTemplate, uint eventCapacity, uint instructionBudget, out ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_create_with_cpu_topology(byte* bytes, ulong count,
            uint maxActivePerTemplate, ulong memoryBudgetBytesPerTemplate, uint eventCapacity, uint instructionBudget,
            ref CpuTopologyJournalOptions journal, out ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_runtime_profile_parse(byte* text, uint length, out ulong profile, byte* error, uint errorCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_runtime_profile_release(ulong profile);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_runtime_profile_limit(ulong profile, uint limit, byte tier, out ulong value, out byte found);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_runtime_profile_default_tier(ulong profile, out byte tier, out byte found);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_drops(ulong host, ulong* spawns, ulong* events, ulong* signals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_release(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_advance(ulong host, double time, double frameDelta);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_quality(ulong host, byte availability, byte tier, byte source, ulong frameSerial);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_quality_tier(ulong host, out int tier);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_gpu_system_stopped(ulong host, byte* containerId, byte* systemId, out byte stopped);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_node_parameter(ulong host, byte* containerId, byte* nodeId, uint inputSlot, uint component, byte isInt32, int intValue, double floatValue);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_apply_parameter_delta(ulong host, byte* jsonUtf8, ulong length);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_dispatch_signal(ulong host, byte* nodeId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fire_game_signal(ulong host, byte* name);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fire_game_signal_value(ulong host, byte* name, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_instance_target(ulong host, byte* container, ulong instance, out ulong generation);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_instance_property(ulong host, ulong generation, byte* container, ulong instance, byte* name, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_get_instance_property(ulong host, ulong generation, byte* container, ulong instance, byte* name, double* values, out uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fire_instance_signal(ulong host, ulong generation, byte* container, ulong instance, byte* name);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fire_instance_signal_value(ulong host, ulong generation, byte* container, ulong instance, byte* name, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_instance_game_io_port_name(ulong host, byte* container, uint index, byte* destination, ulong capacity, out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_game_property(ulong host, byte* name, double* values, uint width);
        // #144 stage 5: values is a 3x4 (12 doubles, row-major, translation at 3, 7, 11); 16 lanes are also read as 12.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_owner_matrix(ulong host, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_coordinate_convert(ref CoordinateBasis basis, uint kind, uint toHost, double[] source, uint width, [Out] double[] destination);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_coordinate_basis(ulong host, ref CoordinateBasis basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_time_scale(ulong host, double ratio);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_signal_values_per_frame(ulong host, uint limit);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_signal_values_per_frame(ulong host, out uint limit);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_seed(ulong host, uint seed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_instance_seed(ulong host, out uint seed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_point_set_mesh_identities(ulong host, byte* buffer, uint capacity, out uint bytes, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh(ulong host, byte* identity, float* vertices, uint vertexCount, uint* indices, uint indexCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_point_set_texture_identities(ulong host, byte* buffer, uint capacity, out uint bytes, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_texture(ulong host, byte* identity, uint width, uint height, byte* rgba, uint srgb);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_point_set_curve_slots(ulong host, byte* buffer, uint capacity, uint* maxima, uint maximaCapacity, out uint bytes, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_curve(ulong host, byte* slot, uint index, uint type, uint closed, float* knots, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_point_set_point_slots(ulong host, byte* buffer, uint capacity, out uint bytes, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_points(ulong host, byte* slot, float* vertices, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_point_set_skinned_mesh_identities(ulong host, byte* buffer, uint capacity, out uint bytes, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_morphs(ulong host, byte* identity, float* deltas, uint vertexCount, uint morphCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_morph_weights(ulong host, byte* identity, float* weights, uint morphCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_sections(ulong host, byte* identity, uint* first, uint sectionCount, byte* names, uint namesBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_skin(ulong host, byte* identity, ushort* bones, float* weights, uint vertexCount, uint boneCount, byte* boneNames, uint boneNamesBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_mesh_pose(ulong host, byte* identity, float* matrices, uint boneCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_time_snapshot(ulong host, out EffectTimeSnapshot snapshot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fixed_step_info(ulong host, out FixedStepInfo info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fixed_step_time(ulong host, uint step, out double time);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_render_interpolation(ulong host, int on);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_render_interpolation(ulong host, out int on);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_render_blend(ulong host, out double blend);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_watch_fixed_step_value(ulong host, byte* nodeId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fixed_step_value(ulong host, byte* containerId, ulong instance, byte* nodeId, uint step, out NativeValue value);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_game_spatial_property(ulong host, byte* name, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_request_natural_end(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_stop(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_force_terminate(ulong host, uint scopeKind, byte* containerId, ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_notify_end_request(ulong host, uint scopeKind, byte* containerId, ulong instance, byte* userSignalNodeId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_root_value(ulong host, byte* nodeId, out NativeValue value);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_count(ulong host, byte* systemId, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_at(ulong host, byte* systemId, uint index, out NativeCpuParticleSnapshot particle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_pop_event(ulong host, out CpuParticleEvent particleEvent, out uint hasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_count(ulong host, byte* containerId, ulong instance, byte* systemId, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_at(ulong host, byte* containerId, ulong instance, byte* systemId, uint index, out NativeCpuParticleSnapshot particle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_timing(ulong host, byte* containerId, ulong instance, byte* systemId, uint index, out double age, out double life);
        // #135 visibility skip (LbInteropDrawVisibility.h, LiberaFxDrawVisibility).
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_draw_visibility_create(out ulong tracker);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_draw_visibility_release(ulong tracker);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_draw_visibility_update(ulong tracker, ulong draw, byte seenLastFrame, out byte build);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_draw_visibility_set_enabled(ulong tracker, byte enabled);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_draw_visibility_mark_off(ulong tracker, ulong draw);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_draw_visibility_counters(ulong tracker, ulong draw, out NativeDrawVisibilityCounters counters);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_draw_visibility_totals(ulong tracker, out NativeDrawVisibilityCounters counters);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_create(byte* bytes, ulong size, out IntPtr graph);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_destroy(IntPtr graph);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_info(IntPtr graph, out uint stride, out uint outputCount, out uint customSlotCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_output(IntPtr graph, uint index, out NativeRenderGraphOutput output);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_set_view(IntPtr graph, double* cameraToWorld, double* projection);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_set_context(IntPtr graph, double* drawMatrix, double drawScale);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_set_quality(IntPtr graph, byte availability, byte tier, byte source, ulong frameSerial);
        // #249 LOD Fade (fade, progress, direction, 0) and whether the graph reads it.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_set_lod_fade(IntPtr graph, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_reads_lod_fade(IntPtr graph, out byte reads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_evaluate(IntPtr graph, NativeRenderParticle* particles, ulong count,
            double* custom, ulong customStride, double* output);
        // #168 the draw order of evaluated particles (liberafx/LbParticleSort.h).
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_particle_sort(uint mode, uint method, uint resolution, double* cameraToWorld,
            double* outputs, ulong stride, ulong positionOffset, NativeRenderParticle* particles, ulong count, float* keys,
            uint* work, uint* order);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern ulong libera_particle_sort_work_words(uint mode, uint method, uint resolution, ulong count);
        // #226 the per-frame plan of a GPU renderer's Cells / Buckets sort (528 words).
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_particle_sort_plan(uint mode, uint method, uint resolution, double* cameraToWorld,
            double* boxCentre, double* boxExtent, uint* plan);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_render(ulong host, byte* containerId, ulong instance,
            byte* systemId, uint first, NativeRenderParticle* particles, uint capacity, out uint written, double* custom, uint customStride);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_field_read(ulong host, byte* containerId, ulong instance, uint field, uint first, NativeCpuParticleSnapshot* output, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_world_field_gpu_data(ulong host, byte* containerId, ulong instance, uint* output, uint capacity, out uint words);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_world_field_set_consumer_matrix(uint* words, uint wordCount, double* matrix);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_field_source(ulong host, uint source, IntPtr* tags, uint tagCount, double* points, ulong* ids, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_field_source_draw_matrix(ulong host, uint source, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_gpu_field_source_collected(ulong host, uint source, out uint collected);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_fluid_field_source(ulong host, uint source, IntPtr* tags, uint tagCount,
            double* domainToEffect, double* boxMin, double* boxSize, uint* dims, float* cells);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fluid_field_source_collected(ulong host, uint source, out uint collected);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_particle_field_source(ulong host, uint source, uint field, uint* dims, uint* cells);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_particle_field_source_collected(ulong host, uint source, out uint collected);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_gpu_point_set_read_back(ulong host, byte* containerId, ulong instance, uint set, out uint wanted);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_point_set(ulong host, byte* containerId, ulong instance, uint set, uint* words, ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_point_set_reference_particles(void* particles, uint slots, uint points, uint events, uint* output, ulong capacity, out ulong words);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_gpu_point_set_reference_topology(float* points, uint built, uint pointCapacity, uint* segments,
            uint segmentCount, uint pointLimit, uint primitiveLimit, uint* output, ulong capacity, out ulong words);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_post_process_entries(ulong host, double* cameraToWorld, double* projection,
            NativePostProcessEntry* entries, uint capacity, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_post_process_merge(NativePostProcessEntry* entries, uint count, float* block, out uint active);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read(ulong host, byte* containerId, ulong instance, byte* systemId, uint first, NativeCpuParticleSnapshot* snapshots, NativeCpuParticleTiming* timings, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_topology_snapshot(ulong host, ulong generation,
            byte* containerId, ulong instance, byte* systemId, CpuTopologyNode* nodes,
            uint capacity, void* scratch, ulong scratchBytes, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_topology_capture(ulong host, ulong generation,
            byte* containerId, ulong instance, byte* systemId, CpuTopologyLifecycleEvent* events, uint eventCapacity,
            void* eventScratch, ulong eventScratchBytes, out uint eventCount, CpuTopologyNode* nodes,
            uint nodeCapacity, void* nodeScratch, ulong nodeScratchBytes, out uint nodeCount,
            out ulong epoch, out ulong token);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_topology_commit(ulong host, ulong generation,
            byte* containerId, ulong instance, byte* systemId, ulong token);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_topology_abort(ulong host, ulong generation,
            byte* containerId, ulong instance, byte* systemId, ulong token);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_topology_validate(ulong host, ulong generation,
            byte* containerId, ulong instance, byte* systemId, ulong epoch);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material(ulong host, byte* containerId, ulong instance, byte* systemId, uint first, NativeCpuParticleMaterialValues* values, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material_mapped(ulong host, byte* containerId, ulong instance, byte* systemId, uint first, uint* customSlots, NativeCpuParticleMaterialValues* values, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_particle_custom_texture_layout(ulong particles, uint channels, uint maxDimension, out uint width, out uint height, out ulong floats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material_custom(ulong host, byte* containerId, ulong instance, byte* systemId, uint first, uint* slots, uint slotCount, float* values, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_pop_event(ulong host, byte* containerId, ulong instance, out CpuParticleEvent particleEvent, out uint hasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_child_value(ulong host, byte* containerId, ulong instance, byte* nodeId, out NativeValue value);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_next_event(ulong host, out NativeSpawnableHostEvent value, out uint hasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_next_game_io_event(ulong host, out NativeGameIoEvent value, out uint hasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_game_io_port_name(ulong host, uint index, byte* destination, ulong capacity, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_active_count(ulong host, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_root_finished(ulong host, out uint finished);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scope_emission_end(ulong host, uint scopeKind,
            byte* containerId, ulong instance, out double endTime);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_template_count(ulong host, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_template_id(ulong host, ulong index, byte* containerId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_template_payload(ulong host, byte* containerId, SpawnableTemplatePayloadKind kind, byte* destination, ulong capacity, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_root_payload(ulong host, SpawnableTemplatePayloadKind kind, byte* destination, ulong capacity, out ulong count);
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

    // LiberaDrawVisibilityCounters (#135): 24 bytes.
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeDrawVisibilityCounters
    {
        public ulong built;
        public ulong skipped;
        public uint unseenFrames;
        public uint state;
    }
}
