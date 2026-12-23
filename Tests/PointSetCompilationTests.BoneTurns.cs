using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;

// #165 stage 3 (docs/design/bones.md): the rotation and the velocity of a bone, in the BulletHell sample with one more step:
// particle n is at point n + (the point's rotation applied to an offset) + a tenth of the point's velocity.
internal static partial class PointSetCompilationTests
{
    public static readonly double[] BoneOffset = [.25, .5, 1];

    public static GraphSnapshot WithBoneTurns(GraphSnapshot graph, string list, bool absolute)
    {
        GraphSnapshot Edit(GraphSnapshot scope)
        {
            var nodes = scope.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Edit(child) } : node).ToList();
            var edges = scope.Connections.ToList();
            if (nodes.FirstOrDefault(node => node.Kind.Value == PointSetTable.ExternalPointsKind) is { } points)
                nodes[nodes.IndexOf(points)] = points with
                {
                    Parameters = [.. points.Parameters ?? [], new(PointSetTable.AbsoluteRotationParameter, "bool", JsonSerializer.SerializeToElement(absolute))]
                };
            if (nodes.FirstOrDefault(node => node.Kind.Value == "PointSetRead") is not { } read) return scope with { Nodes = nodes, Connections = edges };
            GraphNodeSnapshot Add(string kind, params NodeParameterSnapshot[] parameters)
            {
                var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
                var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, kind, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
                nodes.Add(node);
                return node;
            }
            NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));
            NodeParameterSnapshot Three(string id, params double[] value) => new(id, "vector3", JsonSerializer.SerializeToElement(value));
            var location = edges.Single(edge => edge.TargetNodeId == read.Id);
            var place = edges.Single(edge => edge.SourceNodeId == read.Id);
            var rotation = Add(PointAttributeReadSchema.Kind, Text("attribute", "Rotation"), Text("type", "Float4"));
            var velocity = Add(PointAttributeReadSchema.Kind, Text("attribute", "Velocity"), Text("type", "Float3"));
            var turned = Add("QuaternionRotateVector", Three("vector", BoneOffset));
            var tenth = Add("MultiplyVector3", Three("b", .1, .1, .1));
            var offset = Add("AddVector3");
            var sum = Add("AddVector3");
            edges.Remove(place);
            edges.AddRange([location with { TargetNodeId = rotation.Id }, location with { TargetNodeId = velocity.Id },
                new(rotation.Id, turned.Id, "q", "value"), new(velocity.Id, tenth.Id, "a", "value"),
                new(turned.Id, offset.Id, "a", "value"), new(tenth.Id, offset.Id, "b"),
                place with { TargetNodeId = sum.Id, TargetPortId = "a" }, new(offset.Id, sum.Id, "b"),
                new(sum.Id, place.TargetNodeId, place.TargetPortId)]);
            return scope with { Nodes = nodes, Connections = edges };
        }
        return Edit(WithBones(graph, list));
    }

    private static void BoneTurnsOfTheCard(nint library)
    {
        var plain = ParticleSamples.Create(ParticleSamples.BulletHellName);
        var turned = PointSetTable.Extract(WithBoneTurns(plain, "hand", true));
        Require(turned.Sets.Single().Bones is { Absolute: true, RotationColumn: 2, VelocityColumn: 3 } &&
                turned.Columns.Select(column => (column.Name, column.Width)).SequenceEqual([("Alive", 1), ("Group", 1), ("Rotation", 4), ("Velocity", 3)]),
            "What the particles read gets a column.");
        Require(PointSetTable.Extract(WithBoneTurns(plain, "hand", false)).Sets.Single().Bones is { Absolute: false }, "Relative is the default.");
        Require(PointSetTable.Extract(WithBones(plain, "hand")).Sets.Single().Bones is { RotationColumn: null, VelocityColumn: null },
            "Nothing reads the rotation: no column, and no engine works it out.");

        // The C interface: which effect wants the turn since the rest pose, and what it gets.
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var release = Export<Release>("libera_spawnable_host_release");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var setBones = Export<SetBones>("libera_spawnable_host_set_point_set_bones");
        var setPose = Export<SetBonePose>("libera_spawnable_host_set_point_set_bone_pose");
        var turns = Export<BoneTurns>("libera_spawnable_host_point_set_bone_turns");
        // A quarter turn about up: right goes to back, forward to right. The bone was turned about right in its rest pose.
        float[] quarter = [0, 0, 1, 3, 0, 1, 0, 0, -1, 0, 0, 0], rest = [1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0];
        float[] now = [0, 1, 0, 3, 0, 0, -1, 0, -1, 0, 0, 0]; // quarter * rest
        foreach (var absolute in new[] { false, true })
        {
            var graph = WithBoneTurns(plain, "hand", absolute);
            var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                Check(turns(host, "Bullets", out var wanted));
                Require(wanted == 0, "A slot without bones wants nothing.");
                Check(setBones(host, "Bullets", "hand", "hand\0"u8.ToArray(), 5, new uint[256], out _, new byte[256], 256));
                Check(turns(host, "Bullets", out wanted));
                Require(wanted == (absolute ? 0u : 1u), "Only the relative rotation needs the rest pose.");
                if (absolute) Check(setPose(host, "Bullets", quarter, 1, null, null));
                else
                {
                    Require(setPose(host, "Bullets", now, 1, null, null) != 0, "Without the rest pose there is no relative rotation.");
                    Check(setPose(host, "Bullets", now, 1, now, rest));
                }
                Check(advance(host, 0, 0));
                Check(particle(host, system, 0, memory));
                double[] expected = [3 + BoneOffset[2], BoneOffset[1], -BoneOffset[0]];
                for (var axis = 0; axis < 3; ++axis)
                    Require(Math.Abs(CpuParticleSnapshotLayout.Lane(memory, axis) - expected[axis]) < 1e-5,
                        $"The offset turns with the bone (absolute: {absolute}, axis {axis}): {CpuParticleSnapshotLayout.Lane(memory, axis)}, not {expected[axis]}.");
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
        }
    }

    private static void WriteBoneTurnFixtures(string directory)
    {
        // One graph, so that both have the system of bone-turn.system.txt.
        var graph = ParticleSamples.Create(ParticleSamples.BulletHellName);
        foreach (var (file, absolute) in new[] { ("bone-turn.lfxp", false), ("bone-axes.lfxp", true) })
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithBoneTurns(graph, "", absolute))));
        File.WriteAllText(Path.Combine(directory, "bone-turn.system.txt"), graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
    }
}
