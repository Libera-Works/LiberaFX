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

    // #526 (LiberaPostProcessModule, 48 bytes): what one effect asks of one module, as one camera sees it; or all of them merged.
    [StructLayout(LayoutKind.Sequential, Size = 48)]
    internal unsafe struct NativePostProcessModule
    {
        public uint module;
        public int priority;
        public uint mode;
        public float weight;
        public fixed float values[8];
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

    // What needs Unity is in LiberaFxGameIoEvent.Unity.cs: LiberaFx.InteropTests compiles this file without it.
    public sealed partial class LiberaFxGameIoEvent
    {
        public byte[] ContainerId { get; }
        public ulong InstanceId { get; }
        public uint PortIndex { get; }
        public string Name { get; }
        public byte Kind { get; }
        public byte Width { get; }
        public bool IsColor { get; }
        public double[] Values { get; }
        /// <summary>#290: where an Output Signal was sent, in Unity world coordinates: its Position pin, else the instance of
        /// the Spawnable Group it came from, else the effect's place. Zero for a property.</summary>
        public double[] Position { get; }

        internal readonly NativeGameIoEvent Native;

        internal LiberaFxGameIoEvent(byte[] containerId, ulong instanceId, uint portIndex,
            byte kind, byte width, bool isColor, double[] values, string portName, double[] position, NativeGameIoEvent native)
        {
            Native = native;
            ContainerId = containerId;
            InstanceId = instanceId;
            PortIndex = portIndex;
            Name = portName;
            Kind = kind;
            Width = width;
            IsColor = isColor;
            Values = values;
            Position = position;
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

    [StructLayout(LayoutKind.Explicit, Pack = 8, Size = 208)]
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
        [FieldOffset(160)] public fixed double Position[3];
        [FieldOffset(184)] public uint Properties;
        [FieldOffset(192)] public ulong EffectId;
        [FieldOffset(200)] public ulong InstanceNumber;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGlobalSignal
    {
        internal uint structSize, width;
        internal fixed byte id[16];
        internal ulong host;
        internal double effectTime;
        internal fixed double values[16];
        internal fixed double position[3];
        internal uint properties, reserved;
        internal ulong effectId, instanceNumber;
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
                Marshal.SizeOf<NativeCpuParticleSnapshot>() != 48 ||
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
                Marshal.SizeOf<NativeGameIoEvent>() != 208 ||
                Marshal.OffsetOf<NativeGameIoEvent>(nameof(NativeGameIoEvent.Values)).ToInt32() != 32 ||
                Marshal.OffsetOf<NativeGameIoEvent>(nameof(NativeGameIoEvent.Position)).ToInt32() != 160 ||
                Marshal.OffsetOf<NativeGameIoEvent>(nameof(NativeGameIoEvent.Properties)).ToInt32() != 184 ||
                Marshal.SizeOf<NativeGlobalSignal>() != 216 ||
                Marshal.OffsetOf<NativeGlobalSignal>(nameof(NativeGlobalSignal.values)).ToInt32() != 40)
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
        internal static extern NativeResult libera_make_sprite_quad(in AtlasFrame atlas, float width, float height, SpriteVertex* vertices);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_create(byte* bytes, ulong count, uint maxActivePerTemplate, ulong memoryBudgetBytesPerTemplate, uint eventCapacity, uint instructionBudget, out ulong host);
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
        internal static extern NativeResult libera_spawnable_host_advance_by(ulong host, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_quality(ulong host, byte availability, byte tier, byte source, ulong frameSerial);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_quality_tier(ulong host, out int tier);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_renderer(ulong host, byte* rendererId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_feature_level(ulong host, out uint level);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_renderer_warning(ulong host, byte* destination, ulong capacity, out ulong count);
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
        // values: 16 doubles.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_get_game_property(ulong host, byte* name, double* values, out uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_clear_game_property(ulong host, byte* name);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_start_game_property(ulong host, byte* name, double* values, uint width);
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
        internal static extern NativeResult libera_spawnable_host_set_truly_random_seed(ulong host, uint seed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_system_seed(ulong host, byte[] systemId, uint instanceSeed, out uint seed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_instance_seed(ulong host, out uint seed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_point_set_mesh_identities(ulong host, byte* buffer, uint capacity, out uint bytes, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_point_set_message(ulong host, byte* buffer, uint capacity, out uint bytes);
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
        internal static extern NativeResult libera_spawnable_host_point_set_bone_slots(ulong host, byte* buffer, uint capacity, out uint bytes, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_points(ulong host, byte* slot, float* vertices, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_bones(ulong host, byte* slot, byte* list, byte* names, uint namesBytes, uint* bones, out uint count, byte* message, uint messageCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_point_set_bone_pose(ulong host, byte* slot, float* matrices, uint count, float* bones, float* rest);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_point_set_bone_turns(ulong host, byte* slot, out uint wanted);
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
        internal static extern NativeResult libera_spawnable_host_gpu_birth_spread(ulong host, byte* containerId, ulong instance, byte* systemId, uint step, float* rows, out int spread);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_game_spatial_property(ulong host, byte* name, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_finish(ulong host, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_finish_state(ulong host, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_stop(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_force_terminate(ulong host, uint scopeKind, byte* containerId, ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scope_age(ulong host, uint scopeKind, byte* containerId, ulong instance, out double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_notify_end_request(ulong host, uint scopeKind, byte* containerId, ulong instance, byte* userSignalNodeId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_root_value(ulong host, byte* nodeId, out NativeValue value);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_count(ulong host, byte* systemId, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_cpu_particle_at(ulong host, byte* systemId, uint index, out NativeCpuParticleSnapshot particle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_count(ulong host, byte* containerId, ulong instance, byte* systemId, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_at(ulong host, byte* containerId, ulong instance, byte* systemId, uint index, out NativeCpuParticleSnapshot particle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_timing(ulong host, byte* containerId, ulong instance, byte* systemId, uint index, out double age, out double life);
        // #135 visibility skip (Renderer.h, LiberaFxDrawVisibility).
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
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_set_finish_state(IntPtr graph, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_reads_time(IntPtr graph, out uint readsTime);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_set_time(IntPtr graph, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_render_graph_evaluate(IntPtr graph, NativeRenderParticle* particles, ulong count,
            double* custom, ulong customStride, double* output);
        // #168 the draw order of evaluated particles (liberafx/engine/Particles/LbParticleSort.h).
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
        internal static extern NativeResult libera_spawnable_host_surface_rows(ulong host, byte* containerId, ulong instance, uint set, ulong known, float* output, uint capacity, out ulong revision, out uint points, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_world_field_gpu_data(ulong host, byte* containerId, ulong instance, uint* output, uint capacity, out uint words);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_world_field_set_consumer_matrix(uint* words, uint wordCount, double* matrix);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_field_source(ulong host, uint source, IntPtr* tags, uint tagCount, double* points, ulong* ids, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_gpu_field_source_draw_matrix(ulong host, uint source, double* values);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_field_source_scope(ulong host, uint kind, uint source, byte* containerId, ulong instance);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_field_origin(ulong host, byte* containerId, ulong instance, double* origin);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_gpu_field_source_collected(ulong host, uint source, out uint collected);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_fluid_field_source(ulong host, uint source, IntPtr* tags, uint tagCount,
            double* domainToEffect, double* boxMin, double* boxSize, uint* dims, float* cells);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_fluid_field_source_readers(ulong host, uint source, out uint readers);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_fluid_grid(ulong host, uint source, uint* dims, out uint grid);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_world_field_fluid_grids(uint* words, uint wordCount, NativeFluidGrid* grids, uint capacity,
            out uint outCount, out uint blockWords);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_world_field_place_fluid_grid(uint* words, uint wordCount, uint index, double* domainToEffect,
            double* boxMin, double* boxSize, uint* dims);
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
        internal static extern NativeResult libera_spawnable_host_post_process_modules(ulong host, double* cameraToWorld, double* projection,
            NativePostProcessModule* entries, uint capacity, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_post_process_merge_modules(NativePostProcessModule* entries, uint count, float* weights, uint weightCount,
            NativePostProcessModule* merged, uint capacity, out uint mergedCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read(ulong host, byte* containerId, ulong instance, byte* systemId, uint first, NativeCpuParticleSnapshot* snapshots, NativeCpuParticleTiming* timings, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material(ulong host, byte* containerId, ulong instance, byte* systemId, uint first, NativeCpuParticleMaterialValues* values, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material_mapped(ulong host, byte* containerId, ulong instance, byte* systemId, uint first, uint* customSlots, NativeCpuParticleMaterialValues* values, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_particle_custom_texture_layout(ulong particles, uint channels, uint maxDimension, out uint width, out uint height, out ulong floats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_scoped_cpu_particle_read_material_custom(ulong host, byte* containerId, ulong instance, byte* systemId, uint first, uint* slots, uint slotCount, float* values, uint capacity, out uint written);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_child_value(ulong host, byte* containerId, ulong instance, byte* nodeId, out NativeValue value);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_next_event(ulong host, out NativeSpawnableHostEvent value, out uint hasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_next_game_io_event(ulong host, out NativeGameIoEvent value, out uint hasEvent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_game_io_event_property(ulong host, NativeGameIoEvent* item, byte* name, double* values, out uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_output_signal_names(ulong host, byte* destination, ulong capacity, out ulong count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_copy_no_graphics_warning(ulong host, byte* destination, ulong capacity, out ulong count);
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
