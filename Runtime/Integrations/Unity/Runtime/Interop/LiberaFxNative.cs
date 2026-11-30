using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;


namespace LiberaFx.Unity
{
    // Static ABI helpers plus the package-backed Spawnable host wrapper.
    public sealed unsafe partial class NativeInstance
    {
        private NativeInstance() { }

        public partial class NativeSpawnableHostBase : IDisposable
            {
                private static readonly UTF8Encoding StrictUtf8 = new UTF8Encoding(false, true);
                private ulong handle;
                internal ulong RuntimeHandle => Alive;
                private Action returnedToPool;
                public bool UsesPreparedStorage => returnedToPool != null;
                internal NativeSpawnableHostBase(ulong preparedHandle, Action returned = null)
                {
                    if (preparedHandle == 0) throw new ArgumentException("Empty prepared host handle.");
                    handle = preparedHandle;
                    returnedToPool = returned;
                }
                private readonly Dictionary<uint, string> gameIoPortNames = new Dictionary<uint, string>();
                public NativeSpawnableHostBase(byte[] compiledPackage, uint maxActivePerTemplate = 32,
                    ulong memoryBudgetBytesPerTemplate = 4 * 1024 * 1024, uint eventCapacity = 128,
                    uint instructionBudget = 10000)
                {
                    if (compiledPackage == null) throw new ArgumentNullException(nameof(compiledPackage));
                    NativeAbi.ValidateLayout();
                    if (Native.libra_abi_version() != 1) throw new NotSupportedException("LiberaFx ABI version mismatch.");
                    fixed (byte* bytes = compiledPackage)
                    {
                        NativeInstance.Check(Native.libra_spawnable_host_create(bytes,
                            (ulong)compiledPackage.LongLength, maxActivePerTemplate,
                            memoryBudgetBytesPerTemplate, eventCapacity, instructionBudget, out handle));
                    }
                }

                private ulong Alive
                {
                    get
                    {
                        if (handle == 0) throw new ObjectDisposedException(nameof(NativeSpawnableHostBase));
                        return handle;
                    }
                }

                public NativeResult Advance(double time, double frameDelta) =>
                    Native.libra_spawnable_host_advance(Alive, time, frameDelta);

                public NativeResult SetHostQuality(HostQualitySnapshot snapshot) =>
                    Native.libra_spawnable_host_set_quality(Alive, (byte)snapshot.Availability,
                        (byte)snapshot.Tier, (byte)snapshot.Source, snapshot.FrameSerial);

                public NativeResult DispatchSignal(string nodeGuid)
                {
                    var id = new NativeSignal(nodeGuid).Id;
                    fixed (byte* pointer = id)
                        return Native.libra_spawnable_host_dispatch_signal(Alive, pointer);
                }

                public NativeResult SetNodeParameter(string containerGuid, string nodeGuid,
                    uint inputSlot, uint component, bool isInt32, int intValue, double floatValue)
                {
                    var cid = string.IsNullOrEmpty(containerGuid)
                        ? new byte[16]
                        : new NativeSignal(containerGuid).Id;
                    var nid = new NativeSignal(nodeGuid).Id;
                    fixed (byte* cPtr = cid)
                    fixed (byte* nPtr = nid)
                        return Native.libra_spawnable_host_set_node_parameter(
                            Alive, cPtr, nPtr, inputSlot, component,
                            isInt32 ? (byte)1 : (byte)0, intValue, floatValue);
                }

                public NativeResult ApplyParameterDelta(byte[] jsonUtf8)
                {
                    if (jsonUtf8 == null || jsonUtf8.Length == 0) return NativeResult.InvalidArgument;
                    fixed (byte* ptr = jsonUtf8)
                        return Native.libra_spawnable_host_apply_parameter_delta(
                            Alive, ptr, (ulong)jsonUtf8.Length);
                }

                public NativeResult FireGameSignal(string name)
                {
                    if (name == null) return NativeResult.InvalidArgument;
                    var bytes = System.Text.Encoding.UTF8.GetBytes(name + "\0");
                    fixed (byte* pointer = bytes)
                        return Native.libra_spawnable_host_fire_game_signal(Alive, pointer);
                }

                public NativeResult SetGameProperty(string name, double[] values)
                {
                    if (name == null || values == null) return NativeResult.InvalidArgument;
                    var bytes = System.Text.Encoding.UTF8.GetBytes(name + "\0");
                    fixed (byte* pointer = bytes)
                    fixed (double* lanes = values)
                        return Native.libra_spawnable_host_set_game_property(Alive, pointer, lanes, (uint)values.Length);
                }

                public NativeResult SetOwnerMatrix(double[] values)
                {
                    if (values == null || values.Length != 16) return NativeResult.InvalidArgument;
                    fixed (double* lanes = values)
                        return Native.libra_spawnable_host_set_owner_matrix(Alive, lanes);
                }

                public NativeResult SetGameProperty(string name, bool value) =>
                    SetGameProperty(name, new double[] { value ? 1 : 0 });

                public CoordinateBasis CoordinateBasis { get; private set; } = CoordinateBasis.Unity;
                public NativeResult SetCoordinateBasis(CoordinateBasis basis)
                {
                    var result = Native.libra_spawnable_host_set_coordinate_basis(Alive, ref basis);
                    if (result == NativeResult.Ok) CoordinateBasis = basis;
                    return result;
                }
                public NativeResult SetTimeScale(double ratio) => Native.libra_spawnable_host_set_time_scale(Alive, ratio);
                public NativeResult GetTimeSnapshot(out EffectTimeSnapshot snapshot) => Native.libra_spawnable_host_time_snapshot(Alive, out snapshot);

                public NativeResult SetGameSpatialProperty(string name, SpatialValueKind kind, double[] values)
                {
                    if (name == null || values == null) return NativeResult.InvalidArgument;
                    var bytes = System.Text.Encoding.UTF8.GetBytes(name + "\0");
                    fixed (byte* pointer = bytes)
                    fixed (double* lanes = values)
                        return Native.libra_spawnable_host_set_game_spatial_property(Alive, pointer, (uint)kind, lanes, (uint)values.Length);
                }

                public NativeResult GetInstanceTarget(byte[] container, ulong instance, out ulong generation)
                {
                    generation = 0;
                    if (container == null || container.Length != 16 || instance == 0) return NativeResult.InvalidArgument;
                    fixed (byte* id = container)
                        return Native.libra_spawnable_host_instance_target(Alive, id, instance, out generation);
                }

                public NativeResult SetInstanceProperty(ulong generation, byte[] container, ulong instance,
                    string name, double[] values)
                {
                    if (container == null || container.Length != 16 || name == null ||
                        name.IndexOf('\0') >= 0 || values == null) return NativeResult.InvalidArgument;
                    var utf8 = StrictUtf8.GetBytes(name + "\0");
                    fixed (byte* id = container)
                    fixed (byte* key = utf8)
                    fixed (double* lanes = values)
                        return Native.libra_spawnable_host_set_instance_property(
                            Alive, generation, id, instance, key, lanes, (uint)values.Length);
                }

                public NativeResult GetInstanceProperty(ulong generation, byte[] container, ulong instance,
                    string name, out double[] values)
                {
                    values = null;
                    if (container == null || container.Length != 16 || name == null ||
                        name.IndexOf('\0') >= 0) return NativeResult.InvalidArgument;
                    var utf8 = StrictUtf8.GetBytes(name + "\0");
                    var lanes = new double[16];
                    NativeResult result;
                    uint width;
                    fixed (byte* id = container)
                    fixed (byte* key = utf8)
                    fixed (double* output = lanes)
                        result = Native.libra_spawnable_host_get_instance_property(
                            Alive, generation, id, instance, key, output, out width);
                    if (result != NativeResult.Ok) return result;
                    if (width > 16) return NativeResult.InvalidBinary;
                    values = new double[width];
                    Array.Copy(lanes, values, (int)width);
                    return NativeResult.Ok;
                }

                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, string name)
                {
                    if (container == null || container.Length != 16 || name == null ||
                        name.IndexOf('\0') >= 0) return NativeResult.InvalidArgument;
                    var utf8 = StrictUtf8.GetBytes(name + "\0");
                    fixed (byte* id = container)
                    fixed (byte* key = utf8)
                        return Native.libra_spawnable_host_fire_instance_signal(Alive, generation, id, instance, key);
                }

                public NativeResult GetInstanceGameIoPortName(byte[] container, uint index, out string name)
                {
                    name = null;
                    if (container == null || container.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* id = container)
                    {
                        var result = Native.libra_spawnable_host_copy_instance_game_io_port_name(
                            Alive, id, index, null, 0, out var length);
                        if (result != NativeResult.Ok) return result;
                        if (length > 128) return NativeResult.InvalidBinary;
                        var bytes = new byte[(int)length];
                        fixed (byte* destination = bytes)
                            result = Native.libra_spawnable_host_copy_instance_game_io_port_name(
                                Alive, id, index, destination, length, out length);
                        if (result == NativeResult.Ok) name = StrictUtf8.GetString(bytes);
                        return result;
                    }
                }

                public NativeResult RequestNaturalEnd() => Native.libra_spawnable_host_request_natural_end(Alive);
                public NativeResult Stop() => Native.libra_spawnable_host_stop(Alive);

                // Owner-thread only; native returns Busy on another thread.
                public NativeResult ForceTerminate() =>
                    Native.libra_spawnable_host_force_terminate(Alive, 0, null, 0);

                public NativeResult ForceTerminateChild(byte[] containerId, ulong instance)
                {
                    if (containerId == null || containerId.Length != 16 || instance == 0)
                        return NativeResult.InvalidArgument;
                    fixed (byte* container = containerId)
                        return Native.libra_spawnable_host_force_terminate(Alive, 1, container, instance);
                }

                public NativeResult NotifyEndRequest(string userSignalNodeGuid)
                {
                    if (!Guid.TryParse(userSignalNodeGuid, out var guid) || guid == Guid.Empty)
                        return NativeResult.InvalidArgument;
                    var id = new NativeSignal(userSignalNodeGuid).Id;
                    fixed (byte* node = id)
                        return Native.libra_spawnable_host_notify_end_request(Alive, 0, null, 0, node);
                }

                public NativeResult NotifyChildEndRequest(byte[] containerId, ulong instance,
                    string userSignalNodeGuid)
                {
                    if (containerId == null || containerId.Length != 16 || instance == 0 ||
                        !Guid.TryParse(userSignalNodeGuid, out var guid) || guid == Guid.Empty)
                        return NativeResult.InvalidArgument;
                    var id = new NativeSignal(userSignalNodeGuid).Id;
                    fixed (byte* container = containerId)
                    fixed (byte* node = id)
                        return Native.libra_spawnable_host_notify_end_request(Alive, 1, container, instance, node);
                }

                public NativeResult ReadRootValue(string nodeGuid, out NativeValue value)
                    => ReadRootValue(new NativeSignal(nodeGuid).Id, out value);

                internal NativeResult ReadRootValue(byte[] id, out NativeValue value)
                {
                    fixed (byte* pointer = id)
                        return Native.libra_spawnable_host_root_value(Alive, pointer, out value);
                }

                internal NativeResult CpuParticleCount(byte[] systemId, out uint count)
                {
                    count = 0;
                    if (systemId == null || systemId.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* pointer = systemId)
                        return Native.libra_spawnable_host_cpu_particle_count(Alive, pointer, out count);
                }

                private static readonly byte[] CpuRootScopeContainer = new byte[16];
                internal NativeResult CpuParticleReadMaterial(byte[] containerId, ulong instance, byte[] systemId, uint first,
                    NativeCpuParticleMaterialValues[] values, out uint written, uint[] customSlots = null)
                {
                    written = 0;
                    var scope = containerId ?? CpuRootScopeContainer;
                    if (scope.Length != 16 || systemId == null || systemId.Length != 16 || values == null ||
                        values.Length < 1 || values.Length > 256 || customSlots != null && customSlots.Length < 16)
                        return NativeResult.InvalidArgument;
                    fixed (byte* container = scope)
                    fixed (byte* system = systemId)
                    fixed (NativeCpuParticleMaterialValues* batch = values)
                    fixed (uint* slots = customSlots)
                        return slots == null
                            ? Native.libra_spawnable_host_scoped_cpu_particle_read_material(Alive, container, instance, system, first, batch, (uint)values.Length, out written)
                            : Native.libra_spawnable_host_scoped_cpu_particle_read_material_mapped(Alive, container, instance, system, first, slots, batch, (uint)values.Length, out written);
                }
                internal NativeResult CpuParticleReadMaterialCustom(byte[] containerId, ulong instance, byte[] systemId, uint first,
                    uint[] slots, float[] values, out uint written)
                {
                    written = 0;
                    var scope = containerId ?? CpuRootScopeContainer;
                    if (scope.Length != 16 || systemId == null || systemId.Length != 16 || slots == null || slots.Length == 0 ||
                        values == null || values.Length % slots.Length != 0 || values.Length / slots.Length is < 1 or > 256)
                        return NativeResult.InvalidArgument;
                    fixed (byte* container = scope)
                    fixed (byte* system = systemId)
                    fixed (uint* sources = slots)
                    fixed (float* output = values)
                        return Native.libra_spawnable_host_scoped_cpu_particle_read_material_custom(Alive, container, instance, system, first,
                            sources, (uint)slots.Length, output, (uint)(values.Length / slots.Length), out written);
                }
                internal NativeResult CpuParticleRead(byte[] containerId, ulong instance, byte[] systemId, uint first,
                    NativeCpuParticleSnapshot[] snapshots, NativeCpuParticleTiming[] timings, out uint written)
                {
                    written=0;
                    var scope=containerId ?? CpuRootScopeContainer;
                    if (scope.Length!=16 || systemId==null || systemId.Length!=16 || snapshots==null ||
                        snapshots.Length<1 || snapshots.Length>256 || timings!=null && timings.Length<snapshots.Length)
                        return NativeResult.InvalidArgument;
                    fixed(byte* container=scope)
                    fixed(byte* system=systemId)
                    fixed(NativeCpuParticleSnapshot* particles=snapshots)
                    fixed(NativeCpuParticleTiming* clocks=timings)
                        return Native.libra_spawnable_host_scoped_cpu_particle_read(Alive,container,instance,system,first,
                            particles,clocks,(uint)snapshots.Length,out written);
                }
                internal NativeResult CpuParticleTiming(byte[] containerId, ulong instance, byte[] systemId,
                    uint index, out double age, out double life)
                {
                    age = life = 0;
                    var containerBytes = containerId ?? CpuRootScopeContainer;
                    if (containerBytes.Length != 16 || systemId == null || systemId.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* container = containerBytes)
                    fixed (byte* system = systemId)
                        return Native.libra_spawnable_host_scoped_cpu_particle_timing(Alive, container, instance, system, index, out age, out life);
                }

                internal NativeResult CpuParticleAt(byte[] systemId, uint index,
                    out NativeCpuParticleSnapshot particle)
                {
                    particle = default;
                    if (systemId == null || systemId.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* pointer = systemId)
                        return Native.libra_spawnable_host_cpu_particle_at(Alive, pointer, index, out particle);
                }

                public NativeResult PopCpuParticleEvent(out CpuParticleEvent particleEvent, out bool hasEvent)
                {
                    var result = Native.libra_spawnable_host_cpu_particle_pop_event(
                        Alive, out particleEvent, out var available);
                    hasEvent = result == NativeResult.Ok && available != 0;
                    return result;
                }

                internal NativeResult CpuParticleCount(byte[] containerId, ulong instance,
                    byte[] systemId, out uint count)
                {
                    if (containerId == null && instance == 0)
                    {
                        return CpuParticleCount(systemId, out count);
                    }
                    count = 0;
                    if (containerId == null || containerId.Length != 16 || instance == 0 ||
                        systemId == null || systemId.Length != 16)
                    {
                        return NativeResult.InvalidArgument;
                    }
                    fixed (byte* container = containerId)
                    fixed (byte* system = systemId)
                    {
                        return Native.libra_spawnable_host_scoped_cpu_particle_count(
                            Alive, container, instance, system, out count);
                    }
                }

                internal NativeResult CpuParticleAt(byte[] containerId, ulong instance,
                    byte[] systemId, uint index, out NativeCpuParticleSnapshot particle)
                {
                    if (containerId == null && instance == 0)
                    {
                        return CpuParticleAt(systemId, index, out particle);
                    }
                    particle = default;
                    if (containerId == null || containerId.Length != 16 || instance == 0 ||
                        systemId == null || systemId.Length != 16)
                    {
                        return NativeResult.InvalidArgument;
                    }
                    fixed (byte* container = containerId)
                    fixed (byte* system = systemId)
                    {
                        return Native.libra_spawnable_host_scoped_cpu_particle_at(
                            Alive, container, instance, system, index, out particle);
                    }
                }

                public NativeResult PopCpuParticleEvent(byte[] containerId, ulong instance,
                    out CpuParticleEvent particleEvent, out bool hasEvent)
                {
                    if (containerId == null && instance == 0)
                    {
                        return PopCpuParticleEvent(out particleEvent, out hasEvent);
                    }
                    particleEvent = default;
                    hasEvent = false;
                    if (containerId == null || containerId.Length != 16 || instance == 0)
                    {
                        return NativeResult.InvalidArgument;
                    }
                    fixed (byte* container = containerId)
                    {
                        var result = Native.libra_spawnable_host_scoped_cpu_particle_pop_event(
                            Alive, container, instance, out particleEvent, out var available);
                        hasEvent = result == NativeResult.Ok && available != 0;
                        return result;
                    }
                }

                public NativeResult ReadChildValue(byte[] containerId, ulong instance, string nodeGuid,
                    out NativeValue value) => ReadChildValue(containerId, instance, new NativeSignal(nodeGuid).Id, out value);

                internal NativeResult ReadChildValue(byte[] containerId, ulong instance, byte[] id,
                    out NativeValue value)
                {
                    if (containerId == null || containerId.Length != 16)
                    {
                        value = default;
                        return NativeResult.InvalidArgument;
                    }
                    fixed (byte* container = containerId)
                    fixed (byte* node = id)
                        return Native.libra_spawnable_host_child_value(Alive, container, instance, node, out value);
                }

                public NativeResult PopEvent(out SpawnableHostEvent value)
                {
                    var result = Native.libra_spawnable_host_next_event(Alive, out var item, out var has);
                    if (result != NativeResult.Ok) { value = null; return result; }
                    if (has == 0) { value = null; return NativeResult.Ok; }
                    var container = new byte[16];
                    var signalNode = new byte[16];
                    byte* containerSource = item.ContainerId;
                    fixed (byte* destination = container)
                        Buffer.MemoryCopy(containerSource, destination, 16, 16);
                    byte* signalSource = item.SignalNodeId;
                    fixed (byte* destination = signalNode)
                        Buffer.MemoryCopy(signalSource, destination, 16, 16);
                    value = new SpawnableHostEvent(item.Kind, container, item.InstanceId,
                        item.Time, item.Seed, signalNode);
                    return NativeResult.Ok;
                }

                public NativeResult PopGameIoEvent(out GameIoEvent value)
                {
                    var result = Native.libra_spawnable_host_next_game_io_event(Alive, out var item, out var has);
                    if (result != NativeResult.Ok) { value = null; return result; }
                    if (has == 0) { value = null; return NativeResult.Ok; }
                    var container = new byte[16];
                    byte* containerSource = item.ContainerId;
                    fixed (byte* destination = container)
                        Buffer.MemoryCopy(containerSource, destination, 16, 16);
                    string portName;
                    if (item.InstanceId != 0)
                    {
                        result = GetInstanceGameIoPortName(container, item.PortIndex, out portName);
                        if (result != NativeResult.Ok) { value = null; return result; }
                    }
                    else if (!gameIoPortNames.TryGetValue(item.PortIndex, out portName))
                    {
                        result = GetGameIoPortName(item.PortIndex, out portName);
                        if (result != NativeResult.Ok) { value = null; return result; }
                        gameIoPortNames.Add(item.PortIndex, portName);
                    }
                    var lanes = new double[16];
                    double* valuesSource = item.Values;
                    fixed (double* destination = lanes)
                        Buffer.MemoryCopy(valuesSource, destination, 16 * sizeof(double), 16 * sizeof(double));
                    value = new GameIoEvent(container, item.InstanceId, item.PortIndex,
                        item.Kind, item.Width, item.IsColor != 0, lanes, portName);
                    return NativeResult.Ok;
                }

                public NativeResult GetGameIoPortName(uint index, out string name)
                {
                    name = null;
                    var current = Alive;
                    var result = Native.libra_spawnable_host_copy_game_io_port_name(
                        current, index, null, 0, out var byteCount);
                    if (result != NativeResult.Ok) return result;
                    if (byteCount > int.MaxValue) return NativeResult.OutOfMemory;
                    var bytes = new byte[(int)byteCount];
                    fixed (byte* destination = bytes)
                        result = Native.libra_spawnable_host_copy_game_io_port_name(
                            current, index, destination, byteCount, out byteCount);
                    if (result != NativeResult.Ok) return result;
                    try { name = StrictUtf8.GetString(bytes); }
                    catch (DecoderFallbackException) { return NativeResult.InvalidBinary; }
                    return NativeResult.Ok;
                }

                public NativeResult GetActiveCount(out ulong count) =>
                    Native.libra_spawnable_host_active_count(Alive, out count);

                public NativeResult GetTemplateCount(out ulong count) =>
                    Native.libra_spawnable_host_template_count(Alive, out count);

                public NativeResult GetTemplateId(ulong index, out byte[] containerId)
                {
                    var id = new byte[16];
                    NativeResult result;
                    fixed (byte* pointer = id)
                        result = Native.libra_spawnable_host_template_id(Alive, index, pointer);
                    containerId = result == NativeResult.Ok ? id : null;
                    return result;
                }

                public NativeResult GetTemplatePayload(byte[] containerId,
                    SpawnableTemplatePayloadKind kind, out byte[] payload)
                {
                    payload = null;
                    if (containerId == null || containerId.Length != 16)
                        return NativeResult.InvalidArgument;
                    fixed (byte* id = containerId)
                        return GetPayload(id, kind, out payload);
                }

                public NativeResult GetRootPayload(SpawnableTemplatePayloadKind kind, out byte[] payload) =>
                    GetPayload(null, kind, out payload);

                private NativeResult GetPayload(byte* containerId, SpawnableTemplatePayloadKind kind,
                    out byte[] payload)
                {
                    payload = null;
                    var current = Alive;
                    var result = CopyPayload(current, containerId, kind, null, 0, out var count);
                    if (result != NativeResult.Ok) return result;
                    if (count > int.MaxValue) return NativeResult.OutOfMemory;
                    var bytes = new byte[(int)count];
                    fixed (byte* destination = bytes)
                        result = CopyPayload(current, containerId, kind, destination, count, out count);
                    if (result == NativeResult.Ok) payload = bytes;
                    return result;
                }

                private static NativeResult CopyPayload(ulong host, byte* containerId,
                    SpawnableTemplatePayloadKind kind, byte* destination, ulong capacity, out ulong count) =>
                    containerId == null
                        ? Native.libra_spawnable_host_copy_root_payload(host, kind, destination, capacity, out count)
                        : Native.libra_spawnable_host_copy_template_payload(host, containerId, kind,
                            destination, capacity, out count);

                public NativeResult IsRootFinished(out bool finished)
                {
                    var result = Native.libra_spawnable_host_root_finished(Alive, out var value);
                    finished = value != 0;
                    return result;
                }

                public void Dispose()
                {
                    if (handle != 0) {
                        NativeInstance.Check(Native.libra_spawnable_host_release(handle)); handle = 0;
                        var returned = returnedToPool; returnedToPool = null; returned?.Invoke();
                    }
                    GC.SuppressFinalize(this);
                }

                ~NativeSpawnableHostBase()
                {
                    // Native owner-thread rules also apply to pooled leases.
                    // Unity/component owners must Dispose at their idle boundary.
                    if (handle != 0) Native.libra_spawnable_host_release(handle);
                }
            }
        internal static void Check(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("LiberaFx: " + result);
        }

        public static NativeResult SampleAtlas(double frame, uint columns, uint rows, out AtlasFrame atlas) =>
            Native.libra_sample_sprite_atlas(frame, columns, rows, out atlas);
        public static NativeResult SampleRect(uint frameIndex, float u, float v, float width, float height,
            out AtlasFrame atlas) => Native.libra_sample_sprite_rect(frameIndex, u, v, width, height, out atlas);
        public static unsafe NativeResult SampleSpriteSequence(double frameInput, double elapsedSeconds, double fps,
            double[] durationFrames, uint startFrame, uint endFrame, bool loop, bool playing, out uint frameIndex)
        {
            if (durationFrames == null || durationFrames.Length == 0 || durationFrames.Length > 4096)
            {
                frameIndex = 0;
                return NativeResult.InvalidArgument;
            }
            fixed (double* durations = durationFrames)
                return Native.libra_sample_sprite_sequence(frameInput, elapsedSeconds, fps, durations,
                    (uint)durationFrames.Length, startFrame, endFrame, loop ? 1u : 0u,
                    playing ? 1u : 0u, out frameIndex);
        }
        public static unsafe NativeResult SampleSpriteComposition(double elapsedSeconds, double fps,
            double durationFrames, bool loop, double[] durations, double[] keys, out uint frameIndex,
            out (double x, double y, double rotation, double sx, double sy) pose)
        {
            double* output = stackalloc double[5];
            pose = default;
            frameIndex = 0;
            if (durations == null || keys == null || keys.Length % 6 != 0)
                return NativeResult.InvalidArgument;
            fixed (double* d = durations, k = keys)
            {
                var result = Native.libra_sample_sprite_composition(elapsedSeconds, fps, durationFrames,
                    loop ? 1u : 0u, d, (uint)durations.Length, k, (uint)(keys.Length / 6), out frameIndex, output);
                if (result == NativeResult.Ok) pose = (output[0], output[1], output[2], output[3], output[4]);
                return result;
            }
        }

        public static NativeResult MakeQuad(in AtlasFrame atlas, float width, float height, SpriteVertex[] vertices)
        {
            if (vertices == null || vertices.Length < 4) return NativeResult.InvalidArgument;
            fixed (SpriteVertex* output = vertices)
                return Native.libra_make_sprite_quad(in atlas, width, height, output);
        }
    }

    public sealed class NativeSpawnableHost : NativeInstance.NativeSpawnableHostBase
    {
        internal NativeSpawnableHost(ulong preparedHandle, Action returned = null) : base(preparedHandle, returned) { }
        public NativeSpawnableHost(byte[] compiledPackage, uint maxActivePerTemplate = 32,
            ulong memoryBudgetBytesPerTemplate = 4 * 1024 * 1024, uint eventCapacity = 128,
            uint instructionBudget = 10000)
            : base(compiledPackage, maxActivePerTemplate, memoryBudgetBytesPerTemplate,
                eventCapacity, instructionBudget) { }
    }
}
