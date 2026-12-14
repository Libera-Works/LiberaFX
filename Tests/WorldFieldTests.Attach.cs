using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// #164 engine content: an effect attached to a bone (socket) of an animated character follows it. Three particle
// systems, Pin X / Pin Y / Pin Z, each hold one particle at a fixed point of their owner: (1, 0, 0), (0, 2, 0) and
// (0, 0, 3) m, drawn through Owner Matrix -> Draw Matrix with 2 cm sprites and Auto bounds without padding, so each
// system's draw box is centred on its particle. Every engine attaches the effect to a bone, moves, turns and scales the
// character and the bone while it plays, and checks each box centre against the effect's own world transform applied
// to the local point (host units and axes): a socket the adapter ignores, a missing rotation or scale, or a transform
// taken once at play shows as a wrong centre.
internal static partial class WorldFieldTests
{
    internal static readonly double[][] AttachPins = [[1, 0, 0], [0, 2, 0], [0, 0, 3]];
    internal const double AttachSpriteSize = .02;
    internal const int AttachFrames = 30;

    internal static GraphSnapshot AttachEffect()
    {
        string[] names = ["Pin X", "Pin Y", "Pin Z"];
        var systems = AttachPins.Select((pin, index) =>
        {
            var system = System(names[index], (spawn, output, nodes, edges) =>
            {
                var position = Node("FloatX3", Parameter("value", "vector3", pin));
                var size = Node("FloatX2", Parameter("value", "vector2", new[] { AttachSpriteSize, AttachSpriteSize }));
                var life = Node("Float", Parameter("value", "float", 1000d));
                nodes.AddRange([position, size, life]);
                edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId is "size" or "life");
                edges.AddRange([new(position.Id, output.Id, "position"), new(size.Id, output.Id, "size"), new(life.Id, output.Id, "life")]);
            }, (update, output, nodes, edges) => { });
            // Not a World Field writer: the pins only draw.
            return system with { Parameters = system.Parameters!.Where(parameter => parameter.Id != WorldFieldTable.WriteParameter).ToArray() };
        }).ToArray();
        return BoundsTests.WithBounds(OwnerPlaced(new GraphSnapshot(systems, [])), (RendererBounds.PaddingParameterId, "float", 0.0));
    }

    // Writes attach.lfxp and attach.txt ("frames N", "size S" and one "pin x y z" per system, in metres, effect axes).
    internal static void WriteAttachFixture(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = AttachEffect();
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(directory, "attach.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        var c = CultureInfo.InvariantCulture;
        File.WriteAllLines(Path.Combine(directory, "attach.txt"),
        [
            FormattableString.Invariant($"frames {AttachFrames}"),
            FormattableString.Invariant($"size {AttachSpriteSize}"),
            .. AttachPins.Select(pin => "pin " + string.Join(' ', pin.Select(value => value.ToString("R", c))))
        ]);
    }

    // .NET side: the fixture compiles to three owner-placed CPU systems, each drawn through the Owner Matrix.
    internal static void CheckAttachFixture()
    {
        var graph = AttachEffect();
        GraphValidator.ValidateDocument(graph);
        var systems = graph.Nodes.Where(node => node.Kind.Value == "CpuParticle").ToArray();
        var owner = graph.Nodes.Single(node => node.Kind.Value == "OwnerMatrix");
        Require(systems.Length == 3 && systems.All(system => graph.Connections.Any(edge =>
                edge.SourceNodeId == owner.Id && edge.TargetNodeId == system.Id && edge.TargetPortId == "drawMatrix")),
            "Each pin system is drawn through the Owner Matrix.");
        Require(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)).Length > 0, "The attach fixture compiles.");
    }
}
