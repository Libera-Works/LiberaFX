using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.Models.Commands;
using LiberaFx.ViewModels.Graph;

// #165 (docs/design/bones.md): bones fill an External Points slot through the C interface, and the fixture that the engines
// play. It is the BulletHell sample as it is: particle n follows point n of the slot "Bullets".
internal static partial class PointSetCompilationTests
{
    public const string BoneList = "hand_l, hand_r; foot_l, foot_r";

    // The External Points of the graph read bones by a list of their own (stage 2).
    public static GraphSnapshot WithBones(GraphSnapshot graph, string list) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node =>
        {
            if (node.ChildGraph is { } child) node = node with { ChildGraph = WithBones(child, list) };
            if (node.Kind.Value != PointSetTable.ExternalPointsKind) return node;
            NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));
            return node with { Parameters = [.. (node.Parameters ?? []).Where(item => item.Id is not ("source" or "bones")), Text("source", "bones"), Text("bones", list)] };
        })]
    };

    private static void BoneListOfTheCard(nint library)
    {
        var graph = WithBones(ParticleSamples.Create(ParticleSamples.BulletHellName), " " + BoneList + " ");
        var table = PointSetTable.Extract(graph);
        var set = table.Sets.Single();
        Require(set is { PointSlot: "Bullets", Bones: { List: BoneList, AliveColumn: 0, GroupColumn: 1 } } &&
                table.Columns.Select(column => (column.Name, column.Width)).SequenceEqual([("Alive", 1), ("Group", 1)]),
            "Bones give their slot, their list, Alive and Group.");
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var create = Marshal.GetDelegateForFunctionPointer<Create>(NativeLibrary.GetExport(library, "libera_spawnable_host_create"));
        var release = Marshal.GetDelegateForFunctionPointer<Release>(NativeLibrary.GetExport(library, "libera_spawnable_host_release"));
        var slots = Marshal.GetDelegateForFunctionPointer<MeshIdentities>(NativeLibrary.GetExport(library, "libera_spawnable_host_point_set_bone_slots"));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        try
        {
            Require(slots(host, null, 0, out var size, out var count) != 0 && count == 1, "The host lists one bone slot.");
            var text = new byte[size];
            Check(slots(host, text, size, out size, out count));
            Require(System.Text.Encoding.UTF8.GetString(text) == "Bullets\0" + BoneList + "\0", "The host gives the slot and its list.");
        }
        finally { Check(release(host)); }
        // An empty list is for the placed effect to fill. One that is too long is refused with the name of the set.
        SpawnableGroupPackage.Compile(WithBones(graph, ""));
        try
        {
            PointSetTable.Extract(WithBones(graph, new string('b', PointSetTable.MaxBoneListBytes + 1)));
            throw new InvalidOperationException("A list that is too long was taken.");
        }
        catch (InvalidDataException error) { Require(error.Message.Contains("Point Set 'Bullets'"), error.Message); }

        // Two sets of one slot share its bones; they cannot name different ones.
        GraphSnapshot Second(string list) => graph with
        {
            Nodes = [.. graph.Nodes.Select(node =>
            {
                if (node.ChildGraph is not { } child || child.Nodes.All(item => item.Kind.Value != PointSetTable.ExternalPointsKind)) return node;
                var copy = WithBones(child, list);
                var ids = child.Nodes.ToDictionary(item => item.Id, _ => Guid.NewGuid());
                return node with { ChildGraph = child with
                {
                    Nodes = [.. child.Nodes, .. copy.Nodes.Select(item => item with { Id = ids[item.Id], Parameters = item.Kind.Value != PointSetTable.OutputKind ? item.Parameters
                        : [.. (item.Parameters ?? []).Where(value => value.Id != "name"), new("name", "string", JsonSerializer.SerializeToElement("Second"))] })],
                    Connections = [.. child.Connections, .. child.Connections.Select(edge => edge with
                        { SourceNodeId = ids[edge.SourceNodeId], TargetNodeId = ids[edge.TargetNodeId] })]
                } };
            })]
        };
        Require(PointSetTable.Extract(Second("")).Sets.Count == 2, "A second set without a list reads the bones of the first.");
        try
        {
            PointSetTable.Extract(Second("foot_l"));
            throw new InvalidOperationException("Two lists for one slot were taken.");
        }
        catch (InvalidDataException error) { Require(error.Message.Contains("slot 'Bullets' with different bones"), error.Message); }

        // Add Node: found by what people call it, in the Attribute Graph only, and one undo step.
        var undo = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(undo);
        workspace.InitializeFromSnapshot(ParticleSamples.Create(ParticleSamples.BulletHellName));
        Require(workspace.NamedNodePresets().All(preset => preset.Kind != NamedNodePreset.Bones), "Bones are points: no entry in the Effect Graph.");
        workspace.EnterLayer(GraphLayer.Attribute);
        var entries = NodeCatalogViewModel.BuildEntries(workspace, null, null);
        foreach (var word in new[] { "socket", "Skeleton", "ボーン", "骨" })
            Require(NodeCatalogViewModel.GroupEntries(entries, word).SelectMany(group => group.Nodes).Any(entry => entry.Preset?.Kind == NamedNodePreset.Bones && entry.CanCreate),
                $"'{word}' finds Bones and Sockets.");
        var preset = entries.Single(entry => entry.Preset?.Kind == NamedNodePreset.Bones).Preset!;
        Require(NamedNodePreset.Parse(preset.Identifier) == preset, "The entry can be dragged.");
        var before = workspace.Nodes.Count;
        var made = workspace.CreatePresetNode(preset);
        string Value(string id) => made.Parameters?.FirstOrDefault(item => item.Id == id)?.Value.GetString() ?? "";
        Require(made.Definition.Kind.Value == PointSetTable.ExternalPointsKind && Value("source") == "bones" && Value("slot") == "Bones",
            "The entry makes External Points that read bones.");
        undo.Undo();
        Require(workspace.Nodes.Count == before, "One undo takes the card away.");
    }

    public static void WriteBoneSlotFixture(string directory)
    {
        var graph = ParticleSamples.Create(ParticleSamples.BulletHellName);
        File.WriteAllBytes(Path.Combine(directory, "bone-slot.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        // The same graph, so that both packages have the system of bone-slot.system.txt: a new sample gets new ids.
        File.WriteAllBytes(Path.Combine(directory, "bone-list.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithBones(graph, BoneList))));
        File.WriteAllText(Path.Combine(directory, "bone-slot.system.txt"),
            graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
        WriteBoneTurnFixtures(directory);
    }

    private static void BoneSlots(nint library)
    {
        BoneListOfTheCard(library);
        BoneTurnsOfTheCard(library);
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var setBones = Export<SetBones>("libera_spawnable_host_set_point_set_bones");
        var setPose = Export<SetBonePose>("libera_spawnable_host_set_point_set_bone_pose");
        var graph = ParticleSamples.Create(ParticleSamples.BulletHellName);
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var names = System.Text.Encoding.UTF8.GetBytes("root\0hand_l\0hand_r\0");
            var bones = new uint[256];
            var message = new byte[256];
            Check(setBones(host, "Bullets", "hand_r, tail, hand_l", names, (uint)names.Length, bones, out var points, message, (uint)message.Length));
            Require(points == 3 && bones[0] == 2 && bones[1] == uint.MaxValue && bones[2] == 1, "A list makes its points in its own order.");
            var said = System.Text.Encoding.UTF8.GetString(message, 0, Array.IndexOf(message, (byte)0));
            Require(said.Contains("'tail' was not found"), "The missing bone is named: " + said);
            // A short buffer cuts the message and still ends it.
            var small = new byte[8];
            Check(setBones(host, "Bullets", "hand_r, wing, hand_l", names, (uint)names.Length, bones, out points, small, (uint)small.Length));
            Require(points == 3 && small[7] == 0 && small[6] != 0, "A long message is cut to the buffer.");
            var matrices = new float[3 * 12];
            for (var point = 0; point < 3; ++point)
            {
                matrices[point * 12] = matrices[point * 12 + 5] = matrices[point * 12 + 10] = 1;
                matrices[point * 12 + 3] = point + 1;
                matrices[point * 12 + 7] = 5;
            }
            Require(setPose(host, "Bullets", matrices, 2, null, null) != 0, "A pose has one matrix a point.");
            Check(setPose(host, "Bullets", matrices, 3, null, null));
            Check(advance(host, 0, 0));
            var places = new[] { (1d, 5d), (0d, 0d), (3d, 5d) };
            for (uint index = 0; index < 3; ++index)
            {
                Check(particle(host, system, index, memory));
                Require(Math.Abs(CpuParticleSnapshotLayout.Lane(memory, 0) - places[index].Item1) < 1e-5 &&
                        Math.Abs(CpuParticleSnapshotLayout.Lane(memory, 1) - places[index].Item2) < 1e-5,
                    $"Particle {index} follows its bone.");
            }
        }
        finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetBones(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string list, byte[] names, uint namesBytes, uint[] bones, out uint count, byte[] message, uint messageCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetBonePose(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot,
        float[] matrices, uint count, float[]? bones, float[]? rest);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int BoneTurns(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot, out uint wanted);
}
