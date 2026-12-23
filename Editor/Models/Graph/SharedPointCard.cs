using System.Text.Json;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #218: the two parameters by which an External Points card holds a shared name. The user picks the entry (its id); the name last
/// seen follows by itself and finds the entry again in a list that was made anew.
/// </summary>
public static class SharedPointCard
{
    public const string IdParameter = "shared";
    public const string NameParameter = "sharedName";

    public static bool Is(GraphNodeKind kind) => kind.Value == PointSetTable.ExternalPointsKind;

    /// <summary>The name last seen has no field: the drop-down of the id shows it.</summary>
    public static bool HasNoField(GraphNodeKind kind, string parameter) => parameter == NameParameter && Is(kind);

    /// <summary>The parameters after <paramref name="changed"/> was edited: the name last seen follows the id.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> Edited(IReadOnlyList<NodeParameterSnapshot> parameters, string changed)
    {
        if (changed != IdParameter) return parameters;
        var id = parameters.FirstOrDefault(item => item.Id == IdParameter)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";
        var name = id.Length == 0 ? "" : Guid.TryParse(id, out var key) ? SharedPointNames.Find(key)?.Name : null;
        if (name is null) return parameters; // not in the list: the name last seen may still find it
        return [.. parameters.Where(item => item.Id != NameParameter), new(NameParameter, "string", JsonSerializer.SerializeToElement(name))];
    }
}
