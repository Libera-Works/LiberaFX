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
                private LiberaFxPackageNames names = new LiberaFxPackageNames();
                /// <summary>#593: for a host that was made without the bytes: it shares the texts of this package.</summary>
                internal void UseNamesOf(byte[] package) => names = LiberaFxPackageNames.Of(package);
                // Every host option (libera_spawnable_host_create_ex), e.g. the topology backend (#88).
                internal NativeSpawnableHostBase(byte[] compiledPackage, SpawnableHostOptions options)
                {
                    if (compiledPackage == null) throw new ArgumentNullException(nameof(compiledPackage));
                    NativeAbi.ValidateLayout();
                    if (Native.libera_abi_version() != 1) throw new NotSupportedException("LiberaFx ABI version mismatch.");
                    options.structSize = (uint)Marshal.SizeOf<SpawnableHostOptions>();
                    UseNamesOf(compiledPackage);
                    fixed (byte* bytes = compiledPackage)
                    {
                        NativeInstance.Check(PreparedNative.libera_spawnable_host_create_ex(bytes,
                            (ulong)compiledPackage.LongLength, ref options, out handle));
                    }
                }
                public NativeSpawnableHostBase(byte[] compiledPackage, uint maxActivePerTemplate = 0,
                    ulong memoryBudgetBytesPerTemplate = 0, uint eventCapacity = 128,
                    uint instructionBudget = 10000)
                {
                    if (compiledPackage == null) throw new ArgumentNullException(nameof(compiledPackage));
                    NativeAbi.ValidateLayout();
                    if (Native.libera_abi_version() != 1) throw new NotSupportedException("LiberaFx ABI version mismatch.");
                    UseNamesOf(compiledPackage);
                    fixed (byte* bytes = compiledPackage)
                    {
                        NativeInstance.Check(Native.libera_spawnable_host_create(bytes,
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

                /// <summary>#368: the seconds a scope has run at the last advance (containerId null: the effect), what Time in
                /// its Render Graphs reads.</summary>
                internal double ScopeAge(byte[] containerId, ulong instance)
                {
                    fixed (byte* container = containerId)
                    {
                        NativeInstance.Check(Native.libera_spawnable_host_scope_age(Alive, containerId == null ? 0u : 1u, container,
                            containerId == null ? 0 : instance, out var seconds));
                        return seconds;
                    }
                }

                public NativeResult SetHostQuality(HostQualitySnapshot snapshot)
                {
                    var result = Native.libera_spawnable_host_set_quality(Alive, (byte)snapshot.Availability,
                        (byte)snapshot.Tier, (byte)snapshot.Source, snapshot.FrameSerial);
                    if (result == NativeResult.Ok) HostQuality = snapshot;
                    return result;
                }

                // The renderer last reported (#391); LiberaFxGraphics gives the same object while nothing changes.
                private string renderer;

                /// <summary>#391: the renderer in use, by its id in the engine definition.</summary>
                internal NativeResult SetRenderer(string id, out bool changed)
                {
                    changed = !ReferenceEquals(id, renderer);
                    if (!changed) return NativeResult.Ok;
                    var result = NativeResult.Ok;
                    fixed (byte* name = System.Text.Encoding.UTF8.GetBytes(id + "\0"))
                        result = Native.libera_spawnable_host_set_renderer(Alive, name);
                    if (result == NativeResult.Ok) renderer = id;
                    return result;
                }

                /// <summary>#391: the Feature Level of that renderer in this package (1 to 3; 0 = none).</summary>
                internal int FeatureLevel =>
                    Native.libera_spawnable_host_feature_level(Alive, out var level) == NativeResult.Ok ? (int)level : 0;

                internal NativeResult GetRendererWarning(out string warning)
                {
                    warning = "";
                    var result = Native.libera_spawnable_host_copy_renderer_warning(Alive, null, 0, out var byteCount);
                    if (result != NativeResult.Ok || byteCount == 0) return result;
                    var bytes = new byte[checked((int)byteCount)];
                    fixed (byte* destination = bytes)
                        result = Native.libera_spawnable_host_copy_renderer_warning(Alive, destination, byteCount, out byteCount);
                    if (result == NativeResult.Ok) warning = System.Text.Encoding.UTF8.GetString(bytes);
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

                public NativeResult FireGameSignal(LiberaFxName name)
                {
                    return Native.libera_spawnable_host_fire_game_signal_by_id(Alive, name.Id);
                }

                public NativeResult FireGameSignal(string name) =>
                    name == null ? NativeResult.InvalidArgument : FireGameSignal(new LiberaFxName(name));

                // #196: a signal that carries a value. kind null: the values as they are (effect space, colours,
                // scalars); otherwise host coordinates converted once with the coordinate basis.
                public NativeResult FireGameSignal(LiberaFxName name, double[] values, SpatialValueKind? kind = null)
                {
                    if (values == null) return NativeResult.InvalidArgument;
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_fire_game_signal_value_by_id(Alive, name.Id,
                            kind.HasValue ? (uint)kind.Value : SignalValueNumeric, lanes, (uint)values.Length);
                }

                public NativeResult FireGameSignal(string name, double[] values, SpatialValueKind? kind = null) =>
                    name == null ? NativeResult.InvalidArgument : FireGameSignal(new LiberaFxName(name), values, kind);

                public const uint SignalValueNumeric = 0xFFFFFFFFu;

                public NativeResult SetGameProperty(LiberaFxName name, double[] values)
                {
                    if (values == null) return NativeResult.InvalidArgument;
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_set_game_property_by_id(Alive, name.Id, lanes, (uint)values.Length);
                }

                public NativeResult SetGameProperty(string name, double[] values) =>
                    name == null ? NativeResult.InvalidArgument : SetGameProperty(new LiberaFxName(name), values);

                /// <summary>#290: a root property in effect space: an Input Property's value now, an Output Property's of the last step.</summary>
                public NativeResult GetGameProperty(LiberaFxName name, out double[] values)
                {
                    values = null;
                    var lanes = stackalloc double[16];
                    uint width;
                    NativeResult result;
                    result = Native.libera_spawnable_host_get_game_property_by_id(Alive, name.Id, lanes, out width);
                    if (result != NativeResult.Ok) return result;
                    values = new double[Math.Min(width, 16u)];
                    for (var index = 0; index < values.Length; ++index) values[index] = lanes[index];
                    return result;
                }

                public NativeResult GetGameProperty(string name, out double[] values)
                {
                    values = null;
                    return name == null ? NativeResult.InvalidArgument : GetGameProperty(new LiberaFxName(name), out values);
                }

                /// <summary>#424: what this placed effect starts the property with; null: the package's Initial value again.</summary>
                public NativeResult SetStartGameProperty(string name, double[] values)
                {
                    if (name == null) return NativeResult.InvalidArgument;
                    fixed (byte* pointer = LiberaFxPackageNames.Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_set_start_game_property(Alive, pointer, lanes, (uint)(values?.Length ?? 0));
                }

                /// <summary>#290: a root Input Property goes back to the package's value.</summary>
                public NativeResult ClearGameProperty(LiberaFxName name)
                {
                    return Native.libera_spawnable_host_clear_game_property_by_id(Alive, name.Id);
                }

                public NativeResult ClearGameProperty(string name) =>
                    name == null ? NativeResult.InvalidArgument : ClearGameProperty(new LiberaFxName(name));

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
                // #213: the root instance's seed (set before the first advance; until then the effect's own) and the seed in use.
                public NativeResult SetSeed(uint seed) => Native.libera_spawnable_host_set_seed(Alive, seed);
                // #416: the number drawn for the systems set to Truly Random, after SetSeed; and what the GPU program of a system gets.
                public NativeResult SetTrulyRandomSeed(uint seed) => Native.libera_spawnable_host_set_truly_random_seed(Alive, seed);
                public NativeResult SystemSeed(byte[] systemId, uint instanceSeed, out uint seed) =>
                    Native.libera_spawnable_host_system_seed(Alive, systemId, instanceSeed, out seed);
                public NativeResult InstanceSeed(out uint seed) => Native.libera_spawnable_host_instance_seed(Alive, out seed);

                // #103 Engine Mesh Point Sets: the mesh identities the package's Point Sets need.
                // #192: why a Point Set is empty: the next text, given once; false when there is none.
                public bool NextPointSetMessage(out string text)
                {
                    text = null;
                    if (Native.libera_spawnable_host_point_set_message(Alive, null, 0, out var bytes) != NativeResult.InsufficientWork) return false;
                    var buffer = new byte[bytes];
                    fixed (byte* pointer = buffer)
                        if (Native.libera_spawnable_host_point_set_message(Alive, pointer, bytes, out bytes) != NativeResult.Ok) return false;
                    text = System.Text.Encoding.UTF8.GetString(buffer, 0, (int)bytes);
                    return true;
                }

                public NativeResult GetPointSetMeshIdentities(out string[] identities) => ReadIdentities(false, out identities);
                public NativeResult GetPointSetSkinnedMeshIdentities(out string[] identities) => ReadIdentities(true, out identities);

                // #105 Engine Spline slots (with the most splines each) and External Points slots.
                // Asked every step (#593): the same arrays come back while Core says the same.
                private byte[] curveSlotText = Array.Empty<byte>();
                private string[] curveSlots = Array.Empty<string>();
                private uint[] curveSlotMaxima = Array.Empty<uint>();
                public NativeResult GetPointSetCurveSlots(out string[] slots, out uint[] maxima)
                {
                    slots = Array.Empty<string>();
                    maxima = Array.Empty<uint>();
                    var result = Native.libera_spawnable_host_point_set_curve_slots(Alive, null, 0, null, 0, out var bytes, out var count);
                    if (result == NativeResult.Ok || result != NativeResult.InsufficientWork) return result;
                    if (bytes == curveSlotText.Length && bytes <= 1024 && count == curveSlots.Length && count <= 64)
                    {
                        var text = stackalloc byte[(int)bytes];
                        var numbers = stackalloc uint[(int)count];
                        result = Native.libera_spawnable_host_point_set_curve_slots(Alive, text, bytes, numbers, count, out bytes, out count);
                        if (result != NativeResult.Ok) return result;
                        if (new ReadOnlySpan<byte>(text, curveSlotText.Length).SequenceEqual(curveSlotText) &&
                            new ReadOnlySpan<uint>(numbers, curveSlotMaxima.Length).SequenceEqual(curveSlotMaxima))
                        {
                            slots = curveSlots;
                            maxima = curveSlotMaxima;
                            return result;
                        }
                    }
                    var buffer = new byte[bytes];
                    var most = new uint[count];
                    fixed (byte* pointer = buffer)
                    fixed (uint* mostPointer = most)
                        result = Native.libera_spawnable_host_point_set_curve_slots(Alive, pointer, bytes, mostPointer, count, out bytes, out count);
                    if (result != NativeResult.Ok) return result;
                    slots = SplitNames(buffer);
                    maxima = most;
                    if (slots.Length != maxima.Length) return NativeResult.InvalidArgument;
                    curveSlotText = buffer;
                    curveSlots = slots;
                    curveSlotMaxima = maxima;
                    return result;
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

                // #165: a slot and the list the effect brings for it, one after the other.
                public NativeResult GetPointSetBoneSlots(out string[] slotsAndLists)
                {
                    slotsAndLists = Array.Empty<string>();
                    var result = Native.libera_spawnable_host_point_set_bone_slots(Alive, null, 0, out var bytes, out var count);
                    if (result == NativeResult.Ok || result != NativeResult.InsufficientWork) return result;
                    var buffer = new byte[bytes];
                    fixed (byte* pointer = buffer)
                        result = Native.libera_spawnable_host_point_set_bone_slots(Alive, pointer, bytes, out bytes, out count);
                    if (result == NativeResult.Ok) slotsAndLists = SplitNames(buffer);
                    return slotsAndLists.Length == count * 2 ? result : NativeResult.InvalidArgument;
                }

                // 16 floats a knot (position, arrive and leave offsets, up, roll, scale), host space; null clears.
                public NativeResult SetPointSetCurve(string slot, uint index, bool closed, float[] knots)
                {
                    if (slot == null || (knots != null && knots.Length % 16 != 0)) return NativeResult.InvalidArgument;
                    fixed (byte* namePointer = LiberaFxPackageNames.Text(slot, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                    fixed (float* knotPointer = knots)
                        return Native.libera_spawnable_host_set_point_set_curve(Alive, namePointer, index, 0, closed ? 1u : 0u,
                            knots == null || knots.Length == 0 ? null : knotPointer, knots == null ? 0u : (uint)(knots.Length / 16));
                }

                // 18 floats a point, like a mesh vertex, host space.
                public NativeResult SetPointSetPoints(string slot, float[] vertices)
                {
                    if (slot == null || vertices == null || vertices.Length % 18 != 0) return NativeResult.InvalidArgument;
                    fixed (byte* namePointer = LiberaFxPackageNames.Text(slot, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                    fixed (float* vertexPointer = vertices)
                        return Native.libera_spawnable_host_set_point_set_points(Alive, namePointer,
                            vertices.Length == 0 ? null : vertexPointer, (uint)(vertices.Length / 18));
                }

                // #165 bones and sockets: `bones` gets one entry a point, the index of its name or uint.MaxValue when it is
                // missing; `message` what the user should know, "" when there is nothing new.
                public NativeResult SetPointSetBones(string slot, string list, System.Collections.Generic.IReadOnlyList<string> names, out uint[] bones, out string message)
                {
                    bones = Array.Empty<uint>();
                    message = "";
                    if (slot == null || list == null || names == null) return NativeResult.InvalidArgument;
                    var slotBytes = System.Text.Encoding.UTF8.GetBytes(slot + "\0");
                    var listBytes = System.Text.Encoding.UTF8.GetBytes(list + "\0");
                    var text = new System.Text.StringBuilder();
                    foreach (var item in names) text.Append(item).Append('\0');
                    var nameBytes = System.Text.Encoding.UTF8.GetBytes(text.ToString());
                    var chosen = new uint[256];
                    var said = new byte[8192];
                    uint count;
                    fixed (byte* slotPointer = slotBytes, listPointer = listBytes, namePointer = nameBytes, saidPointer = said)
                    fixed (uint* chosenPointer = chosen)
                    {
                        var result = Native.libera_spawnable_host_set_point_set_bones(Alive, slotPointer, listPointer, namePointer,
                            (uint)nameBytes.Length, chosenPointer, out count, saidPointer, (uint)said.Length);
                        if (result != NativeResult.Ok) return result;
                    }
                    Array.Resize(ref chosen, (int)count);
                    bones = chosen;
                    message = System.Text.Encoding.UTF8.GetString(said, 0, Array.IndexOf(said, (byte)0));
                    return NativeResult.Ok;
                }

                // 12 floats a point: a row-major 3x4 matrix, bone to owner, host space. slot: UTF-8 with a zero at the end, kept
                // by the caller, because this runs every step. bones, rest: only when PointSetBoneTurns says so, else null; the
                // same matrices of the bone that each point hangs on, now and in the rest pose.
                public NativeResult SetPointSetBonePose(byte[] slot, float[] matrices, float[] bones = null, float[] rest = null)
                {
                    if (bones != null && (matrices == null || bones.Length != matrices.Length) || rest != null && (matrices == null || rest.Length != matrices.Length))
                        return NativeResult.InvalidArgument;
                    if (slot == null || slot.Length == 0 || slot[slot.Length - 1] != 0 || matrices == null || matrices.Length % 12 != 0)
                        return NativeResult.InvalidArgument;
                    fixed (byte* namePointer = slot)
                    fixed (float* matrixPointer = matrices, bonePointer = bones, restPointer = rest)
                        return Native.libera_spawnable_host_set_point_set_bone_pose(Alive, namePointer, matrixPointer, (uint)(matrices.Length / 12),
                            bonePointer, restPointer);
                }

                // #165: does a Point Set of the slot read how far its bones have turned since the rest pose? Asked after SetPointSetBones.
                public NativeResult PointSetBoneTurns(byte[] slot, out bool wanted)
                {
                    wanted = false;
                    if (slot == null || slot.Length == 0 || slot[slot.Length - 1] != 0) return NativeResult.InvalidArgument;
                    fixed (byte* namePointer = slot)
                    {
                        var result = Native.libera_spawnable_host_point_set_bone_turns(Alive, namePointer, out var value);
                        wanted = value != 0;
                        return result;
                    }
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
                    fixed (byte* namePointer = LiberaFxPackageNames.Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                    fixed (float* weightPointer = weights)
                        return Native.libera_spawnable_host_set_point_set_mesh_morph_weights(Alive, namePointer, weightPointer, morphCount);
                }

                public NativeResult SetPointSetMeshPose(string identity, float[] matrices, uint boneCount)
                {
                    if (identity == null || matrices == null) return NativeResult.InvalidArgument;
                    fixed (byte* namePointer = LiberaFxPackageNames.Text(identity, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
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

                // #437: 32 floats, the birth rows of a GPU system for a step of the last advance (all zero: not spread).
                internal NativeResult ReadGpuBirthSpread(byte[] containerId, ulong instance, byte[] systemId, uint step, float* rows)
                {
                    if (systemId == null || systemId.Length != 16 || (containerId != null && containerId.Length != 16)) return NativeResult.InvalidArgument;
                    fixed (byte* container = containerId)
                    fixed (byte* system = systemId)
                        return Native.libera_spawnable_host_gpu_birth_spread(Alive, container, instance, system, step, rows, out _);
                }

                public NativeResult SetGameSpatialProperty(LiberaFxName name, SpatialValueKind kind, double[] values)
                {
                    if (values == null) return NativeResult.InvalidArgument;
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_set_game_spatial_property_by_id(Alive, name.Id, (uint)kind, lanes, (uint)values.Length);
                }

                public NativeResult SetGameSpatialProperty(string name, SpatialValueKind kind, double[] values) =>
                    name == null ? NativeResult.InvalidArgument : SetGameSpatialProperty(new LiberaFxName(name), kind, values);

                public NativeResult GetInstanceTarget(byte[] container, ulong instance, out ulong generation)
                {
                    generation = 0;
                    if (container == null || container.Length != 16 || instance == 0) return NativeResult.InvalidArgument;
                    fixed (byte* id = container)
                        return Native.libera_spawnable_host_instance_target(Alive, id, instance, out generation);
                }

                public NativeResult SetInstanceProperty(ulong generation, byte[] container, ulong instance,
                    LiberaFxName name, double[] values)
                {
                    if (container == null || container.Length != 16 || values == null) return NativeResult.InvalidArgument;
                    fixed (byte* id = container)
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_set_instance_property_by_id(
                            Alive, generation, id, instance, name.Id, lanes, (uint)values.Length);
                }

                public NativeResult SetInstanceProperty(ulong generation, byte[] container, ulong instance,
                    string name, double[] values) =>
                    name == null || name.IndexOf('\0') >= 0 ? NativeResult.InvalidArgument :
                        SetInstanceProperty(generation, container, instance, new LiberaFxName(name), values);

                public NativeResult GetInstanceProperty(ulong generation, byte[] container, ulong instance,
                    LiberaFxName name, out double[] values)
                {
                    values = null;
                    if (container == null || container.Length != 16) return NativeResult.InvalidArgument;
                    var lanes = new double[16];
                    NativeResult result;
                    uint width;
                    fixed (byte* id = container)
                    fixed (double* output = lanes)
                        result = Native.libera_spawnable_host_get_instance_property_by_id(
                            Alive, generation, id, instance, name.Id, output, out width);
                    if (result != NativeResult.Ok) return result;
                    if (width > 16) return NativeResult.InvalidBinary;
                    values = new double[width];
                    Array.Copy(lanes, values, (int)width);
                    return NativeResult.Ok;
                }

                public NativeResult GetInstanceProperty(ulong generation, byte[] container, ulong instance,
                    string name, out double[] values)
                {
                    values = null;
                    return name == null || name.IndexOf('\0') >= 0 ? NativeResult.InvalidArgument :
                        GetInstanceProperty(generation, container, instance, new LiberaFxName(name), out values);
                }

                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, LiberaFxName name)
                {
                    if (container == null || container.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* id = container)
                        return Native.libera_spawnable_host_fire_instance_signal_by_id(Alive, generation, id, instance, name.Id);
                }

                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, string name) =>
                    name == null || name.IndexOf('\0') >= 0 ? NativeResult.InvalidArgument :
                        FireInstanceSignal(generation, container, instance, new LiberaFxName(name));

                // #196: an Instance Input Signal with a value; kind as FireGameSignal.
                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, LiberaFxName name,
                    double[] values, SpatialValueKind? kind = null)
                {
                    if (container == null || container.Length != 16 || values == null) return NativeResult.InvalidArgument;
                    fixed (byte* id = container)
                    fixed (double* lanes = values)
                        return Native.libera_spawnable_host_fire_instance_signal_value_by_id(Alive, generation, id, instance, name.Id,
                            kind.HasValue ? (uint)kind.Value : SignalValueNumeric, lanes, (uint)values.Length);
                }

                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, string name,
                    double[] values, SpatialValueKind? kind = null) =>
                    name == null || name.IndexOf('\0') >= 0 ? NativeResult.InvalidArgument :
                        FireInstanceSignal(generation, container, instance, new LiberaFxName(name), values, kind);

                public NativeResult GetInstanceGameIoPortName(byte[] container, uint index, out string name)
                {
                    var result = GetInstanceGameIoPort(container, index, out var port);
                    name = result == NativeResult.Ok ? port.Text : null;
                    return result;
                }

                internal NativeResult GetInstanceGameIoPort(byte[] container, uint index, out LiberaFxName name)
                {
                    name = default;
                    if (container == null || container.Length != 16) return NativeResult.InvalidArgument;
                    var current = Alive;
                    if (names.InstancePort(container, index, out name)) return NativeResult.Ok;
                    fixed (byte* id = container)
                    {
                        var result = Native.libera_spawnable_host_copy_instance_game_io_port_name(
                            current, id, index, null, 0, out var length);
                        if (result != NativeResult.Ok) return result;
                        if (length > 128) return NativeResult.InvalidBinary;
                        var bytes = new byte[(int)length];
                        fixed (byte* destination = bytes)
                            result = Native.libera_spawnable_host_copy_instance_game_io_port_name(
                                current, id, index, destination, length, out length);
                        if (result == NativeResult.Ok) names.AddInstancePort(container, index, name = new LiberaFxName(StrictUtf8.GetString(bytes)));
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
                // #479: the edges of this scope's Point Set for a GPU ribbon; rows is null while they are the ones of `revision`.
                internal NativeResult SurfaceRows(byte[] containerId, ulong instance, uint set, ref ulong revision, out uint points, out float[] rows)
                {
                    points = 0;
                    rows = null;
                    var containerBytes = containerId ?? CpuRootScopeContainer;
                    if (containerBytes.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* container = containerBytes)
                    {
                        var result = Native.libera_spawnable_host_surface_rows(Alive, container, instance, set, revision, null, 0, out var now, out points, out var count);
                        if (result != NativeResult.Ok || now == revision || now == 0) return result;
                        rows = new float[count];
                        fixed (float* output = rows)
                            result = Native.libera_spawnable_host_surface_rows(Alive, container, instance, set, revision, output, count, out now, out points, out _);
                        revision = now;
                        return result;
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

                /// <summary>#394: false when neither PopEvent nor PopGameIoEvent would give anything or do anything.</summary>
                public bool HasDeliveries => Native.libera_spawnable_host_deliveries(Alive, out var marks) != NativeResult.Ok || marks != 0;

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

                public NativeResult PopGameIoEvent(out LiberaFxGameIoEvent value)
                {
                    var result = Native.libera_spawnable_host_next_game_io_event(Alive, out var item, out var has);
                    if (result != NativeResult.Ok) { value = null; return result; }
                    if (has == 0) { value = null; return NativeResult.Ok; }
                    var container = new byte[16];
                    byte* containerSource = item.ContainerId;
                    fixed (byte* destination = container)
                        Buffer.MemoryCopy(containerSource, destination, 16, 16);
                    LiberaFxName portName;
                    if (item.InstanceId != 0)
                    {
                        result = GetInstanceGameIoPort(container, item.PortIndex, out portName);
                        if (result != NativeResult.Ok) { value = null; return result; }
                    }
                    else
                    {
                        result = GetGameIoPort(item.PortIndex, out portName);
                        if (result != NativeResult.Ok) { value = null; return result; }
                    }
                    var lanes = new double[16];
                    double* valuesSource = item.Values;
                    fixed (double* destination = lanes)
                        Buffer.MemoryCopy(valuesSource, destination, 16 * sizeof(double), 16 * sizeof(double));
                    value = new LiberaFxGameIoEvent(container, item.InstanceId, item.PortIndex,
                        item.Kind, item.Width, item.IsColor != 0, lanes, portName,
                        CoordinateBasis.Convert(SpatialValueKind.Position, true, new[] { item.Position[0], item.Position[1], item.Position[2] }), item);
                    return NativeResult.Ok;
                }

                /// <summary>#290: an Output Property as it was in the step that sent the event's Output Signal.</summary>
                internal NativeResult GetEventProperty(in NativeGameIoEvent item, string name, out double[] values)
                {
                    values = null;
                    if (name == null) return NativeResult.InvalidArgument;
                    var lanes = stackalloc double[16];
                    uint width;
                    NativeResult result;
                    fixed (NativeGameIoEvent* source = &item)
                    fixed (byte* pointer = LiberaFxPackageNames.Text(name, stackalloc byte[LiberaFxPackageNames.TextRoom], Encoding.UTF8))
                        result = Native.libera_spawnable_host_game_io_event_property(Alive, source, pointer, lanes, out width);
                    if (result != NativeResult.Ok) return result;
                    values = new double[Math.Min(width, 16u)];
                    for (var index = 0; index < values.Length; ++index) values[index] = lanes[index];
                    return result;
                }

                /// <summary>#290: the names that this effect's Output Signal events can have, its instances' too.</summary>
                internal NativeResult GetOutputSignalNames(out string[] names)
                {
                    names = Array.Empty<string>();
                    var result = Native.libera_spawnable_host_copy_output_signal_names(Alive, null, 0, out var byteCount);
                    if (result != NativeResult.Ok || byteCount == 0) return result;
                    if (byteCount > int.MaxValue) return NativeResult.OutOfMemory;
                    var bytes = new byte[(int)byteCount];
                    fixed (byte* destination = bytes)
                        result = Native.libera_spawnable_host_copy_output_signal_names(Alive, destination, byteCount, out byteCount);
                    if (result == NativeResult.Ok) names = System.Text.Encoding.UTF8.GetString(bytes).Split('\n');
                    return result;
                }

                /// <summary>#390: what a run without a graphics device leaves empty for this effect; empty: nothing.</summary>
                internal NativeResult GetNoGraphicsWarning(out string warning)
                {
                    warning = "";
                    var result = Native.libera_spawnable_host_copy_no_graphics_warning(Alive, null, 0, out var byteCount);
                    if (result != NativeResult.Ok || byteCount == 0) return result;
                    if (byteCount > int.MaxValue) return NativeResult.OutOfMemory;
                    var bytes = new byte[(int)byteCount];
                    fixed (byte* destination = bytes)
                        result = Native.libera_spawnable_host_copy_no_graphics_warning(Alive, destination, byteCount, out byteCount);
                    if (result == NativeResult.Ok) warning = System.Text.Encoding.UTF8.GetString(bytes);
                    return result;
                }

                public NativeResult GetGameIoPortName(uint index, out string name)
                {
                    var result = GetGameIoPort(index, out var port);
                    name = result == NativeResult.Ok ? port.Text : null;
                    return result;
                }

                internal NativeResult GetGameIoPort(uint index, out LiberaFxName name)
                {
                    var current = Alive;
                    if (names.Port(index, out name)) return NativeResult.Ok;
                    var result = Native.libera_spawnable_host_copy_game_io_port_name(
                        current, index, null, 0, out var byteCount);
                    if (result != NativeResult.Ok) return result;
                    if (byteCount > int.MaxValue) return NativeResult.OutOfMemory;
                    var bytes = new byte[(int)byteCount];
                    fixed (byte* destination = bytes)
                        result = Native.libera_spawnable_host_copy_game_io_port_name(
                            current, index, destination, byteCount, out byteCount);
                    if (result != NativeResult.Ok) return result;
                    try { name = new LiberaFxName(StrictUtf8.GetString(bytes)); }
                    catch (DecoderFallbackException) { return NativeResult.InvalidBinary; }
                    names.AddPort(index, name);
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
        public NativeSpawnableHost(byte[] compiledPackage, uint maxActivePerTemplate = 0,
            ulong memoryBudgetBytesPerTemplate = 0, uint eventCapacity = 128,
            uint instructionBudget = 10000)
            : base(compiledPackage, maxActivePerTemplate, memoryBudgetBytesPerTemplate,
                eventCapacity, instructionBudget) { }
    }
}
