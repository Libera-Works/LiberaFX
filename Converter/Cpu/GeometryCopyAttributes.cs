using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #539 The attributes that a Copy to Points gives to its copies: Copy, their number, and CopyCenter, the place of the point that the copy
/// stands on. They are columns of the scope as those of a Point Set, and only when something in the scope reads them.
/// </summary>
internal static class GeometryCopyAttributes
{
    public static IReadOnlyList<PointAttributeColumns.Column> All { get; } = [new("Copy", 1), new("CopyCenter", 3)];

    /// <summary>Those that the scope reads, if one of its models makes copies.</summary>
    public static IReadOnlyList<PointAttributeColumns.Column> Read(GraphSnapshot scope)
    {
        if (!Copies(scope)) return [];
        var reads = PointSetLibraryColumns.Reads(scope);
        return [.. All.Where(column => reads.Contains(column.Name))];
    }

    private static bool Copies(GraphSnapshot graph) => graph.Nodes.Any(node => Copies(node) || node.ChildGraph is { } child && Copies(child));

    private static bool Copies(GraphNodeSnapshot node) => node.Kind.Value == ProceduralGeometryGraph.CopyKind;

    /// <summary>The model with the numbers of these columns in its Copy to Points cards.</summary>
    public static GraphNodeSnapshot Bind(GraphNodeSnapshot model, IReadOnlyList<PointAttributeColumns.Column> columns)
    {
        var numbers = All.Select(column => columns.ToList().FindIndex(item => item == column)).ToArray();
        if (numbers.All(number => number < 0) || model.ChildGraph is not { } child || !child.Nodes.Any(Copies)) return model;
        string[] names = [ProceduralGeometryGraph.CopyColumn, ProceduralGeometryGraph.CenterColumn];
        return model with
        {
            ChildGraph = child with
            {
                Nodes = [.. child.Nodes.Select(node => !Copies(node) ? node : node with
                {
                    Parameters = [.. (node.Parameters ?? []).Where(value => !names.Contains(value.Id)),
                        .. names.Zip(numbers, (name, number) => new NodeParameterSnapshot(name, "float", JsonSerializer.SerializeToElement((double)number)))]
                })]
            }
        };
    }
}
