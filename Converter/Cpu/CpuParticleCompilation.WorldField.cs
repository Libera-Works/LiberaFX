using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

public static partial class CpuParticleCompilation
{
    // The outputs of a World Field: the number of the value in Core (System::ParticleOps::worldField) and the kind of the output. In Core's order of the bits of "what".
    private static readonly (string Port, int Value, char Kind)[] WorldFieldOutputs =
    [
        ("influence", 0, 'n'), ("inside", 1, 'n'), ("distance", 2, 'n'), ("count", 3, 'n'), ("along", 13, 'n'), ("captured", 17, 'n'), ("sinceCaptured", 18, 'n'),
        ("captureOrder", 19, 'n'), ("density", 31, 'n'), ("temperature", 32, 'n'),
        ("direction", 4, 'v'), ("nearest", 7, 'v'), ("force", 10, 'v'), ("tangent", 14, 'v'), ("velocity", 20, 'v'),
        ("color", 23, 'c'), ("channels", 27, 'c')
    ];
    private const int WorldFieldOwnPlace = 1 << 17; // the bit after the outputs: the graph gives the place

    // World Field (#82 W2): reads a Field of this effect's World Field graph by name. One output that is always read at the particle is one hidden
    // read with the Field's table index and the value that it wants. Several outputs (#523), a place (#562) or Enabled (#521) make one
    // search that gives all of them: up to four numbers, three vectors and one colour; more begin another one.
    private static GraphSnapshot LowerWorldFields(GraphSnapshot graph, WorldFieldTable world)
    {
        var fields = graph.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleWorldField").ToArray();
        if (fields.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !fields.Contains(node)).ToList();
        var connections = graph.Connections.ToList();
        foreach (var field in fields)
        {
            var name = ParameterText(field, "field", "").Trim();
            if (name.Length == 0) throw new InvalidDataException($"World Field '{field.Name}' needs the name of a Field from this effect's World Field graph.");
            var index = world.IndexOf(name, field.Name);
            Guid Id(string role) => new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.WorldField.v1:{field.Id:D}:{role}")).AsSpan(0, 16), true);
            Guid Add(string role, string kind, params (string Id, string Type, object Value)[] parameters)
            {
                var definition = GraphNodeDefinition.Find(new(kind))!;
                nodes.Add(new GraphNodeSnapshot(Id(role), definition.Kind, definition.Name, field.X, field.Y, definition.PortType, definition.PortCategory,
                    Parameters: parameters.Length == 0 ? null : [.. parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))]));
                return Id(role);
            }

            var wires = connections.Where(edge => edge.SourceNodeId == field.Id).ToArray();
            var read = wires.Select(edge => edge.SourcePortId ?? "influence").Distinct(StringComparer.Ordinal).Select(port =>
                WorldFieldOutputs.FirstOrDefault(output => output.Port == port) is { Port: not null } output ? output : throw new InvalidDataException($"Unknown World Field output '{port}'.")).ToArray();
            var place = connections.FirstOrDefault(edge => edge.TargetNodeId == field.Id && edge.TargetPortId == "position");
            var wanted = connections.FirstOrDefault(edge => edge.TargetNodeId == field.Id && edge.TargetPortId == "enabled");
            var on = field.Parameters?.FirstOrDefault(parameter => parameter.Id == "enabled")?.Value is not { ValueKind: JsonValueKind.False };
            var sources = new Dictionary<string, (Guid Node, string? Port)>(StringComparer.Ordinal);
            if (read.Length == 1 && place is null && wanted is null && on)
            {
                var (port, value, kind) = read[0];
                sources[port] = (Add(port, kind switch { 'n' => "CpuParticleWorldFieldScalar", 'v' => "CpuParticleWorldFieldVec3", _ => "CpuParticleWorldFieldColor" },
                    ("kind", "int", value), ("field", "int", index)), "value");
            }
            else
            {
                // Core gives the outputs in the order of their bits, each kind in its own pins.
                var (numbers, vectors, colors) = (Of('n').Chunk(4).ToArray(), Of('v').Chunk(3).ToArray(), Of('c').Chunk(1).ToArray());
                for (var part = 0; part < Math.Max(numbers.Length, Math.Max(vectors.Length, colors.Length)); ++part)
                {
                    var what = place is null ? 0 : WorldFieldOwnPlace;
                    var search = Id("search" + part);
                    foreach (var (pins, pin) in new[] { (numbers.ElementAtOrDefault(part), "number"), (vectors.ElementAtOrDefault(part), "vector"), (colors.ElementAtOrDefault(part), "color") })
                        foreach (var (output, slot) in (pins ?? []).Select((output, slot) => (output, slot)))
                        {
                            what |= 1 << Array.IndexOf(WorldFieldOutputs, output);
                            sources[output.Port] = (search, pin + slot);
                        }
                    Add("search" + part, "CpuParticleWorldFieldValues", ("what", "int", what), ("field", "int", index), ("enabled", "bool", on));
                    if (place is not null) connections.Add(place with { TargetNodeId = search });
                    if (wanted is not null) connections.Add(wanted with { TargetNodeId = search });
                }
            }
            // Color (#103) and Channels (#100) use the four-lane colour read; Channels then becomes a Vector4.
            if (sources.TryGetValue("channels", out var lanes))
            {
                sources["channels"] = (Add("channels-vector", "ColorToVector4"), null);
                connections.Add(new GraphConnectionSnapshot(lanes.Node, sources["channels"].Node, "a", lanes.Port));
            }
            foreach (var edge in wires)
            {
                var (node, port) = sources[edge.SourcePortId ?? "influence"];
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = node, SourcePortId = port };
            }
            connections.RemoveAll(edge => edge.TargetNodeId == field.Id);

            (string Port, int Value, char Kind)[] Of(char kind) => [.. read.Where(output => output.Kind == kind).OrderBy(output => Array.IndexOf(WorldFieldOutputs, output))];
        }
        return graph with { Nodes = nodes, Connections = connections };
    }
}
