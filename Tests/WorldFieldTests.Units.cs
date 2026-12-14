using System.Globalization;
using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #162 units (docs/design/units.md): one effect every engine plays the same in metres. Two Probe particles sit at
// x = 1 and 2 m of their owner (Owner Matrix -> Draw Matrix); the owner starts at x = 2 m, moves +x at 1 m/s and has
// scale 2, so after 60 frames of 1/60 s the particles are at x = 5 and 7 m in effect world. A box Field (half size 1 m,
// reach 20 m) at the effect origin gives each particle its Nearest x, Distance, Inside and Force y (the particle
// colour). The sprite's Render Graph sizes it by its camera distance (Size x distance x 0.05), so a camera 20 m away
// draws 1 m sprites only when the camera, the positions and the owner's scale are all converted exactly once.
internal static partial class WorldFieldTests
{
    internal const double UnitsOwnerScale = 2, UnitsOwnerStart = 2, UnitsOwnerSpeed = 1, UnitsDistanceFactor = 0.05;
    internal const int UnitsFrames = 60;

    internal static GraphSnapshot UnitsEffect()
    {
        var box = Node("WorldFieldPublishAttractor") with
        {
            Parameters = GraphLayers.WithTags(
            [
                Parameter("fieldName", "string", "Box"), Parameter("radius", "float", 20d), Parameter("strength", "float", 3d),
                Parameter("coreShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e12", 1), Parameter("extent", "vector3", new[] { 1d, 1, 1 }),
                Parameter("forceMode", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e13", 1), Parameter("direction", "vector3", new[] { 0d, 1, 0 }),
                Parameter("timeShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e14", 0)
            ], ["Libera.Units"])
        };
        var read = Node("WorldFieldCollectFields") with
        {
            Parameters = GraphLayers.WithTags([Parameter("fieldName", "string", "Probe"), Parameter("excludeSelf", "bool", false)], ["Libera.Units"])
        };
        var graph = Reader("Probe", WithField(WithField(new GraphSnapshot([], []), box), read), "Probe",
            ("nearest", "x"), ("distance", null), ("inside", null), ("force", "y"));
        var system = graph.Nodes.Single(node => node.Name == "Probe");
        var child = system.ChildGraph!;
        system = system with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.IsRenderer(node.Kind) ? DistanceSized(node) : node).ToArray()
            }
        };
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
        return BoundsTests.WithBounds(OwnerPlaced(graph), (RendererBounds.PaddingParameterId, "float", 0.0));
    }

    // The sprite's Render Graph: Size = Render Particle Size x |camera - position| x 0.05 (a camera-distance fade on size).
    private static GraphNodeSnapshot DistanceSized(GraphNodeSnapshot renderer)
    {
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var view = Node(RenderGraphSchema.ViewKind);
        var particle = Node(RenderGraphSchema.ParticleKind);
        var camera = Node("DecomposeTransform");
        var offset = Node("SubtractVector3");
        var length = Node("LengthVector3");
        var factor = Node("Multiply", Parameter("b", "float", UnitsDistanceFactor));
        var pair = Node("ScalarToVector2");
        var size = Node("MultiplyVector2");
        return renderer with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, view, particle, camera, offset, length, factor, pair, size],
                Connections =
                [
                    .. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                    new(view.Id, camera.Id, "matrix", "matrix"),
                    new(camera.Id, offset.Id, "a", "position"),
                    new(particle.Id, offset.Id, "b", "position"),
                    new(offset.Id, length.Id, "a"),
                    new(length.Id, factor.Id, "a", "value"),
                    new(factor.Id, pair.Id, "a"),
                    new(particle.Id, size.Id, "a", "size"),
                    new(pair.Id, size.Id, "b"),
                    new(size.Id, output.Id, "size")
                ]
            }
        };
    }

    // Writes units.lfxp and units.txt (the scenario and the Probe readings every engine must reproduce). The readings
    // come from the effect played under the Unity basis and the Unreal basis (cm, Z up) with the owner given in each
    // engine's units; both must agree, and Distance must be the metres from each particle to the box.
    internal static void WriteUnitsFixture(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = UnitsEffect();
        GraphValidator.ValidateDocument(graph);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)));
        File.WriteAllBytes(Path.Combine(directory, "units.lfxp"), bytes);
        var system = graph.Nodes.Single(node => node.Name == "Probe").Id;
        var unity = PlayUnits(bytes, system, new LiberaCoordinateBasis { AxisX = 1, AxisY = 2, AxisZ = 3, UnitsPerMetre = 1 });
        var unreal = PlayUnits(bytes, system, new LiberaCoordinateBasis { AxisX = 2, AxisY = 3, AxisZ = 1, UnitsPerMetre = 100 });
        Require(unity.Length == 2 && unreal.Length == 2, "Both Probe particles live in both bases.");
        for (var index = 0; index < 2; ++index)
        {
            for (var lane = 0; lane < unity[index].Length; ++lane)
                Require(Math.Abs(unity[index][lane] - unreal[index][lane]) < 1e-3,
                    $"Probe {index} lane {lane}: {unity[index][lane]} (m) vs {unreal[index][lane]} (cm) differ.");
            // The Field Graph sits at the effect's origin O, the owner's first position (#144 stage 5), and the Field is read
            // before this frame's move: the particles are 1 x (59/60) + 2 x (index + 1) m from O, so their Distance to the
            // 1 m box is that minus 1 m (1.98 and 3.98 m). A wrong unit or owner scale changes it by 100 or 2.
            var expected = UnitsOwnerSpeed * (UnitsFrames - 1) / 60.0 + UnitsOwnerScale * (index + 1) - 1;
            Require(Math.Abs(unity[index][1] - expected) < 1e-3,
                $"Probe {index}: Distance {unity[index][1]} m, expected {expected} m.");
        }
        var c = CultureInfo.InvariantCulture;
        var lines = new List<string>
        {
            $"system {system:D}",
            FormattableString.Invariant($"owner {UnitsOwnerStart} {UnitsOwnerSpeed} {UnitsOwnerScale} {UnitsFrames}"),
            FormattableString.Invariant($"camera 6 0 -20 {UnitsDistanceFactor}")
        };
        foreach (var reading in unity)
            lines.Add("probe " + string.Join(' ', reading.Select(value => value.ToString("R", c))));
        // units-decal.lfxp: the Magic circle reference (its Ground glow is a Direct Decal Renderer whose Render Graph
        // size is a constant box in metres) and "decal x y z", that box: an engine decal must be that many metres.
        var circle = ParticleSamples.Create("ReferenceMagicCircle");
        var decalSize = DecalSize(circle.Nodes, "Ground glow size");
        Require(decalSize is { Length: 3 }, "The Magic circle's Ground glow has a constant decal size.");
        File.WriteAllBytes(Path.Combine(directory, "units-decal.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(circle)));
        lines.Add("decal " + string.Join(' ', decalSize!.Select(value => value.ToString("R", c))));
        File.WriteAllLines(Path.Combine(directory, "units.txt"), lines);
    }

    // The value of the FloatX3 node named name anywhere in the graph and its child graphs.
    private static double[]? DecalSize(IEnumerable<GraphNodeSnapshot> nodes, string name)
    {
        foreach (var node in nodes)
        {
            if (node.Name == name && node.Parameters?.FirstOrDefault(parameter => parameter.Id == "value") is { } value)
                return [.. value.Value.EnumerateArray().Select(lane => lane.GetDouble())];
            if (node.ChildGraph is { } child && DecalSize(child.Nodes, name) is { } found) return found;
        }
        return null;
    }

    // Plays units.lfxp for UnitsFrames frames with the owner given in the basis' units and axes; returns each Probe
    // particle's colour (Nearest x, Distance, Inside, Force y), in particle order.
    private static double[][] PlayUnits(byte[] bytes, Guid system, LiberaCoordinateBasis basis)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<CreateHost>("libera_spawnable_host_create");
        var release = Export<Release>("libera_spawnable_host_release");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var setBasis = Export<SetBasis>("libera_spawnable_host_set_coordinate_basis");
        var setOwner = Export<SetOwner>("libera_spawnable_host_set_owner_matrix");
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            Check(setBasis(host, ref basis));
            int[] axes = [basis.AxisX, basis.AxisY, basis.AxisZ];
            for (var frame = 0; frame <= UnitsFrames; ++frame)
            {
                // The owner in host units: scale 2 on every axis (unitless), translation along effect x in host units.
                var owner = new double[12];
                for (var row = 0; row < 3; ++row) owner[row * 4 + row] = UnitsOwnerScale;
                var hostX = Math.Abs(axes[0]) - 1;
                owner[hostX * 4 + 3] = Math.Sign(axes[0]) * basis.UnitsPerMetre * (UnitsOwnerStart + UnitsOwnerSpeed * frame / 60.0);
                Check(setOwner(host, owner));
                Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
            }
            var key = system.ToByteArray(true);
            Check(count(host, key, out var alive));
            var readings = new double[alive][];
            for (var index = 0u; index < alive; ++index)
            {
                Check(particle(host, key, index, memory));
                readings[index] = [.. Enumerable.Range(3, 4).Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane))];
            }
            return readings;
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            Check(release(host));
        }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetBasis(ulong host, ref LiberaCoordinateBasis basis);
}
