using LiberaFx.Models.Graph;
using Source = LiberaFx.Services.Compilation.CameraLoweringBuilder.Source;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// Owner Discontinuity (#128, docs/design/camera-views.md "Owner discontinuity"): the effect's owner jumped this frame
/// (a camera cut, a switch to another camera or bone, a teleport). The game reports it, or the engine glue detects it,
/// through four reserved Game I/O properties; the node lowers into Input Property nodes reading them plus ordinary
/// math, so the runtime needs nothing new. What the effect does about it is ordinary graph wiring (no hidden policy):
/// Then / Happened feed an Emission burst (prefill), a Particle input that zeroes Life (kill) or adds Offset to Position
/// (relocate); Kind and Distance let it branch.
/// </summary>
public static class OwnerDiscontinuityLowering
{
    public const string Kind = "OwnerDiscontinuity";
    /// <summary>Built-in Kind values the engine glue reports; a game's own report passes any value of 0 or more.</summary>
    public const double KindReattached = -1, KindTeleport = -2, KindCameraCut = -3;
    private const int CompareGreater = 5, CompareEachUpdate = 1;
    private const int PropertyFloat = 0, PropertyMatrix = 5;

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes.Where(node => GameIoSchema.IsNode(node.Kind)))
        {
            var name = node.Parameters?.FirstOrDefault(item => item.Id == "name")?.Value;
            // Lowered nodes (a second pass sees them) carry the property name as their node name too.
            if (name is { ValueKind: System.Text.Json.JsonValueKind.String } text &&
                text.GetString()!.StartsWith(GameIoSchema.DiscontinuityProperty, StringComparison.Ordinal) &&
                (node.Kind.Value != "InputProperty" || node.Name != text.GetString()))
                throw new InvalidDataException("The Game I/O name is reserved for Owner Discontinuity.");
        }
        var sources = graph.Nodes.Where(node => node.Kind.Value == Kind).ToArray();
        if (sources.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => node.Kind.Value != Kind).ToList();
        var edges = graph.Connections.ToList();
        // One set of reserved properties per effect, shared by every Owner Discontinuity node.
        var shared = new CameraLoweringBuilder("OwnerDiscontinuity.Properties", sources[0], nodes, edges);
        Source Property(string name, int type) => new(shared.Named("InputProperty", name, name,
            ("name", "string", name), ("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000001", type)), "value");
        var happened = Property(GameIoSchema.DiscontinuityProperty, PropertyFloat);
        var kind = Property(GameIoSchema.DiscontinuityKindProperty, PropertyFloat);
        var previous = Property(GameIoSchema.DiscontinuityPreviousProperty, PropertyMatrix);
        var next = Property(GameIoSchema.DiscontinuityNextProperty, PropertyMatrix);
        foreach (var source in sources)
        {
            var b = new CameraLoweringBuilder(Kind, source, nodes, edges);
            var then = b.Node("Compare", "then", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", CompareGreater),
                ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", CompareEachUpdate));
            b.Wire(happened, then, "a");
            b.Wire(b.Float("half", 0.5), then, "b");
            var inverse = b.Node("MatrixInverse", "inverse");
            b.Wire(previous, inverse, "matrix");
            var delta = b.Node("MatrixMultiply", "delta");
            b.Wire(next, delta, "parent");
            b.Wire(new(inverse, "value"), delta, "local");
            var from = b.Node("MatrixAxes", "from");
            b.Wire(previous, from, "matrix");
            var to = b.Node("MatrixAxes", "to");
            b.Wire(next, to, "matrix");
            var offset = b.Op("SubtractVector3", "offset", ("a", new Source(to, "translation")), ("b", new Source(from, "translation")));
            var distance = b.Op("LengthVector3", "distance", ("a", offset));
            CameraLoweringBuilder.Redirect(source, new Dictionary<string, Source>(StringComparer.Ordinal)
            {
                ["then"] = new(then, "event"), ["active"] = happened, ["kind"] = kind, ["offset"] = offset,
                ["distance"] = distance, ["delta"] = new(delta, "value"), ["previous"] = previous, ["next"] = next
            }, edges);
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
}
