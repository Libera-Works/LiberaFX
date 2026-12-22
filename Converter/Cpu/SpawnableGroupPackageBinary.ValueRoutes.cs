using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #369 R4 (docs/design/root-as-spawnable.md §8.5): the values that go from a running instance up to its parent, header flag 8192.
//   i32 count (1 or more), then per route, inner scopes first and the rows of one value together:
//     u8[16] container    the Spawnable Group the value comes from
//     u8[16] source       the value's node in it
//     u8[16] target       the node in the parent scope that is written; nothing in the graph computes it
//     i32    width        1..4
//     u8 + u8[16] signal  present: written just before this Signal of the container reaches the parent, from the instance that
//                         fired; absent: written after each step from the youngest running instance
public static partial class SpawnableGroupPackageBinary
{
    private static void WriteValueRoutes(BinaryWriter writer, IReadOnlyList<SpawnableValueRoute> routes, IReadOnlyList<SpawnableTemplate> templates)
    {
        RequireValueRoutes(routes, templates);
        WriteCount(writer, routes.Count);
        foreach (var route in routes)
        {
            WriteGuid(writer, route.SourceContainerId);
            WriteGuid(writer, route.SourceNodeId);
            WriteGuid(writer, route.TargetNodeId);
            writer.Write(route.Width);
            WriteOptionalGuid(writer, route.SignalNodeId);
        }
    }

    private static IReadOnlyList<SpawnableValueRoute> ReadValueRoutes(BinaryReader reader, IReadOnlyList<SpawnableTemplate> templates)
    {
        var routes = new SpawnableValueRoute[ReadCount(reader)];
        for (var index = 0; index < routes.Length; index++)
            routes[index] = new(ReadGuid(reader), ReadGuid(reader), ReadGuid(reader), reader.ReadInt32(), ReadOptionalGuid(reader));
        RequireValueRoutes(routes, templates);
        return Array.AsReadOnly(routes);
    }

    private static void RequireValueRoutes(IReadOnlyList<SpawnableValueRoute> routes, IReadOnlyList<SpawnableTemplate> templates)
    {
        var containers = templates.Select(template => template.ContainerId).ToHashSet();
        if (routes.Count == 0 || routes.Any(route => route.Width is < 1 or > 4 || !containers.Contains(route.SourceContainerId) ||
                route.SourceNodeId == Guid.Empty || route.TargetNodeId == Guid.Empty || route.SignalNodeId == Guid.Empty))
            throw new InvalidDataException("Invalid value route of a Spawnable Group.");
    }
}
