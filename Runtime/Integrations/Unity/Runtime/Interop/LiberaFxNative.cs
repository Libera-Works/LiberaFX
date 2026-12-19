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
                // #100: the handle, or 0 once released (a Field Source's Ignored Effects).
                internal ulong HandleOrZero => handle;
                private Action returnedToPool;
                public bool UsesPreparedStorage => returnedToPool != null;
                internal NativeSpawnableHostBase(ulong preparedHandle, Action returned = null)
                {
                    if (preparedHandle == 0) throw new ArgumentException("Empty prepared host handle.");
                    handle = preparedHandle;
                    returnedToPool = returned;
                }
                private readonly Dictionary<uint, string> gameIoPortNames = new Dictionary<uint, string>();
                // Every host option (libera_spawnable_host_create_ex), e.g. the topology backend (#88).
                internal NativeSpawnableHostBase(byte[] compiledPackage, SpawnableHostOptions options)
                {
                    if (compiledPackage == null) throw new ArgumentNullException(nameof(compiledPackage));
                    NativeAbi.ValidateLayout();
                    if (Native.libera_abi_version() != 1) throw new NotSupportedException("LiberaFx ABI version mismatch.");
                    options.structSize = (uint)Marshal.SizeOf<SpawnableHostOptions>();
                    fixed (byte* bytes = compiledPackage)
                    {
                        NativeInstance.Check(PreparedNative.libera_spawnable_host_create_ex(bytes,
                            (ulong)compiledPackage.LongLength, ref options, out handle));
                    }
                }
                public NativeSpawnableHostBase(byte[] compiledPackage, uint maxActivePerTemplate = 32,
                    ulong memoryBudgetBytesPerTemplate = 4 * 1024 * 1024, uint eventCapacity = 128,
                    uint instructionBudget = 10000)
                {
                    if (compiledPackage == null) throw new ArgumentNullException(nameof(compiledPackage));
                    NativeAbi.ValidateLayout();
                    if (Native.libera_abi_version() != 1) throw new NotSupportedException("LiberaFx ABI version mismatch.");
                    fixed (byte* bytes = compiledPackage)
                    {
                        NativeInstance.Check(Native.libera_spawnable_host_create(bytes,
                            (ulong)compiledPackage.LongLength, maxActivePerTemplate,
                            memoryBudgetBytesPerTemplate, eventCapacity, instructionBudget, out handle));
                    }
                }

                // Explicit journal opt-in; legacy constructors never enable it.
                public NativeSpawnableHostBase(byte[] compiledPackage, CpuTopologyJournalOptions journal,
                    uint maxActivePerTemplate = 32, ulong memoryBudgetBytesPerTemplate = 4 * 1024 * 1024,
                    uint eventCapacity = 128, uint instructionBudget = 10000)
                {
                    if (compiledPackage == null) throw new ArgumentNullException(nameof(compiledPackage));
                    NativeAbi.ValidateLayout();
                    if (Native.libera_abi_version() != 1) throw new NotSupportedException("LiberaFx ABI version mismatch.");
                    fixed (byte* bytes = compiledPackage)
                    {
                        NativeInstance.Check(Native.libera_spawnable_host_create_with_cpu_topology(bytes,
                            (ulong)compiledPackage.LongLength, maxActivePerTemplate, memoryBudgetBytesPerTemplate,
                            eventCapacity, instructionBudget, ref journal, out handle));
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
                    Native.libera_spawnable_host_advance(Alive, time, frameDelta);

                /// <summary>#109 counted drops of CPU particles since the host started.</summary>
                public NativeResult CpuParticleDrops(out ulong spawns, out ulong events, out ulong signals)
                {
                    ulong s, e, g;
                    var result = Native.libera_spawnable_host_cpu_particle_drops(Alive, &s, &e, &g);
                    spawns = s; events = e; signals = g;
                    return result;
                }

                // #109: the last snapshot the host accepted (Unprovided before the first). CPU Render Graphs read it so
                // Scalability / Quality Tier follow the same tier as the simulation (LiberaFxRenderGraph.SetQuality).
                internal HostQualitySnapshot HostQuality { get; private set; }

                /// <summary>#290: what the effect's Finish State nodes read, as of the last advance.</summary>
                public HostFinishState FinishState
                {
                    get
                    {
                        var values = stackalloc double[3];
                        NativeInstance.Check(Native.libera_spawnable_host_finish_state(Alive, values));
                        return new HostFinishState(values[0] != 0, values[1], values[2], values[0] == 2);
                    }
                }

                public NativeResult SetHostQuality(HostQualitySnapshot snapshot)
                {
                    var result = Native.libera_spawnable_host_set_quality(Alive, (byte)snapshot.Availability,
                        (byte)snapshot.Tier, (byte)snapshot.Source, snapshot.FrameSerial);
                    if (result == NativeResult.Ok) HostQuality = snapshot;
                    return result;
                }

                /// <summary>#146: the tier the quality nodes read (the game's, else the project's default; -1 = High).</summary>
                public int QualityTier() =>
                    Native.libera_spawnable_host_quality_tier(Alive, out var tier) == NativeResult.Ok ? tier : -1;

                /// <summary>#231: whether the GPU Particle system (its 16-byte node id) of a scope (container null: the root)
                /// is set to Stop and off at the host's quality tier; the scope then skips and clears it.</summary>
                internal bool GpuSystemStopped(byte[] containerId, byte[] system)
                {
                    byte stopped = 0;
                    fixed (byte* container = containerId)
                    fixed (byte* pointer = system)
                        return Native.libera_spawnable_host_gpu_system_stopped(Alive, containerId == null ? null : container, pointer,
                            out stopped) == NativeResult.Ok && stopped != 0;
                }

                public NativeResult DispatchSignal(string nodeGuid)
                {
                    var id = new NativeSignal(nodeGuid).Id;
                    fixed (byte* pointer = id)
                        return Native.libera_spawnable_host_dispatch_signal(Alive, pointer);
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
                        return Native.libera_spawnable_host_set_node_parameter(
                            Alive, cPtr, nPtr, inputSlot, component,
                            isInt32 ? (byte)1 : (byte)0, intValue, floatValue);
                }

                public NativeResult ApplyParameterDelta(byte[] jsonUtf8)
                {
                    if (jsonUtf8 == null || jsonUtf8.Length == 0) return NativeResult.InvalidArgument;
                    fixed (byte* ptr = jsonUtf8)
                        return Native.libera_spawnable_host_apply_parameter_delta(
                            Alive, ptr, (ulong)jsonUtf8.Length);
                }

                public NativeResult FireGameSignal(string name)
                {
                    if (name == null) return NativeResult.InvalidArgument;
                    var bytes = System.Text.Encoding.UTF8.GetBytes(name + "\0");
                    fixed (byte* pointer = bytes)
                        return Native.libera_spawnable_host_fire_game_signal(Alive, pointer);
                }

                // #196: a signal that carries a value. kind null: the values as they are (effect space, colours,
                // scalars); otherwise host coordinates converted once with the coordinate basis.
                public NativeResult FireGameSignal(string name, double[] values, SpatialValueKind? kind = null)
                {
                    if (name == null || values == null) return NativeResult.InvalidArgument;
                    var bytes = System.Text.Encoding.UTF8.GetBytes(name + "\0");
                    fixed (byte* pointer = bytes)
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_fire_game_signal_value(Alive, pointer,
                            kind.HasValue ? (uint)kind.Value : SignalValueNumeric, lanes, (uint)values.Length);
                }

                public const uint SignalValueNumeric = 0xFFFFFFFFu;

                public NativeResult SetGameProperty(string name, double[] values)
                {
                    if (name == null || values == null) return NativeResult.InvalidArgument;
                    var bytes = System.Text.Encoding.UTF8.GetBytes(name + "\0");
                    fixed (byte* pointer = bytes)
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_set_game_property(Alive, pointer, lanes, (uint)values.Length);
                }

                // #144 stage 5: the owner's world transform, a 3x4 (12 lanes) or a 4x4 (16; row 3 ignored), host
                // coordinates in double. The first one before the start fixes the instance origin O.
                public NativeResult SetOwnerMatrix(double[] values)
                {
                    if (values == null || (values.Length != 12 && values.Length != 16)) return NativeResult.InvalidArgument;
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_set_owner_matrix(Alive, lanes);
                }

                public NativeResult SetGameProperty(string name, bool value) =>
                    SetGameProperty(name, new double[] { value ? 1 : 0 });

                public CoordinateBasis CoordinateBasis { get; private set; } = CoordinateBasis.Unity;
                public NativeResult SetCoordinateBasis(CoordinateBasis basis)
                {
                    var result = Native.libera_spawnable_host_set_coordinate_basis(Alive, ref basis);
                    if (result == NativeResult.Ok) { CoordinateBasis = basis; InvalidateOrigin(); }
                    return result;
                }
                public NativeResult SetTimeScale(double ratio) => Native.libera_spawnable_host_set_time_scale(Alive, ratio);
                /// <summary>#257: valued signal firings accepted per frame (1 to 65536; the profile's signalValuesPerFrame).</summary>
                public NativeResult SetSignalValuesPerFrame(uint limit) =>
                    Native.libera_spawnable_host_set_signal_values_per_frame(Alive, limit);
                /// <summary>#263: the limit in use (shown next to the signalValueRejects counter).</summary>
                public NativeResult SignalValuesPerFrame(out uint limit) =>
                    Native.libera_spawnable_host_signal_values_per_frame(Alive, out limit);
                // #213: the root instance's seed (set before the first advance) and the seed in use (the Fixed Seed wins).
                public NativeResult SetSeed(uint seed) => Native.libera_spawnable_host_set_seed(Alive, seed);
                public NativeResult InstanceSeed(out uint seed) => Native.libera_spawnable_host_instance_seed(Alive, out seed);

                // #103 Engine Mesh Point Sets: the mesh identities the package's Point Sets need.
                public NativeResult GetPointSetMeshIdentities(out string[] identities) => ReadIdentities(false, out identities);
                public NativeResult GetPointSetSkinnedMeshIdentities(out string[] identities) => ReadIdentities(true, out identities);

                // #105 Engine Spline slots (with the most splines each) and External Points slots.
                public NativeResult GetPointSetCurveSlots(out string[] slots, out uint[] maxima)
                {
                    slots = Array.Empty<string>();
                    maxima = Array.Empty<uint>();
                    var result = Native.libera_spawnable_host_point_set_curve_slots(Alive, null, 0, null, 0, out var bytes, out var count);
                    if (result == NativeResult.Ok || result != NativeResult.InsufficientWork) return result;
                    var buffer = new byte[bytes];
                    var most = new uint[count];
                    fixed (byte* pointer = buffer)
                    fixed (uint* mostPointer = most)
                        result = Native.libera_spawnable_host_point_set_curve_slots(Alive, pointer, bytes, mostPointer, count, out bytes, out count);
                    if (result != NativeResult.Ok) return result;
                    slots = SplitNames(buffer);
                    maxima = most;
                    return slots.Length == maxima.Length ? result : NativeResult.InvalidArgument;
                }

                public NativeResult GetPointSetPointSlots(out string[] slots)
                {
                    slots = Array.Empty<string>();
                    var result = Native.libera_spawnable_host_point_set_point_slots(Alive, null, 0, out var bytes, out var count);
                    if (result == NativeResult.Ok || result != NativeResult.InsufficientWork) return result;
                    var buffer = new byte[bytes];
                    fixed (byte* pointer = buffer)
                        result = Native.libera_spawnable_host_point_set_point_slots(Alive, pointer, bytes, out bytes, out count);
                    if (result == NativeResult.Ok) slots = SplitNames(buffer);
                    return result;
                }

                // 16 floats a knot (position, arrive and leave offsets, up, roll, scale), host space; null clears.
                public NativeResult SetPointSetCurve(string slot, uint index, bool closed, float[] knots)
                {
                    if (slot == null || (knots != null && knots.Length % 16 != 0)) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(slot + " ");
                    fixed (byte* namePointer = name)
                    fixed (float* knotPointer = knots)
                        return Native.libera_spawnable_host_set_point_set_curve(Alive, namePointer, index, 0, closed ? 1u : 0u,
                            knots == null || knots.Length == 0 ? null : knotPointer, knots == null ? 0u : (uint)(knots.Length / 16));
                }

                // 18 floats a point, like a mesh vertex, host space.
                public NativeResult SetPointSetPoints(string slot, float[] vertices)
                {
                    if (slot == null || vertices == null || vertices.Length % 18 != 0) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(slot + " ");
                    fixed (byte* namePointer = name)
                    fixed (float* vertexPointer = vertices)
                        return Native.libera_spawnable_host_set_point_set_points(Alive, namePointer,
                            vertices.Length == 0 ? null : vertexPointer, (uint)(vertices.Length / 18));
                }

                private static string[] SplitNames(byte[] buffer)
                {
                    var names = new System.Collections.Generic.List<string>();
                    for (int start = 0, end; start < buffer.Length; start = end + 1)
                    {
                        end = Array.IndexOf(buffer, (byte)0, start);
                        if (end < 0) break;
                        names.Add(System.Text.Encoding.UTF8.GetString(buffer, start, end - start));
                    }
                    return names.ToArray();
                }

                private NativeResult ReadIdentities(bool skinned, out string[] identities)
                {
                    identities = Array.Empty<string>();
                    var result = skinned
                        ? Native.libera_spawnable_host_point_set_skinned_mesh_identities(Alive, null, 0, out var bytes, out var count)
                        : Native.libera_spawnable_host_point_set_mesh_identities(Alive, null, 0, out bytes, out count);
                    if (result == NativeResult.Ok) return result;
                    if (result != NativeResult.InsufficientWork) return result;
                    var buffer = new byte[bytes];
                    fixed (byte* pointer = buffer)
                        result = skinned
                            ? Native.libera_spawnable_host_point_set_skinned_mesh_identities(Alive, pointer, bytes, out bytes, out count)
                            : Native.libera_spawnable_host_point_set_mesh_identities(Alive, pointer, bytes, out bytes, out count);
                    if (result != NativeResult.Ok) return result;
                    var names = new System.Collections.Generic.List<string>((int)count);
                    for (int start = 0, end; start < buffer.Length; start = end + 1)
                    {
                        end = Array.IndexOf(buffer, (byte)0, start);
                        if (end < 0) return NativeResult.InvalidArgument;
                        names.Add(System.Text.Encoding.UTF8.GetString(buffer, start, end - start));
                    }
                    identities = names.ToArray();
                    return result;
                }

                // Mesh space, 18 floats a vertex (position, normal, tangent + sign, UV0, UV1, color); Core converts
                // with the coordinate basis.
                // Skeletal meshes: four bone indices and weights per vertex once, then each pose (row-major 3x4 matrices).
                // boneNames (optional, bone groups in Point Set Weight): one name per bone.
                public NativeResult SetPointSetMeshSkin(string identity, ushort[] bones, float[] weights, uint vertexCount, uint boneCount,
                    string[] boneNames = null)
                {
                    if (identity == null || bones == null || weights == null) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(identity + "\0");
                    var names = boneNames == null || boneNames.Length == 0
                        ? Array.Empty<byte>() : System.Text.Encoding.UTF8.GetBytes(string.Join("\0", boneNames) + "\0");
                    fixed (byte* namePointer = name)
                    fixed (byte* namesPointer = names)
                    fixed (ushort* bonePointer = bones)
                    fixed (float* weightPointer = weights)
                        return Native.libera_spawnable_host_set_point_set_mesh_skin(Alive, namePointer, bonePointer, weightPointer, vertexCount, boneCount,
                            names.Length == 0 ? null : namesPointer, (uint)names.Length);
                }

                // Sections (#101): the first triangle of each section (material slot), with optional names (Point Set Weight Sections).
                public NativeResult SetPointSetMeshSections(string identity, uint[] first, string[] sectionNames = null)
                {
                    if (identity == null || first == null) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(identity + "\0");
                    var names = sectionNames == null || sectionNames.Length != first.Length
                        ? Array.Empty<byte>() : System.Text.Encoding.UTF8.GetBytes(string.Join("\0", sectionNames) + "\0");
                    fixed (byte* namePointer = name)
                    fixed (byte* namesPointer = names)
                    fixed (uint* firstPointer = first)
                        return Native.libera_spawnable_host_set_point_set_mesh_sections(Alive, namePointer, firstPointer, (uint)first.Length,
                            names.Length == 0 ? null : namesPointer, (uint)names.Length);
                }

                // Morphs (blend shapes): morphCount blocks of vertexCount * 6 floats (position delta, normal delta), then weights.
                public NativeResult SetPointSetMeshMorphs(string identity, float[] deltas, uint vertexCount, uint morphCount)
                {
                    if (identity == null || deltas == null) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(identity + "\0");
                    fixed (byte* namePointer = name)
                    fixed (float* deltaPointer = deltas)
                        return Native.libera_spawnable_host_set_point_set_mesh_morphs(Alive, namePointer, deltaPointer, vertexCount, morphCount);
                }

                public NativeResult SetPointSetMeshMorphWeights(string identity, float[] weights, uint morphCount)
                {
                    if (identity == null || weights == null) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(identity + "\0");
                    fixed (byte* namePointer = name)
                    fixed (float* weightPointer = weights)
                        return Native.libera_spawnable_host_set_point_set_mesh_morph_weights(Alive, namePointer, weightPointer, morphCount);
                }

                public NativeResult SetPointSetMeshPose(string identity, float[] matrices, uint boneCount)
                {
                    if (identity == null || matrices == null) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(identity + "\0");
                    fixed (byte* namePointer = name)
                    fixed (float* matrixPointer = matrices)
                        return Native.libera_spawnable_host_set_point_set_mesh_pose(Alive, namePointer, matrixPointer, boneCount);
                }

                // #102 Point Texture: the Engine Texture identities the Point Attributes read, and one texture's pixels
                // (RGBA8, row 0 at UV v = 0, so bottom first as GetPixels32; srgb when R, G and B are sRGB-encoded).
                public NativeResult GetPointSetTextureIdentities(out string[] identities)
                {
                    identities = Array.Empty<string>();
                    var result = Native.libera_spawnable_host_point_set_texture_identities(Alive, null, 0, out var bytes, out _);
                    if (result == NativeResult.Ok) return result;
                    if (result != NativeResult.InsufficientWork) return result;
                    var buffer = new byte[bytes];
                    fixed (byte* pointer = buffer)
                        result = Native.libera_spawnable_host_point_set_texture_identities(Alive, pointer, bytes, out bytes, out _);
                    if (result == NativeResult.Ok) identities = SplitNames(buffer);
                    return result;
                }

                public NativeResult SetPointSetTexture(string identity, int width, int height, byte[] rgba, bool srgb)
                {
                    if (identity == null || rgba == null || width < 0 || height < 0 || rgba.Length != width * height * 4) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(identity + "\0");
                    fixed (byte* namePointer = name)
                    fixed (byte* pixels = rgba)
                        return Native.libera_spawnable_host_set_point_set_texture(Alive, namePointer, (uint)width, (uint)height,
                            rgba.Length == 0 ? null : pixels, srgb ? 1u : 0u);
                }

                public NativeResult SetPointSetMesh(string identity, float[] vertices, uint[] indices)
                {
                    if (identity == null || vertices == null || indices == null || vertices.Length % 18 != 0) return NativeResult.InvalidArgument;
                    var name = System.Text.Encoding.UTF8.GetBytes(identity + "\0");
                    fixed (byte* namePointer = name)
                    fixed (float* vertexPointer = vertices)
                    fixed (uint* indexPointer = indices)
                        return Native.libera_spawnable_host_set_point_set_mesh(Alive, namePointer, vertexPointer, (uint)(vertices.Length / 18),
                            indexPointer, (uint)indices.Length);
                }
                public NativeResult GetTimeSnapshot(out EffectTimeSnapshot snapshot) => Native.libera_spawnable_host_time_snapshot(Alive, out snapshot);
                // #147: a fixed-step effect's GPU programs run once per step of the last advance, each with that step's
                // time and the inputs Core recorded after it (watch each node once, then read step 0 .. steps - 1).
                public NativeResult GetFixedStepInfo(out FixedStepInfo info) => Native.libera_spawnable_host_fixed_step_info(Alive, out info);
                public NativeResult GetFixedStepTime(uint step, out double time) => Native.libera_spawnable_host_fixed_step_time(Alive, step, out time);
                // #250: fixed-step render interpolation (draws between the last two steps) and this frame's blend.
                public NativeResult SetRenderInterpolation(bool on) => Native.libera_spawnable_host_set_render_interpolation(Alive, on ? 1 : 0);
                public NativeResult GetRenderInterpolation(out bool on)
                {
                    var result = Native.libera_spawnable_host_render_interpolation(Alive, out var value);
                    on = value != 0;
                    return result;
                }
                public NativeResult GetRenderBlend(out double blend) => Native.libera_spawnable_host_render_blend(Alive, out blend);
                internal NativeResult WatchFixedStepValue(byte[] id)
                {
                    if (id == null || id.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* node = id)
                        return Native.libera_spawnable_host_watch_fixed_step_value(Alive, node);
                }
                /// <summary>containerId null = the root scope.</summary>
                internal NativeResult ReadFixedStepValue(byte[] containerId, ulong instance, byte[] id, uint step, out NativeValue value)
                {
                    value = default;
                    if (id == null || id.Length != 16 || (containerId != null && containerId.Length != 16)) return NativeResult.InvalidArgument;
                    fixed (byte* container = containerId)
                    fixed (byte* node = id)
                        return Native.libera_spawnable_host_fixed_step_value(Alive, container, instance, node, step, out value);
                }

                public NativeResult SetGameSpatialProperty(string name, SpatialValueKind kind, double[] values)
                {
                    if (name == null || values == null) return NativeResult.InvalidArgument;
                    var bytes = System.Text.Encoding.UTF8.GetBytes(name + "\0");
                    fixed (byte* pointer = bytes)
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_set_game_spatial_property(Alive, pointer, (uint)kind, lanes, (uint)values.Length);
                }

                public NativeResult GetInstanceTarget(byte[] container, ulong instance, out ulong generation)
                {
                    generation = 0;
                    if (container == null || container.Length != 16 || instance == 0) return NativeResult.InvalidArgument;
                    fixed (byte* id = container)
                        return Native.libera_spawnable_host_instance_target(Alive, id, instance, out generation);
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
                        return Native.libera_spawnable_host_set_instance_property(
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
                        result = Native.libera_spawnable_host_get_instance_property(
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
                        return Native.libera_spawnable_host_fire_instance_signal(Alive, generation, id, instance, key);
                }

                // #196: an Instance Input Signal with a value; kind as FireGameSignal.
                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, string name,
                    double[] values, SpatialValueKind? kind = null)
                {
                    if (container == null || container.Length != 16 || name == null || values == null ||
                        name.IndexOf('\0') >= 0) return NativeResult.InvalidArgument;
                    var utf8 = StrictUtf8.GetBytes(name + "\0");
                    fixed (byte* id = container)
                    fixed (byte* key = utf8)
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_fire_instance_signal_value(Alive, generation, id, instance, key,
                            kind.HasValue ? (uint)kind.Value : SignalValueNumeric, lanes, (uint)values.Length);
                }

                public NativeResult GetInstanceGameIoPortName(byte[] container, uint index, out string name)
                {
                    name = null;
                    if (container == null || container.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* id = container)
                    {
                        var result = Native.libera_spawnable_host_copy_instance_game_io_port_name(
                            Alive, id, index, null, 0, out var length);
                        if (result != NativeResult.Ok) return result;
                        if (length > 128) return NativeResult.InvalidBinary;
                        var bytes = new byte[(int)length];
                        fixed (byte* destination = bytes)
                            result = Native.libera_spawnable_host_copy_instance_game_io_port_name(
                                Alive, id, index, destination, length, out length);
                        if (result == NativeResult.Ok) name = StrictUtf8.GetString(bytes);
                        return result;
                    }
                }

                public NativeResult Finish(double seconds = -1) => Native.libera_spawnable_host_finish(Alive, seconds);
                public NativeResult Stop() => Native.libera_spawnable_host_stop(Alive);

                // Owner-thread only; native returns Busy on another thread.
                public NativeResult ForceTerminate() =>
                    Native.libera_spawnable_host_force_terminate(Alive, 0, null, 0);

                public NativeResult ForceTerminateChild(byte[] containerId, ulong instance)
                {
                    if (containerId == null || containerId.Length != 16 || instance == 0)
                        return NativeResult.InvalidArgument;
                    fixed (byte* container = containerId)
                        return Native.libera_spawnable_host_force_terminate(Alive, 1, container, instance);
                }

                public NativeResult NotifyEndRequest(string userSignalNodeGuid)
                {
                    if (!Guid.TryParse(userSignalNodeGuid, out var guid) || guid == Guid.Empty)
                        return NativeResult.InvalidArgument;
                    var id = new NativeSignal(userSignalNodeGuid).Id;
                    fixed (byte* node = id)
                        return Native.libera_spawnable_host_notify_end_request(Alive, 0, null, 0, node);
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
                        return Native.libera_spawnable_host_notify_end_request(Alive, 1, container, instance, node);
                }

                public NativeResult ReadRootValue(string nodeGuid, out NativeValue value)
                    => ReadRootValue(new NativeSignal(nodeGuid).Id, out value);

                internal NativeResult ReadRootValue(byte[] id, out NativeValue value)
                {
                    fixed (byte* pointer = id)
                        return Native.libera_spawnable_host_root_value(Alive, pointer, out value);
                }

                internal NativeResult CpuParticleCount(byte[] systemId, out uint count)
                {
                    count = 0;
                    if (systemId == null || systemId.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* pointer = systemId)
                        return Native.libera_spawnable_host_cpu_particle_count(Alive, pointer, out count);
                }

                private static readonly byte[] CpuRootScopeContainer = new byte[16];
                private static class CpuTopologyLayout
                {
                    internal static readonly bool Validated = Validate();
                    private static bool Validate()
                    {
                        NativeAbi.ValidateLayout();
                        return true;
                    }
                }

                // This count only sizes a later snapshot; it does not validate
                // a generation and is not a reservation across simulation steps.
                // null container and instance=0 select the root.
                public NativeResult CpuTopologyCount(byte[] containerId, ulong instance, byte[] systemId,
                    out uint count) => CpuParticleCount(containerId, instance, systemId, out count);

                // Capture all live nodes, never a partial batch. Obtain generation
                // from DebugGeneration for this host lifetime. Reuse caller-owned
                // arrays: scratch needs 13 ulong entries per output node. Arrays
                // are pinned for the whole native call and must not be changed
                // concurrently. Native checks 8-byte scratch alignment; a
                // runtime that cannot provide it returns InvalidArgument.
                // A failed call leaves nodes
                // unchanged and written=0; scratch is unspecified. A successful
                // copy is historical after the next advance and invalid after
                // host release/reset or scope retirement. No coordinate conversion
                // or renderer operation is performed. null container selects root.
                // An older native plugin without this entry point raises
                // EntryPointNotFoundException; no legacy particle-read fallback.
                public NativeResult CpuTopologySnapshot(ulong generation, byte[] containerId, ulong instance,
                    byte[] systemId, CpuTopologyNode[] nodes, ulong[] scratch, out uint written)
                {
                    written = 0;
                    if ((containerId == null && instance != 0) || (containerId != null && containerId.Length != 16) ||
                        systemId == null || systemId.Length != 16 || nodes == null || scratch == null)
                        return NativeResult.InvalidArgument;
                    if ((long)scratch.Length < (long)nodes.Length * 13)
                        return NativeResult.InsufficientWork;
                    _ = CpuTopologyLayout.Validated;
                    var scope = containerId ?? CpuRootScopeContainer;
                    fixed (byte* container = scope)
                    fixed (byte* system = systemId)
                    fixed (CpuTopologyNode* output = nodes)
                    fixed (ulong* work = scratch)
                        return Native.libera_spawnable_host_cpu_topology_snapshot(Alive, generation, container, instance,
                            system, output, (uint)nodes.Length, work, (ulong)scratch.LongLength * sizeof(ulong), out written);
                }

                // One owner captures per scope/system/epoch and builds a single
                // shared topology. Arrays are caller-owned, pinned only during
                // the call, never retained or shared with either scratch array.
                // Event scratch uses five ulongs per event, node scratch thirteen
                // per node. A short buffer does not drain; output arrays remain
                // unchanged on failure. Commit only after the complete sequential
                // update succeeds; retain the batch through capacity retries.
                // Validate every Draw before submission at an owner/job boundary.
                // This is a raw journal API, not a renderer or topology builder.
                public NativeResult CpuTopologyCapture(ulong generation, byte[] containerId, ulong instance,
                    byte[] systemId, CpuTopologyLifecycleEvent[] events, ulong[] eventScratch,
                    CpuTopologyNode[] nodes, ulong[] nodeScratch, out uint eventCount, out uint nodeCount,
                    out ulong epoch, out ulong token)
                {
                    eventCount = nodeCount = 0;
                    epoch = token = 0;
                    if ((containerId == null && instance != 0) || (containerId != null && containerId.Length != 16) ||
                        systemId == null || systemId.Length != 16 || events == null || eventScratch == null ||
                        nodes == null || nodeScratch == null ||
                        (events.Length != 0 && nodes.Length != 0 && ReferenceEquals(eventScratch, nodeScratch)))
                        return NativeResult.InvalidArgument;
                    if ((long)eventScratch.Length < (long)events.Length * 5 ||
                        (long)nodeScratch.Length < (long)nodes.Length * 13)
                        return NativeResult.InsufficientWork;
                    _ = CpuTopologyLayout.Validated;
                    var scope = containerId ?? CpuRootScopeContainer;
                    fixed (byte* container = scope)
                    fixed (byte* system = systemId)
                    fixed (CpuTopologyLifecycleEvent* outputEvents = events)
                    fixed (ulong* workEvents = eventScratch)
                    fixed (CpuTopologyNode* outputNodes = nodes)
                    fixed (ulong* workNodes = nodeScratch)
                        return Native.libera_spawnable_host_cpu_topology_capture(Alive, generation, container, instance,
                            system, outputEvents, (uint)events.Length, workEvents,
                            (ulong)eventScratch.LongLength * sizeof(ulong), out eventCount,
                            outputNodes, (uint)nodes.Length, workNodes,
                            (ulong)nodeScratch.LongLength * sizeof(ulong), out nodeCount, out epoch, out token);
                }

                private NativeResult CpuTopologyControl(ulong generation, byte[] containerId, ulong instance,
                    byte[] systemId, ulong value, int operation)
                {
                    if ((containerId == null && instance != 0) || (containerId != null && containerId.Length != 16) ||
                        systemId == null || systemId.Length != 16)
                        return NativeResult.InvalidArgument;
                    var scope = containerId ?? CpuRootScopeContainer;
                    fixed (byte* container = scope)
                    fixed (byte* system = systemId)
                    {
                        if (operation == 0)
                            return Native.libera_spawnable_host_cpu_topology_commit(Alive, generation, container, instance, system, value);
                        if (operation == 1)
                            return Native.libera_spawnable_host_cpu_topology_abort(Alive, generation, container, instance, system, value);
                        return Native.libera_spawnable_host_cpu_topology_validate(Alive, generation, container, instance, system, value);
                    }
                }
                public NativeResult CpuTopologyCommit(ulong generation, byte[] containerId, ulong instance,
                    byte[] systemId, ulong token) => CpuTopologyControl(generation, containerId, instance, systemId, token, 0);
                public NativeResult CpuTopologyAbort(ulong generation, byte[] containerId, ulong instance,
                    byte[] systemId, ulong token) => CpuTopologyControl(generation, containerId, instance, systemId, token, 1);
                public NativeResult CpuTopologyValidate(ulong generation, byte[] containerId, ulong instance,
                    byte[] systemId, ulong epoch) => CpuTopologyControl(generation, containerId, instance, systemId, epoch, 2);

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
                            ? Native.libera_spawnable_host_scoped_cpu_particle_read_material(Alive, container, instance, system, first, batch, (uint)values.Length, out written)
                            : Native.libera_spawnable_host_scoped_cpu_particle_read_material_mapped(Alive, container, instance, system, first, slots, batch, (uint)values.Length, out written);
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
                        return Native.libera_spawnable_host_scoped_cpu_particle_read_material_custom(Alive, container, instance, system, first,
                            sources, (uint)slots.Length, output, (uint)(values.Length / slots.Length), out written);
                }
                // Render Graph inputs of up to 256 live particles from first; custom receives customStride doubles each.
                internal NativeResult CpuParticleReadRender(byte[] containerId, ulong instance, byte[] systemId, uint first,
                    NativeRenderParticle[] particles, int offset, int capacity, double[] custom, uint customStride, out uint written)
                {
                    written = 0;
                    var scope = containerId ?? CpuRootScopeContainer;
                    if (scope.Length != 16 || systemId == null || systemId.Length != 16 || particles == null ||
                        capacity < 1 || capacity > 256 || offset < 0 || offset + capacity > particles.Length ||
                        customStride != 0 && (custom == null || (long)(offset + capacity) * customStride > custom.Length))
                        return NativeResult.InvalidArgument;
                    fixed (byte* container = scope)
                    fixed (byte* system = systemId)
                    fixed (NativeRenderParticle* output = particles)
                    fixed (double* values = custom)
                        return Native.libera_spawnable_host_scoped_cpu_particle_read_render(Alive, container, instance, system, first,
                            output + offset, (uint)capacity, out written, customStride == 0 ? null : values + (long)offset * customStride, customStride);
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
                        return Native.libera_spawnable_host_scoped_cpu_particle_read(Alive,container,instance,system,first,
                            particles,clocks,(uint)snapshots.Length,out written);
                }
                // W4: what Field `field` (index in the scope's Field table) captured, in capture order.
                internal NativeResult CpuFieldRead(byte[] containerId, ulong instance, uint field, uint first,
                    NativeCpuParticleSnapshot[] snapshots, int offset, int capacity, out uint written)
                {
                    written = 0;
                    var scope = containerId ?? CpuRootScopeContainer;
                    if (scope.Length != 16 || snapshots == null || offset < 0 || capacity < 1 ||
                        offset + capacity > snapshots.Length)
                        return NativeResult.InvalidArgument;
                    fixed (byte* container = scope)
                    fixed (NativeCpuParticleSnapshot* particles = snapshots)
                        return Native.libera_spawnable_host_cpu_field_read(Alive, container, instance, field, first,
                            particles + offset, (uint)capacity, out written);
                }
                // #92: registered GPU source `source`'s Draw Matrix (16 lanes, row-major, translation at 3/7/11,
                // effect space; null = identity): its points are captured into effect world through it.
                internal NativeResult SetGpuFieldSourceDrawMatrix(uint source, double[] values)
                {
                    if (values != null && values.Length != 16) return NativeResult.InvalidArgument;
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_set_gpu_field_source_draw_matrix(Alive, source, values == null ? null : lanes);
                }
                // W6-3 / W8-5: GPU particle system `source` as a World Field source (no tags removes it);
                // points are count xyz triples in simulation space, ids one cell key per point.
                internal NativeResult SetGpuFieldSource(uint source, string[] tags, double[] points, ulong[] ids)
                {
                    tags ??= Array.Empty<string>();
                    points ??= Array.Empty<double>();
                    ids ??= Array.Empty<ulong>();
                    if (points.Length != ids.Length * 3) return NativeResult.InvalidArgument;
                    var encoded = new IntPtr[Math.Max(tags.Length, 1)];
                    try
                    {
                        for (var index = 0; index < tags.Length; ++index)
                        {
                            var bytes = StrictUtf8.GetBytes(tags[index] + "\0");
                            encoded[index] = System.Runtime.InteropServices.Marshal.AllocHGlobal(bytes.Length);
                            System.Runtime.InteropServices.Marshal.Copy(bytes, 0, encoded[index], bytes.Length);
                        }
                        fixed (IntPtr* names = encoded)
                        fixed (double* xyz = points)
                        fixed (ulong* keys = ids)
                            return Native.libera_spawnable_host_set_gpu_field_source(Alive, source, tags.Length == 0 ? null : names,
                                (uint)tags.Length, ids.Length == 0 ? null : xyz, ids.Length == 0 ? null : keys, (uint)ids.Length);
                    }
                    finally
                    {
                        foreach (var name in encoded)
                            if (name != IntPtr.Zero) System.Runtime.InteropServices.Marshal.FreeHGlobal(name);
                    }
                }
                internal bool GpuFieldSourceCollected(uint source) =>
                    Native.libera_spawnable_host_gpu_field_source_collected(Alive, source, out var collected) == NativeResult.Ok && collected != 0;
                // W6-1: this scope's World Field bindings packed for GPU particles; grows words as needed.
                internal NativeResult WorldFieldGpuData(byte[] containerId, ulong instance, ref uint[] words, out int count)
                {
                    count = 0;
                    var containerBytes = containerId ?? CpuRootScopeContainer;
                    if (containerBytes.Length != 16) return NativeResult.InvalidArgument;
                    words ??= new uint[1024];
                    fixed (byte* container = containerBytes)
                    {
                        uint size;
                        NativeResult result;
                        fixed (uint* output = words)
                            result = Native.libera_spawnable_host_world_field_gpu_data(Alive, container, instance, output, (uint)words.Length, out size);
                        if (result != NativeResult.Ok) return result;
                        if (size > words.Length)
                        {
                            words = new uint[Math.Max(size, (uint)words.Length * 2)];
                            fixed (uint* output = words)
                                result = Native.libera_spawnable_host_world_field_gpu_data(Alive, container, instance, output, (uint)words.Length, out size);
                            if (result != NativeResult.Ok) return result;
                        }
                        count = (int)size;
                        return NativeResult.Ok;
                    }
                }
                internal NativeResult CpuParticleTiming(byte[] containerId, ulong instance, byte[] systemId,
                    uint index, out double age, out double life)
                {
                    age = life = 0;
                    var containerBytes = containerId ?? CpuRootScopeContainer;
                    if (containerBytes.Length != 16 || systemId == null || systemId.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* container = containerBytes)
                    fixed (byte* system = systemId)
                        return Native.libera_spawnable_host_scoped_cpu_particle_timing(Alive, container, instance, system, index, out age, out life);
                }

                internal NativeResult CpuParticleAt(byte[] systemId, uint index,
                    out NativeCpuParticleSnapshot particle)
                {
                    particle = default;
                    if (systemId == null || systemId.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* pointer = systemId)
                        return Native.libera_spawnable_host_cpu_particle_at(Alive, pointer, index, out particle);
                }

                public NativeResult PopCpuParticleEvent(out CpuParticleEvent particleEvent, out bool hasEvent)
                {
                    var result = Native.libera_spawnable_host_cpu_particle_pop_event(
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
                        return Native.libera_spawnable_host_scoped_cpu_particle_count(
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
                        return Native.libera_spawnable_host_scoped_cpu_particle_at(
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
                        var result = Native.libera_spawnable_host_scoped_cpu_particle_pop_event(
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
                        return Native.libera_spawnable_host_child_value(Alive, container, instance, node, out value);
                }

                public NativeResult PopEvent(out SpawnableHostEvent value)
                {
                    var result = Native.libera_spawnable_host_next_event(Alive, out var item, out var has);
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
                        item.Time, item.Seed, signalNode, item.ParentInstanceId);
                    return NativeResult.Ok;
                }

                public NativeResult PopGameIoEvent(out GameIoEvent value)
                {
                    var result = Native.libera_spawnable_host_next_game_io_event(Alive, out var item, out var has);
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
                    var result = Native.libera_spawnable_host_copy_game_io_port_name(
                        current, index, null, 0, out var byteCount);
                    if (result != NativeResult.Ok) return result;
                    if (byteCount > int.MaxValue) return NativeResult.OutOfMemory;
                    var bytes = new byte[(int)byteCount];
                    fixed (byte* destination = bytes)
                        result = Native.libera_spawnable_host_copy_game_io_port_name(
                            current, index, destination, byteCount, out byteCount);
                    if (result != NativeResult.Ok) return result;
                    try { name = StrictUtf8.GetString(bytes); }
                    catch (DecoderFallbackException) { return NativeResult.InvalidBinary; }
                    return NativeResult.Ok;
                }

                public NativeResult GetActiveCount(out ulong count) =>
                    Native.libera_spawnable_host_active_count(Alive, out count);

                public NativeResult GetTemplateCount(out ulong count) =>
                    Native.libera_spawnable_host_template_count(Alive, out count);

                public NativeResult GetTemplateId(ulong index, out byte[] containerId)
                {
                    var id = new byte[16];
                    NativeResult result;
                    fixed (byte* pointer = id)
                        result = Native.libera_spawnable_host_template_id(Alive, index, pointer);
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
                        ? Native.libera_spawnable_host_copy_root_payload(host, kind, destination, capacity, out count)
                        : Native.libera_spawnable_host_copy_template_payload(host, containerId, kind,
                            destination, capacity, out count);

                // containerId == null selects the effect (root) scope. endTime is
                // effect time; +infinity while the scope has no emission end.
                internal NativeResult ReadScopeEmissionEnd(byte[] containerId, ulong instance, out double endTime)
                {
                    endTime = 0;
                    if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* container = containerId)
                        return Native.libera_spawnable_host_scope_emission_end(Alive, containerId == null ? 0u : 1u,
                            container, containerId == null ? 0ul : instance, out endTime);
                }

                public NativeResult IsRootFinished(out bool finished)
                {
                    var result = Native.libera_spawnable_host_root_finished(Alive, out var value);
                    finished = value != 0;
                    return result;
                }

                public void Dispose()
                {
                    if (handle != 0) {
                        NativeInstance.Check(Native.libera_spawnable_host_release(handle)); handle = 0;
                        var returned = returnedToPool; returnedToPool = null; returned?.Invoke();
                    }
                    GC.SuppressFinalize(this);
                }

                ~NativeSpawnableHostBase()
                {
                    // Native owner-thread rules also apply to pooled leases.
                    // Unity/component owners must Dispose at their idle boundary.
                    if (handle != 0) Native.libera_spawnable_host_release(handle);
                }
            }
        internal static void Check(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("LiberaFx: " + result);
        }

        public static NativeResult SampleAtlas(double frame, uint columns, uint rows, out AtlasFrame atlas) =>
            Native.libera_sample_sprite_atlas(frame, columns, rows, out atlas);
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
                var result = Native.libera_sample_sprite_composition(elapsedSeconds, fps, durationFrames,
                    loop ? 1u : 0u, d, (uint)durations.Length, k, (uint)(keys.Length / 6), out frameIndex, output);
                if (result == NativeResult.Ok) pose = (output[0], output[1], output[2], output[3], output[4]);
                return result;
            }
        }

        public static NativeResult MakeQuad(in AtlasFrame atlas, float width, float height, SpriteVertex[] vertices)
        {
            if (vertices == null || vertices.Length < 4) return NativeResult.InvalidArgument;
            fixed (SpriteVertex* output = vertices)
                return Native.libera_make_sprite_quad(in atlas, width, height, output);
        }
    }

    public sealed class NativeSpawnableHost : NativeInstance.NativeSpawnableHostBase
    {
        internal NativeSpawnableHost(ulong preparedHandle, Action returned = null) : base(preparedHandle, returned) { }
        // #88: a host with a topology backend (the other limits as in the constructor below).
        public NativeSpawnableHost(byte[] compiledPackage, uint maxActivePerTemplate, ulong memoryBudgetBytesPerTemplate,
            uint eventCapacity, uint instructionBudget, LiberaFxTopologyBackend topologyBackend)
            : base(compiledPackage, new SpawnableHostOptions { maxActivePerTemplate = maxActivePerTemplate,
                memoryBudgetBytesPerTemplate = memoryBudgetBytesPerTemplate, eventCapacity = eventCapacity,
                instructionBudget = instructionBudget, cpuParticleBatching = 1, topologyBackend = (uint)topologyBackend }) { }
        public NativeSpawnableHost(byte[] compiledPackage, uint maxActivePerTemplate = 32,
            ulong memoryBudgetBytesPerTemplate = 4 * 1024 * 1024, uint eventCapacity = 128,
            uint instructionBudget = 10000)
            : base(compiledPackage, maxActivePerTemplate, memoryBudgetBytesPerTemplate,
                eventCapacity, instructionBudget) { }
        public NativeSpawnableHost(byte[] compiledPackage, CpuTopologyJournalOptions journal,
            uint maxActivePerTemplate = 32, ulong memoryBudgetBytesPerTemplate = 4 * 1024 * 1024,
            uint eventCapacity = 128, uint instructionBudget = 10000)
            : base(compiledPackage, journal, maxActivePerTemplate, memoryBudgetBytesPerTemplate,
                eventCapacity, instructionBudget) { }
    }
}
