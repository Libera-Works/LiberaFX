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
                private bool lent; // Core's player has it: it is not ours to release
                /// <summary>#574: Core's player owns the host from now on. It can be called until Core gives the host back; from then on
                /// each call answers InvalidHandle.</summary>
                internal bool IsLent => lent;
                internal void GiveToPlayer()
                {
                    lent = true;
                    GC.SuppressFinalize(this);
                }
                private LiberaFxPackageNames names = new LiberaFxPackageNames();
                /// <summary>#593: for a host that was made without the bytes: it shares the texts of this package.</summary>
                internal void UseNamesOf(byte[] package) => names = LiberaFxPackageNames.Of(package);
                // Every host option (libera_spawnable_host_create_ex), e.g. the topology backend (#88).
                internal NativeSpawnableHostBase(byte[] compiledPackage, NativeSpawnableHostOptions options)
                {
                    if (compiledPackage == null) throw new ArgumentNullException(nameof(compiledPackage));
                    NativeAbi.ValidateLayout();
                    if (LiberaNative.libera_abi_version() != 1) throw new NotSupportedException("LiberaFx ABI version mismatch.");
                    options.structSize = (uint)Marshal.SizeOf<NativeSpawnableHostOptions>();
                    UseNamesOf(compiledPackage);
                    fixed (byte* bytes = compiledPackage)
                    {
                        NativeInstance.Check(LiberaNative.libera_spawnable_host_create_ex(bytes,
                            (ulong)compiledPackage.LongLength, &options, out handle));
                    }
                }
                public NativeSpawnableHostBase(byte[] compiledPackage, uint maxActivePerTemplate = 0,
                    ulong memoryBudgetBytesPerTemplate = 0, uint eventCapacity = 128,
                    uint instructionBudget = 10000)
                {
                    if (compiledPackage == null) throw new ArgumentNullException(nameof(compiledPackage));
                    NativeAbi.ValidateLayout();
                    if (LiberaNative.libera_abi_version() != 1) throw new NotSupportedException("LiberaFx ABI version mismatch.");
                    UseNamesOf(compiledPackage);
                    fixed (byte* bytes = compiledPackage)
                    {
                        NativeInstance.Check(LiberaNative.libera_spawnable_host_create(bytes,
                            (ulong)compiledPackage.LongLength, maxActivePerTemplate,
                            memoryBudgetBytesPerTemplate, eventCapacity, instructionBudget, out handle));
                    }
                }

                private ulong Alive => handle != 0 ? handle : throw new ObjectDisposedException(nameof(NativeSpawnableHostBase));

                // Core's functions for this host (LiberaCalls.generated.cs). A wrong length is refused there, before the host is asked for.
                private NativeHostCalls Core => new NativeHostCalls(this);

                private static NativeResult Text(NativeResult result, byte[] bytes, out string text)
                {
                    text = result == NativeResult.Ok ? Encoding.UTF8.GetString(bytes) : "";
                    return result;
                }

                private static NativeResult Names(NativeResult result, byte[] bytes, out string[] names)
                {
                    names = result == NativeResult.Ok ? SplitNames(bytes) : Array.Empty<string>();
                    return result;
                }

                public NativeResult Advance(double time, double frameDelta) => Core.Advance(time, frameDelta);

                /// <summary>#109 counted drops of CPU particles since the host started.</summary>
                public NativeResult CpuParticleDrops(out ulong spawns, out ulong events, out ulong signals) => Core.CpuParticleDrops(out spawns, out events, out signals);

                // #109: the last snapshot the host accepted (Unprovided before the first). CPU Render Graphs read it so
                // Scalability / Quality Tier follow the same tier as the simulation (LiberaFxRenderGraph.SetQuality).
                internal HostQualitySnapshot HostQuality { get; private set; }

                /// <summary>#290: what the effect's Finish State nodes read, as of the last advance.</summary>
                public HostFinishState FinishState
                {
                    get
                    {
                        var values = stackalloc double[3];
                        NativeInstance.Check(Core.FinishState(values));
                        return new HostFinishState(values[0] != 0, values[1], values[2], values[0] == 2);
                    }
                }

                /// <summary>#368, #562: the clocks of a scope at the last advance (containerId null: the effect), what Time and the
                /// ages in its Render Graphs read.</summary>
                internal NativeScopeClock ScopeClock(byte[] containerId, ulong instance)
                {
                    NativeInstance.Check(Core.ScopeClock(containerId == null ? 0u : 1u, containerId, containerId == null ? 0 : instance, out var clock));
                    return clock;
                }

                public NativeResult SetHostQuality(HostQualitySnapshot snapshot)
                {
                    var result = Core.SetQuality((byte)snapshot.Availability, (byte)snapshot.Tier, (byte)snapshot.Source, snapshot.FrameSerial);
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
                    var result = Core.SetRenderer(id ?? "");
                    if (result == NativeResult.Ok) renderer = id;
                    return result;
                }

                /// <summary>#391: the Feature Level of that renderer in this package (1 to 3; 0 = none).</summary>
                internal int FeatureLevel => Core.FeatureLevel(out var level) == NativeResult.Ok ? (int)level : 0;

                internal NativeResult GetRendererWarning(out string warning) => Text(Core.CopyRendererWarning(out var bytes), bytes, out warning);

                /// <summary>#146: the tier the quality nodes read (the game's, else the project's default; -1 = High).</summary>
                public int QualityTier() => Core.QualityTier(out var tier) == NativeResult.Ok ? tier : -1;

                /// <summary>#231: whether the GPU Particle system (its 16-byte node id) of a scope (container null: the root)
                /// is set to Stop and off at the host's quality tier; the scope then skips and clears it.</summary>
                internal bool GpuSystemStopped(byte[] containerId, byte[] system) =>
                    Core.GpuSystemStopped(containerId, system, out var stopped) == NativeResult.Ok && stopped != 0;

                public NativeResult DispatchSignal(string nodeGuid) => Core.DispatchSignal(new NativeSignal(nodeGuid).Id);

                public NativeResult SetNodeParameter(string containerGuid, string nodeGuid,
                    uint inputSlot, uint component, bool isInt32, int intValue, double floatValue) =>
                    Core.SetNodeParameter(string.IsNullOrEmpty(containerGuid) ? RootScope : new NativeSignal(containerGuid).Id, new NativeSignal(nodeGuid).Id,
                        inputSlot, component, isInt32 ? (byte)1 : (byte)0, intValue, floatValue);

                public NativeResult ApplyParameterDelta(byte[] jsonUtf8) =>
                    jsonUtf8 == null || jsonUtf8.Length == 0 ? NativeResult.InvalidArgument : Core.ApplyParameterDelta(jsonUtf8);

                public NativeResult FireGameSignal(LiberaFxName name) => Core.FireGameSignalById(name.Id);

                public NativeResult FireGameSignal(string name) =>
                    name == null ? NativeResult.InvalidArgument : FireGameSignal(new LiberaFxName(name));

                // #196: a signal that carries a value. kind null: the values as they are (effect space, colours,
                // scalars); otherwise host coordinates converted once with the coordinate basis.
                public NativeResult FireGameSignal(LiberaFxName name, double[] values, SpatialValueKind? kind = null) => values == null
                    ? NativeResult.InvalidArgument : Core.FireGameSignalValueById(name.Id, kind.HasValue ? (uint)kind.Value : SignalValueNumeric, values);

                public NativeResult FireGameSignal(string name, double[] values, SpatialValueKind? kind = null) =>
                    name == null ? NativeResult.InvalidArgument : FireGameSignal(new LiberaFxName(name), values, kind);

                public const uint SignalValueNumeric = 0xFFFFFFFFu;

                public NativeResult SetGameProperty(LiberaFxName name, double[] values) =>
                    values == null ? NativeResult.InvalidArgument : Core.SetGamePropertyById(name.Id, values);

                public NativeResult SetGameProperty(string name, double[] values) =>
                    name == null ? NativeResult.InvalidArgument : SetGameProperty(new LiberaFxName(name), values);

                /// <summary>#290: a root property in effect space: an Input Property's value now, an Output Property's of the last step.</summary>
                public NativeResult GetGameProperty(LiberaFxName name, out double[] values)
                {
                    values = null;
                    var lanes = stackalloc double[16];
                    var result = Core.GetGamePropertyById(name.Id, lanes, out var width);
                    if (result == NativeResult.Ok) values = new ReadOnlySpan<double>(lanes, (int)Math.Min(width, 16u)).ToArray();
                    return result;
                }

                public NativeResult GetGameProperty(string name, out double[] values)
                {
                    values = null;
                    return name == null ? NativeResult.InvalidArgument : GetGameProperty(new LiberaFxName(name), out values);
                }

                /// <summary>#424: what this placed effect starts the property with; null: the package's Initial value again.</summary>
                public NativeResult SetStartGameProperty(string name, double[] values) =>
                    name == null ? NativeResult.InvalidArgument : Core.SetStartGameProperty(name, values);

                /// <summary>#290: a root Input Property goes back to the package's value.</summary>
                public NativeResult ClearGameProperty(LiberaFxName name) => Core.ClearGamePropertyById(name.Id);

                public NativeResult ClearGameProperty(string name) =>
                    name == null ? NativeResult.InvalidArgument : ClearGameProperty(new LiberaFxName(name));

                // #144 stage 5: the owner's world transform, a 3x4 (12 lanes) or a 4x4 (16; row 3 ignored), host
                // coordinates in double. The first one before the start fixes the instance origin O.
                public NativeResult SetOwnerMatrix(double[] values)
                {
                    if (values == null || (values.Length != 12 && values.Length != 16)) return NativeResult.InvalidArgument;
                    fixed (double* lanes = values) return LiberaNative.libera_spawnable_host_set_owner_matrix(Alive, lanes);
                }

                public NativeResult SetGameProperty(string name, bool value) =>
                    SetGameProperty(name, new double[] { value ? 1 : 0 });

                public CoordinateBasis CoordinateBasis { get; private set; } = CoordinateBasis.Unity;
                public NativeResult SetCoordinateBasis(CoordinateBasis basis)
                {
                    var result = Core.SetCoordinateBasis((NativeCoordinateBasis*)&basis);
                    if (result == NativeResult.Ok) { CoordinateBasis = basis; InvalidateOrigin(); }
                    return result;
                }
                public NativeResult SetTimeScale(double ratio) => Core.SetTimeScale(ratio);
                /// <summary>#257: valued signal firings accepted per frame (1 to 65536; the profile's signalValuesPerFrame).</summary>
                public NativeResult SetSignalValuesPerFrame(uint limit) => Core.SetSignalValuesPerFrame(limit);
                /// <summary>#263: the limit in use (shown next to the signalValueRejects counter).</summary>
                public NativeResult SignalValuesPerFrame(out uint limit) => Core.SignalValuesPerFrame(out limit);
                // #213: the root instance's seed (set before the first advance; until then the effect's own) and the seed in use.
                public NativeResult SetSeed(uint seed) => Core.SetSeed(seed);
                // #416: the number drawn for the systems set to Truly Random, after SetSeed; and what the GPU program of a system gets.
                public NativeResult SetTrulyRandomSeed(uint seed) => Core.SetTrulyRandomSeed(seed);
                public NativeResult SystemSeed(byte[] systemId, uint instanceSeed, out uint seed) => Core.SystemSeed(systemId, instanceSeed, out seed);
                public NativeResult InstanceSeed(out uint seed) => Core.InstanceSeed(out seed);

                // #103 Engine Mesh Point Sets: the mesh identities the package's Point Sets need.
                // #192: why a Point Set is empty: the next text, given once; false when there is none.
                public bool NextPointSetMessage(out string text)
                {
                    var given = Core.PointSetMessage(out var bytes) == NativeResult.Ok && bytes.Length > 0;
                    text = given ? Encoding.UTF8.GetString(bytes) : null;
                    return given;
                }

                public NativeResult GetPointSetMeshIdentities(out string[] identities) => Names(Core.PointSetMeshIdentities(out var bytes, out _), bytes, out identities);
                public NativeResult GetPointSetSkinnedMeshIdentities(out string[] identities) =>
                    Names(Core.PointSetSkinnedMeshIdentities(out var bytes, out _), bytes, out identities);

                // #105 Engine Spline slots (with the most splines each) and External Points slots.
                // Asked every step (#593): the same arrays come back while Core says the same.
                private byte[] curveSlotText = Array.Empty<byte>();
                private string[] curveSlots = Array.Empty<string>();
                private uint[] curveSlotMaxima = Array.Empty<uint>();
                public NativeResult GetPointSetCurveSlots(out string[] slots, out uint[] maxima)
                {
                    slots = Array.Empty<string>();
                    maxima = Array.Empty<uint>();
                    var result = LiberaNative.libera_spawnable_host_point_set_curve_slots(Alive, null, 0, null, 0, out var bytes, out var count);
                    if (result == NativeResult.Ok || result != NativeResult.InsufficientWork) return result;
                    if (bytes == curveSlotText.Length && bytes <= 1024 && count == curveSlots.Length && count <= 64)
                    {
                        var text = stackalloc byte[(int)bytes];
                        var numbers = stackalloc uint[(int)count];
                        result = LiberaNative.libera_spawnable_host_point_set_curve_slots(Alive, text, bytes, numbers, count, out bytes, out count);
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
                        result = LiberaNative.libera_spawnable_host_point_set_curve_slots(Alive, pointer, bytes, mostPointer, count, out bytes, out count);
                    if (result != NativeResult.Ok) return result;
                    slots = SplitNames(buffer);
                    maxima = most;
                    if (slots.Length != maxima.Length) return NativeResult.InvalidArgument;
                    curveSlotText = buffer;
                    curveSlots = slots;
                    curveSlotMaxima = maxima;
                    return result;
                }

                public NativeResult GetPointSetPointSlots(out string[] slots) => Names(Core.PointSetPointSlots(out var bytes, out _), bytes, out slots);

                // #165: a slot and the list the effect brings for it, one after the other.
                public NativeResult GetPointSetBoneSlots(out string[] slotsAndLists)
                {
                    var result = Names(Core.PointSetBoneSlots(out var bytes, out var count), bytes, out slotsAndLists);
                    return result != NativeResult.Ok || slotsAndLists.Length == count * 2 ? result : NativeResult.InvalidArgument;
                }

                // slot: a shared name (#593).
                // 16 floats a knot (position, arrive and leave offsets, up, roll, scale), host space; null clears.
                public NativeResult SetPointSetCurve(ulong slot, uint index, bool closed, float[] knots) => knots != null && knots.Length % 16 != 0
                    ? NativeResult.InvalidArgument : Core.SetPointSetCurveById(slot, index, 0, closed ? 1u : 0u, knots, (uint)(knots?.Length ?? 0) / 16);

                // 18 floats a point, like a mesh vertex, host space.
                public NativeResult SetPointSetPoints(ulong slot, float[] vertices)
                {
                    if (vertices == null || vertices.Length % 18 != 0) return NativeResult.InvalidArgument;
                    fixed (float* vertexPointer = vertices)
                        return LiberaNative.libera_spawnable_host_set_point_set_points_by_id(Alive, slot,
                            vertices.Length == 0 ? null : (NativeProceduralModelVertex*)vertexPointer, (uint)(vertices.Length / 18));
                }

                // #165 bones and sockets: `bones` gets one entry a point, the index of its name or uint.MaxValue when it is
                // missing; `message` what the user should know, "" when there is nothing new.
                public NativeResult SetPointSetBones(string slot, string list, IReadOnlyList<string> names, out uint[] bones, out string message)
                {
                    bones = Array.Empty<uint>();
                    message = "";
                    if (slot == null || list == null || names == null) return NativeResult.InvalidArgument;
                    var text = new StringBuilder();
                    foreach (var item in names) text.Append(item).Append('\0');
                    var chosen = new uint[256];
                    var said = new byte[8192];
                    uint count;
                    fixed (byte* saidPointer = said)
                    {
                        var result = Core.SetPointSetBones(slot, list, Encoding.UTF8.GetBytes(text.ToString()), chosen, saidPointer, (uint)said.Length, out count);
                        if (result != NativeResult.Ok) return result;
                    }
                    Array.Resize(ref chosen, (int)count);
                    bones = chosen;
                    message = Encoding.UTF8.GetString(said, 0, Array.IndexOf(said, (byte)0));
                    return NativeResult.Ok;
                }

                // 12 floats a point: a row-major 3x4 matrix, bone to owner, host space. slot: a shared name.
                // bones, rest: only when PointSetBoneTurns says so, else null; the
                // same matrices of the bone that each point hangs on, now and in the rest pose.
                public NativeResult SetPointSetBonePose(ulong slot, float[] matrices, float[] bones = null, float[] rest = null) =>
                    matrices == null || matrices.Length % 12 != 0 || bones != null && bones.Length != matrices.Length || rest != null && rest.Length != matrices.Length
                        ? NativeResult.InvalidArgument : Core.SetPointSetBonePoseById(slot, matrices, (uint)(matrices.Length / 12), bones, rest);

                // #165: does a Point Set of the slot read how far its bones have turned since the rest pose? Asked after SetPointSetBones.
                public NativeResult PointSetBoneTurns(ulong slot, out bool wanted)
                {
                    var result = Core.PointSetBoneTurnsById(slot, out var value);
                    wanted = value != 0;
                    return result;
                }

                private static string[] SplitNames(byte[] buffer)
                {
                    var names = new List<string>();
                    for (int start = 0, end; start < buffer.Length; start = end + 1)
                    {
                        end = Array.IndexOf(buffer, (byte)0, start);
                        if (end < 0) break;
                        names.Add(Encoding.UTF8.GetString(buffer, start, end - start));
                    }
                    return names.ToArray();
                }

                // Names as Core reads a list of them: each with a zero behind it. null: none.
                private static byte[] JoinNames(string[] names) => names == null || names.Length == 0 ? null : Encoding.UTF8.GetBytes(string.Join("\0", names) + "\0");

                // Mesh space, 18 floats a vertex (position, normal, tangent + sign, UV0, UV1, color); Core converts
                // with the coordinate basis.
                // Skeletal meshes: four bone indices and weights per vertex once, then each pose (row-major 3x4 matrices).
                // boneNames (optional, bone groups in Point Set Weight): one name per bone.
                public NativeResult SetPointSetMeshSkin(string identity, ushort[] bones, float[] weights, uint vertexCount, uint boneCount,
                    string[] boneNames = null) => identity == null || bones == null || weights == null ? NativeResult.InvalidArgument
                    : Core.SetPointSetMeshSkin(identity, bones, weights, vertexCount, boneCount, JoinNames(boneNames));

                // Sections (#101): the first triangle of each section (material slot), with optional names (Point Set Weight Sections).
                public NativeResult SetPointSetMeshSections(string identity, uint[] first, string[] sectionNames = null) =>
                    identity == null || first == null ? NativeResult.InvalidArgument
                    : Core.SetPointSetMeshSections(identity, first, (uint)first.Length, sectionNames?.Length == first.Length ? JoinNames(sectionNames) : null);

                // Morphs (blend shapes): morphCount blocks of vertexCount * 6 floats (position delta, normal delta), then weights.
                public NativeResult SetPointSetMeshMorphs(string identity, float[] deltas, uint vertexCount, uint morphCount) =>
                    identity == null || deltas == null ? NativeResult.InvalidArgument : Core.SetPointSetMeshMorphs(identity, deltas, vertexCount, morphCount);

                public NativeResult SetPointSetMeshMorphWeights(ulong identity, float[] weights, uint morphCount) =>
                    weights == null ? NativeResult.InvalidArgument : Core.SetPointSetMeshMorphWeightsById(identity, weights, morphCount);

                public NativeResult SetPointSetMeshPose(ulong identity, float[] matrices, uint boneCount) =>
                    matrices == null ? NativeResult.InvalidArgument : Core.SetPointSetMeshPoseById(identity, matrices, boneCount);

                // #102 Point Texture: the Engine Texture identities the Point Attributes read, and one texture's pixels
                // (RGBA8, row 0 at UV v = 0, so bottom first as GetPixels32; srgb when R, G and B are sRGB-encoded).
                public NativeResult GetPointSetTextureIdentities(out string[] identities) =>
                    Names(Core.PointSetTextureIdentities(out var bytes, out _), bytes, out identities);

                public NativeResult SetPointSetTexture(string identity, int width, int height, byte[] rgba, bool srgb) =>
                    identity == null || rgba == null || width < 0 || height < 0 || rgba.Length != width * height * 4
                        ? NativeResult.InvalidArgument : Core.SetPointSetTexture(identity, (uint)width, (uint)height, rgba, srgb ? 1u : 0u);

                public NativeResult SetPointSetMesh(string identity, float[] vertices, uint[] indices)
                {
                    if (identity == null || vertices == null || indices == null || vertices.Length % 18 != 0) return NativeResult.InvalidArgument;
                    var name = Encoding.UTF8.GetBytes(identity + "\0");
                    fixed (byte* namePointer = name)
                    fixed (float* vertexPointer = vertices)
                    fixed (uint* indexPointer = indices)
                        return LiberaNative.libera_spawnable_host_set_point_set_mesh(Alive, namePointer, (NativeProceduralModelVertex*)vertexPointer, (uint)(vertices.Length / 18),
                            indexPointer, (uint)indices.Length);
                }
                public NativeResult GetTimeSnapshot(out EffectTimeSnapshot snapshot)
                {
                    fixed (EffectTimeSnapshot* target = &snapshot)
                        return LiberaNative.libera_spawnable_host_time_snapshot(Alive, out *(NativeEffectTimeSnapshot*)target);
                }
                // #147: a fixed-step effect's GPU programs run once per step of the last advance, each with that step's
                // time and the inputs Core recorded after it (watch each node once, then read step 0 .. steps - 1).
                public NativeResult GetFixedStepInfo(out FixedStepInfo info)
                {
                    fixed (FixedStepInfo* target = &info)
                        return LiberaNative.libera_spawnable_host_fixed_step_info(Alive, out *(NativeFixedStepInfo*)target);
                }
                // #147, #562: what the GPU programs of a scope (container null: the effect) do in one step of the last advance.
                internal NativeResult GetGpuStep(byte[] container, ulong instance, uint step, out NativeGpuStep ran) => Core.GpuStep(container, instance, step, out ran);
                // #250: fixed-step render interpolation (draws between the last two steps) and this frame's blend.
                public NativeResult SetRenderInterpolation(bool on) => Core.SetRenderInterpolation(on ? 1 : 0);
                public NativeResult GetRenderInterpolation(out bool on)
                {
                    var result = Core.RenderInterpolation(out var value);
                    on = value != 0;
                    return result;
                }
                public NativeResult GetRenderBlend(out double blend) => Core.RenderBlend(out blend);
                /// <summary>containerId null = the root scope.</summary>
                internal NativeResult ReadFixedStepValue(byte[] containerId, ulong instance, byte[] id, uint step, out NativeValue value)
                {
                    value = default;
                    if (id == null || id.Length != 16 || (containerId != null && containerId.Length != 16)) return NativeResult.InvalidArgument;
                    fixed (byte* container = containerId)
                    fixed (byte* node = id)
                    fixed (NativeValue* target = &value)
                        return LiberaNative.libera_spawnable_host_fixed_step_value(Alive, container, instance, node, step,
                            out *(LiberaFx.NativeValue*)target);
                }

                // #437: 32 floats, the birth rows of a GPU system for a step of the last advance (all zero: not spread).
                internal NativeResult ReadGpuBirthSpread(byte[] containerId, ulong instance, byte[] systemId, uint step, float* rows) =>
                    systemId == null || containerId != null && containerId.Length != 16
                        ? NativeResult.InvalidArgument : Core.GpuBirthSpread(containerId, instance, systemId, step, rows, out _);

                public NativeResult SetGameSpatialProperty(LiberaFxName name, SpatialValueKind kind, double[] values) =>
                    values == null ? NativeResult.InvalidArgument : Core.SetGameSpatialPropertyById(name.Id, (uint)kind, values);

                public NativeResult SetGameSpatialProperty(string name, SpatialValueKind kind, double[] values) =>
                    name == null ? NativeResult.InvalidArgument : SetGameSpatialProperty(new LiberaFxName(name), kind, values);

                public NativeResult GetInstanceTarget(byte[] container, ulong instance, out ulong generation)
                {
                    generation = 0;
                    return container == null || instance == 0 ? NativeResult.InvalidArgument : Core.InstanceTarget(container, instance, out generation);
                }

                public NativeResult SetInstanceProperty(ulong generation, byte[] container, ulong instance, LiberaFxName name, double[] values) =>
                    container == null || values == null ? NativeResult.InvalidArgument : Core.SetInstancePropertyById(generation, container, instance, name.Id, values);

                public NativeResult SetInstanceProperty(ulong generation, byte[] container, ulong instance,
                    string name, double[] values) =>
                    name == null || name.IndexOf('\0') >= 0 ? NativeResult.InvalidArgument :
                        SetInstanceProperty(generation, container, instance, new LiberaFxName(name), values);

                public NativeResult GetInstanceProperty(ulong generation, byte[] container, ulong instance, LiberaFxName name, out double[] values)
                {
                    values = null;
                    if (container == null) return NativeResult.InvalidArgument;
                    var lanes = stackalloc double[16];
                    var result = Core.GetInstancePropertyById(generation, container, instance, name.Id, lanes, out var width);
                    if (result != NativeResult.Ok) return result;
                    if (width > 16) return NativeResult.InvalidBinary;
                    values = new ReadOnlySpan<double>(lanes, (int)width).ToArray();
                    return NativeResult.Ok;
                }

                public NativeResult GetInstanceProperty(ulong generation, byte[] container, ulong instance,
                    string name, out double[] values)
                {
                    values = null;
                    return name == null || name.IndexOf('\0') >= 0 ? NativeResult.InvalidArgument :
                        GetInstanceProperty(generation, container, instance, new LiberaFxName(name), out values);
                }

                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, LiberaFxName name) =>
                    container == null ? NativeResult.InvalidArgument : Core.FireInstanceSignalById(generation, container, instance, name.Id);

                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, string name) =>
                    name == null || name.IndexOf('\0') >= 0 ? NativeResult.InvalidArgument :
                        FireInstanceSignal(generation, container, instance, new LiberaFxName(name));

                // #196: an Instance Input Signal with a value; kind as FireGameSignal.
                public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, LiberaFxName name,
                    double[] values, SpatialValueKind? kind = null) => container == null || values == null ? NativeResult.InvalidArgument
                    : Core.FireInstanceSignalValueById(generation, container, instance, name.Id, kind.HasValue ? (uint)kind.Value : SignalValueNumeric, values);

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
                    _ = Alive;
                    if (names.InstancePort(container, index, out name)) return NativeResult.Ok;
                    var result = Core.CopyInstanceGameIoPortName(container, index, out var bytes);
                    if (result != NativeResult.Ok) return result;
                    if (bytes.Length > 128) return NativeResult.InvalidBinary;
                    names.AddInstancePort(container, index, name = new LiberaFxName(StrictUtf8.GetString(bytes)));
                    return result;
                }

                public NativeResult Finish(double seconds = -1) => Core.Finish(seconds);
                public NativeResult Stop() => Core.Stop();

                // Owner-thread only; native returns Busy on another thread.
                public NativeResult ForceTerminate() => Core.ForceTerminate(0, null, 0);

                public NativeResult ForceTerminateChild(byte[] containerId, ulong instance) =>
                    containerId == null || instance == 0 ? NativeResult.InvalidArgument : Core.ForceTerminate(1, containerId, instance);

                public NativeResult NotifyEndRequest(string userSignalNodeGuid) => !Guid.TryParse(userSignalNodeGuid, out var guid) || guid == Guid.Empty
                    ? NativeResult.InvalidArgument : Core.NotifyEndRequest(0, null, 0, new NativeSignal(userSignalNodeGuid).Id);

                public NativeResult NotifyChildEndRequest(byte[] containerId, ulong instance, string userSignalNodeGuid) =>
                    containerId == null || instance == 0 || !Guid.TryParse(userSignalNodeGuid, out var guid) || guid == Guid.Empty
                        ? NativeResult.InvalidArgument : Core.NotifyEndRequest(1, containerId, instance, new NativeSignal(userSignalNodeGuid).Id);

                public NativeResult ReadRootValue(string nodeGuid, out NativeValue value)
                    => ReadRootValue(new NativeSignal(nodeGuid).Id, out value);

                internal NativeResult ReadRootValue(byte[] id, out NativeValue value)
                {
                    fixed (byte* pointer = id)
                    fixed (NativeValue* target = &value)
                        return LiberaNative.libera_spawnable_host_root_value(Alive, pointer, out *(LiberaFx.NativeValue*)target);
                }

                internal NativeResult CpuParticleCount(byte[] systemId, out uint count)
                {
                    count = 0;
                    return systemId == null ? NativeResult.InvalidArgument : Core.CpuParticleCount(systemId, out count);
                }

                private static readonly byte[] RootScope = new byte[16];
                internal NativeResult CpuParticleReadMaterial(byte[] containerId, ulong instance, byte[] systemId, uint first,
                    NativeCpuParticleMaterialValues[] values, out uint written, uint[] customSlots = null)
                {
                    written = 0;
                    if (systemId == null || values == null || values.Length is < 1 or > 256 || customSlots != null && customSlots.Length < 16) return NativeResult.InvalidArgument;
                    if (customSlots == null) return Core.ScopedCpuParticleReadMaterial(containerId ?? RootScope, instance, systemId, first, values, (uint)values.Length, out written);
                    // Not through Core.: its call wants exactly 16 slots. A material can have more, and Core reads the first 16 (CpuParticleReadMaterialCustom the rest).
                    containerId ??= RootScope;
                    if (containerId.Length != 16 || systemId.Length != 16) return NativeResult.InvalidArgument;
                    fixed (byte* container = containerId)
                    fixed (byte* system = systemId)
                    fixed (uint* slots = customSlots)
                    fixed (NativeCpuParticleMaterialValues* batch = values)
                        return LiberaNative.libera_spawnable_host_scoped_cpu_particle_read_material_mapped(Alive, container, instance, system, first, slots, batch, (uint)values.Length, out written);
                }
                internal NativeResult CpuParticleReadMaterialCustom(byte[] containerId, ulong instance, byte[] systemId, uint first,
                    uint[] slots, float[] values, out uint written)
                {
                    written = 0;
                    if (systemId == null || slots == null || slots.Length == 0 || values == null || values.Length % slots.Length != 0 ||
                        values.Length / slots.Length is < 1 or > 256) return NativeResult.InvalidArgument;
                    return Core.ScopedCpuParticleReadMaterialCustom(containerId ?? RootScope, instance, systemId, first, slots, (uint)slots.Length, values,
                        (uint)(values.Length / slots.Length), out written);
                }
                // Render Graph inputs of up to 256 live particles from first; custom receives customStride doubles each.
                internal NativeResult CpuParticleReadRender(byte[] containerId, ulong instance, byte[] systemId, uint first,
                    NativeRenderParticle[] particles, int offset, int capacity, double[] custom, uint customStride, out uint written)
                {
                    written = 0;
                    var scope = containerId ?? RootScope;
                    if (scope.Length != 16 || systemId == null || systemId.Length != 16 || particles == null ||
                        capacity < 1 || capacity > 256 || offset < 0 || offset + capacity > particles.Length ||
                        customStride != 0 && (custom == null || (long)(offset + capacity) * customStride > custom.Length))
                        return NativeResult.InvalidArgument;
                    fixed (byte* container = scope)
                    fixed (byte* system = systemId)
                    fixed (NativeRenderParticle* output = particles)
                    fixed (double* values = custom)
                        return LiberaNative.libera_spawnable_host_scoped_cpu_particle_read_render(Alive, container, instance, system, first,
                            output + offset, (uint)capacity, out written, customStride == 0 ? null : values + (long)offset * customStride, customStride);
                }
                internal NativeResult CpuParticleRead(byte[] containerId, ulong instance, byte[] systemId, uint first,
                    NativeCpuParticleSnapshot[] snapshots, NativeCpuParticleTiming[] timings, out uint written)
                {
                    written = 0;
                    if (systemId == null || snapshots == null || snapshots.Length is < 1 or > 256 || timings != null && timings.Length < snapshots.Length) return NativeResult.InvalidArgument;
                    return Core.ScopedCpuParticleRead(containerId ?? RootScope, instance, systemId, first, snapshots, timings, (uint)snapshots.Length, out written);
                }
                // W4: what Field `field` (index in the scope's Field table) captured, in capture order.
                internal NativeResult CpuFieldRead(byte[] containerId, ulong instance, uint field, uint first,
                    NativeCpuParticleSnapshot[] snapshots, int offset, int capacity, out uint written)
                {
                    written = 0;
                    var scope = containerId ?? RootScope;
                    if (scope.Length != 16 || snapshots == null || offset < 0 || capacity < 1 ||
                        offset + capacity > snapshots.Length)
                        return NativeResult.InvalidArgument;
                    fixed (byte* container = scope)
                    fixed (NativeCpuParticleSnapshot* particles = snapshots)
                        return LiberaNative.libera_spawnable_host_cpu_field_read(Alive, container, instance, field, first,
                            particles + offset, (uint)capacity, out written);
                }
                // #92: registered GPU source `source`'s Draw Matrix (16 lanes, row-major, translation at 3/7/11,
                // effect space; null = identity): its points are captured into effect world through it.
                internal NativeResult SetGpuFieldSourceDrawMatrix(uint source, double[] values) => Core.SetGpuFieldSourceDrawMatrix(source, values);
                // W6-3 / W8-5: GPU particle system `source` as a World Field source (no tags removes it);
                // points are count xyz triples in simulation space, ids one cell key per point.
                internal NativeResult SetGpuFieldSource(uint source, string[] tags, double[] points, ulong[] ids)
                {
                    tags ??= Array.Empty<string>();
                    points ??= Array.Empty<double>();
                    ids ??= Array.Empty<ulong>();
                    if (points.Length != ids.Length * 3) return NativeResult.InvalidArgument;
                    var names = stackalloc IntPtr[Math.Max(tags.Length, 1)];
                    var size = TextSize(tags);
                    Span<byte> text = size <= 1024 ? stackalloc byte[size] : new byte[size];
                    fixed (byte* first = text)
                    fixed (double* xyz = points)
                    fixed (ulong* keys = ids)
                    {
                        WriteText(tags, text, first, names);
                        return LiberaNative.libera_spawnable_host_set_gpu_field_source(Alive, source, tags.Length == 0 ? null : (byte**)names,
                            (uint)tags.Length, ids.Length == 0 ? null : xyz, ids.Length == 0 ? null : keys, (uint)ids.Length);
                    }
                }
                internal bool GpuFieldSourceCollected(uint source) => Core.GpuFieldSourceCollected(source, out var collected) == NativeResult.Ok && collected != 0;
                // W6-1: this scope's World Field bindings packed for GPU particles; grows words as needed.
                internal NativeResult WorldFieldGpuData(byte[] containerId, ulong instance, int step, ref uint[] words, out int count)
                {
                    count = 0;
                    if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
                    words ??= new uint[1024];
                    var result = Core.WorldFieldGpuData(containerId ?? RootScope, instance, step, words, (uint)words.Length, out var size);
                    if (result == NativeResult.Ok && size > words.Length)
                    {
                        words = new uint[Math.Max(size, (uint)words.Length * 2)];
                        result = Core.WorldFieldGpuData(containerId ?? RootScope, instance, step, words, (uint)words.Length, out size);
                    }
                    if (result == NativeResult.Ok) count = (int)size;
                    return result;
                }
                // #479: the edges of this scope's Point Set for a GPU ribbon; rows is null while they are the ones of `revision`.
                internal NativeResult SurfaceRows(byte[] containerId, ulong instance, uint set, ref ulong revision, out uint points, out float[] rows)
                {
                    rows = null;
                    var result = Core.SurfaceRows(containerId ?? RootScope, instance, set, revision, null, 0, out var now, out points, out var count);
                    if (result != NativeResult.Ok || now == revision || now == 0) return result;
                    rows = new float[count];
                    result = Core.SurfaceRows(containerId ?? RootScope, instance, set, revision, rows, count, out now, out points, out _);
                    revision = now;
                    return result;
                }
                internal NativeResult CpuParticleTiming(byte[] containerId, ulong instance, byte[] systemId, uint index, out double age, out double life)
                {
                    age = life = 0;
                    return systemId == null ? NativeResult.InvalidArgument : Core.ScopedCpuParticleTiming(containerId ?? RootScope, instance, systemId, index, out age, out life);
                }

                internal NativeResult CpuParticleAt(byte[] systemId, uint index, out NativeCpuParticleSnapshot particle)
                {
                    particle = default;
                    return systemId == null ? NativeResult.InvalidArgument : Core.CpuParticleAt(systemId, index, out particle);
                }

                internal NativeResult CpuParticleCount(byte[] containerId, ulong instance, byte[] systemId, out uint count)
                {
                    if (containerId == null && instance == 0) return CpuParticleCount(systemId, out count);
                    count = 0;
                    return containerId == null || instance == 0 || systemId == null
                        ? NativeResult.InvalidArgument : Core.ScopedCpuParticleCount(containerId, instance, systemId, out count);
                }

                internal NativeResult CpuParticleAt(byte[] containerId, ulong instance, byte[] systemId, uint index, out NativeCpuParticleSnapshot particle)
                {
                    if (containerId == null && instance == 0) return CpuParticleAt(systemId, index, out particle);
                    particle = default;
                    return containerId == null || instance == 0 || systemId == null
                        ? NativeResult.InvalidArgument : Core.ScopedCpuParticleAt(containerId, instance, systemId, index, out particle);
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
                    fixed (NativeValue* target = &value)
                        return LiberaNative.libera_spawnable_host_child_value(Alive, container, instance, node,
                            out *(LiberaFx.NativeValue*)target);
                }

                /// <summary>#394: false when neither PopEvent nor PopGameIoEvent would give anything or do anything.</summary>
                public bool HasDeliveries => Core.Deliveries(out var marks) != NativeResult.Ok || marks != 0;

                public NativeResult PopEvent(out SpawnableHostEvent value)
                {
                    var result = Core.NextEvent(out var item, out var has);
                    value = result == NativeResult.Ok && has != 0 ? MakeEvent(item) : null;
                    return result;
                }

                internal static SpawnableHostEvent MakeEvent(in NativeSpawnableHostEvent item)
                {
                    fixed (byte* container = item.containerId, signalNode = item.signalNodeId)
                        return new SpawnableHostEvent(item.kind, IdOf(container), item.instanceId, item.time, item.seed, IdOf(signalNode), item.parentInstanceId);
                }

                private static byte[] IdOf(byte* id) => new ReadOnlySpan<byte>(id, 16).ToArray();

                public NativeResult PopGameIoEvent(out LiberaFxGameIoEvent value)
                {
                    value = null;
                    var result = Core.NextGameIoEvent(out var item, out var has);
                    return result != NativeResult.Ok || has == 0 ? result : MakeEvent(item, out value);
                }

                /// <summary>The name of the port of an event.</summary>
                internal NativeResult GetEventPort(in NativeGameIoEvent item, out LiberaFxName name)
                {
                    if (item.instanceId == 0) return GetGameIoPort(item.portIndex, out name);
                    fixed (byte* container = item.containerId) return GetInstanceGameIoPort(IdOf(container), item.portIndex, out name);
                }

                internal NativeResult MakeEvent(in NativeGameIoEvent item, out LiberaFxGameIoEvent value)
                {
                    value = null;
                    var result = GetEventPort(item, out var portName);
                    if (result != NativeResult.Ok) return result;
                    fixed (byte* container = item.containerId)
                    fixed (double* lanes = item.values)
                        value = new LiberaFxGameIoEvent(IdOf(container), item.instanceId, item.portIndex,
                            item.kind, item.width, item.isColor != 0, new ReadOnlySpan<double>(lanes, 16).ToArray(), portName,
                            CoordinateBasis.Convert(SpatialValueKind.Position, true, new[] { item.position[0], item.position[1], item.position[2] }), item);
                    return result;
                }

                /// <summary>#290: the names that this effect's Output Signal events can have, its instances' too.</summary>
                internal NativeResult GetOutputSignalNames(out string[] names)
                {
                    var result = Text(Core.CopyOutputSignalNames(out var bytes), bytes, out var text);
                    names = text.Length == 0 ? Array.Empty<string>() : text.Split('\n');
                    return result;
                }

                /// <summary>#390: what a run without a graphics device leaves empty for this effect; empty: nothing.</summary>
                internal NativeResult GetNoGraphicsWarning(out string warning) => Text(Core.CopyNoGraphicsWarning(out var bytes), bytes, out warning);

                public NativeResult GetGameIoPortName(uint index, out string name)
                {
                    var result = GetGameIoPort(index, out var port);
                    name = result == NativeResult.Ok ? port.Text : null;
                    return result;
                }

                internal NativeResult GetGameIoPort(uint index, out LiberaFxName name)
                {
                    _ = Alive;
                    if (names.Port(index, out name)) return NativeResult.Ok;
                    var result = Core.CopyGameIoPortName(index, out var bytes);
                    if (result != NativeResult.Ok) return result;
                    try { name = new LiberaFxName(StrictUtf8.GetString(bytes)); }
                    catch (DecoderFallbackException) { return NativeResult.InvalidBinary; }
                    names.AddPort(index, name);
                    return NativeResult.Ok;
                }

                public NativeResult GetActiveCount(out ulong count) => Core.ActiveCount(out count);

                public NativeResult GetTemplateCount(out ulong count) => Core.TemplateCount(out count);

                public NativeResult GetTemplateId(ulong index, out byte[] containerId)
                {
                    var id = stackalloc byte[16];
                    var result = Core.TemplateId(index, id);
                    containerId = result == NativeResult.Ok ? IdOf(id) : null;
                    return result;
                }

                public NativeResult GetTemplatePayload(byte[] containerId, SpawnableTemplatePayloadKind kind, out byte[] payload)
                {
                    payload = null;
                    return containerId == null ? NativeResult.InvalidArgument : Payload(Core.CopyTemplatePayload(containerId, (uint)kind, out var bytes), bytes, out payload);
                }

                public NativeResult GetRootPayload(SpawnableTemplatePayloadKind kind, out byte[] payload) =>
                    Payload(Core.CopyRootPayload((uint)kind, out var bytes), bytes, out payload);

                private static NativeResult Payload(NativeResult result, byte[] bytes, out byte[] payload)
                {
                    payload = result == NativeResult.Ok ? bytes : null;
                    return result;
                }

                // containerId == null selects the effect (root) scope. endTime is
                // effect time; +infinity while the scope has no emission end.
                internal NativeResult ReadScopeEmissionEnd(byte[] containerId, ulong instance, out double endTime) =>
                    Core.ScopeEmissionEnd(containerId == null ? 0u : 1u, containerId, containerId == null ? 0ul : instance, out endTime);

                public NativeResult IsRootFinished(out bool finished)
                {
                    var result = Core.RootFinished(out var value);
                    finished = value != 0;
                    return result;
                }

                public void Dispose()
                {
                    if (handle != 0 && lent) handle = 0;
                    if (handle != 0) {
                        NativeInstance.Check(LiberaNative.libera_spawnable_host_release(handle)); handle = 0;
                        var returned = returnedToPool; returnedToPool = null; returned?.Invoke();
                    }
                    GC.SuppressFinalize(this);
                }

                ~NativeSpawnableHostBase()
                {
                    // Native owner-thread rules also apply to pooled leases.
                    // Unity/component owners must Dispose at their idle boundary.
                    if (handle != 0) LiberaNative.libera_spawnable_host_release(handle);
                }
            }
        internal static void Check(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("LiberaFx: " + result);
        }

        public static NativeResult SampleAtlas(double frame, uint columns, uint rows, out AtlasFrame atlas)
        {
            fixed (AtlasFrame* target = &atlas)
                return LiberaNative.libera_sample_sprite_atlas(frame, columns, rows, out *(NativeAtlasFrame*)target);
        }
        public static NativeResult MakeQuad(in AtlasFrame atlas, float width, float height, SpriteVertex[] vertices)
        {
            if (vertices == null || vertices.Length < 4) return NativeResult.InvalidArgument;
            fixed (AtlasFrame* frame = &atlas)
            fixed (SpriteVertex* output = vertices)
                return LiberaNative.libera_make_sprite_quad((NativeAtlasFrame*)frame, width, height, (NativeSpriteVertex*)output);
        }
    }

    internal readonly unsafe partial struct NativeHostCalls
    {
        private readonly NativeInstance.NativeSpawnableHostBase owner;
        internal NativeHostCalls(NativeInstance.NativeSpawnableHostBase owner) => this.owner = owner;
        private ulong Host => owner.RuntimeHandle;
    }

    public sealed class NativeSpawnableHost : NativeInstance.NativeSpawnableHostBase
    {
        internal NativeSpawnableHost(ulong preparedHandle, Action returned = null) : base(preparedHandle, returned) { }
        // #88: a host with a topology backend (the other limits as in the constructor below).
        public NativeSpawnableHost(byte[] compiledPackage, uint maxActivePerTemplate, ulong memoryBudgetBytesPerTemplate,
            uint eventCapacity, uint instructionBudget, LiberaFxTopologyBackend topologyBackend)
            : base(compiledPackage, new NativeSpawnableHostOptions { maxActivePerTemplate = maxActivePerTemplate,
                memoryBudgetBytesPerTemplate = memoryBudgetBytesPerTemplate, eventCapacity = eventCapacity,
                instructionBudget = instructionBudget, cpuParticleBatching = 1, topologyBackend = (uint)topologyBackend }) { }
        public NativeSpawnableHost(byte[] compiledPackage, uint maxActivePerTemplate = 0,
            ulong memoryBudgetBytesPerTemplate = 0, uint eventCapacity = 128,
            uint instructionBudget = 10000)
            : base(compiledPackage, maxActivePerTemplate, memoryBudgetBytesPerTemplate,
                eventCapacity, instructionBudget) { }
    }
}
