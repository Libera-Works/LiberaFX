using System.Runtime.CompilerServices;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #360 (docs/design/graph-group-inputs.md): where a Graph Group can be used. The nodes inside decide where it works; its author can only
/// narrow that (<see cref="GraphSnapshot.GroupPlaces"/>). The Node List, placing a group, the red frames and the compilers ask here.
/// </summary>
public static class GroupPlaces
{
    // A graph never changes, so what was worked out for it stays true.
    private static readonly ConditionalWeakTable<GraphSnapshot, NodeAvailabilityProblem?[]> Worked = new();
    private static readonly NodeAvailabilityProblem Works = new(null!, [], default, null);

    /// <summary>The places the settings of a group name: an ordinary node's, the kernels and the GPU Render Graph, and any other it works in.</summary>
    public static IReadOnlyList<NodePlace> Shown(GraphSnapshot group) => NodePlaces.Named
        .Where(place => !IsCodeInPicture(group, place)).Where(place => NodePlaces.DefaultPlaces.Contains(place) || place == NodePlace.GpuRender || !IsOnlyFrame(group) && Problem(group, place) is null).ToArray();

    /// <summary>The first node inside that is not usable in <paramref name="place"/>, or null when the group works there.</summary>
    public static NodeAvailabilityProblem? Problem(GraphSnapshot group, NodePlace place)
    {
        var known = Worked.GetValue(group, _ => new NodeAvailabilityProblem?[Enum.GetValues<NodePlace>().Length]);
        return (known[(int)place] ??= NodeAvailability.Problems(group, place, []).FirstOrDefault() ?? Works) is var found && ReferenceEquals(found, Works) ? null : found;
    }

    /// <summary>
    /// A Code node in the graph of a picture (#612): its signs, numbers and ordinary calls become nodes that a picture does not have, so only a text of
    /// <c>image.…</c> calls would work. Until the text speaks the nodes of pictures, it is refused as a whole.
    /// </summary>
    public static bool IsCodeInPicture(GraphSnapshot? group, NodePlace place) => group?.Code is not null && (place is NodePlace.ProceduralTexture or NodePlace.ProceduralMaterial);
    public const string NoCodeInPicture = "a Code node cannot calculate a picture yet: use the image nodes, or turn it into nodes.";

    /// <summary>Whether the author lets the group be used in <paramref name="place"/>.</summary>
    public static bool Allows(GraphSnapshot group, NodePlace place) => group.GroupPlaces is not { } allowed || allowed.Contains(NodePlaces.Id(place));

    public static bool IsUsable(GraphSnapshot group, NodePlace place) => !IsCodeInPicture(group, place) && Allows(group, place) && Problem(group, place) is null;

    /// <summary>What an author chose, as it is stored: null while every place the group works in is chosen, so that a later change inside can add places.</summary>
    public static IReadOnlyList<string>? Store(GraphSnapshot group, IEnumerable<NodePlace> chosen)
    {
        var works = Shown(group).Where(place => Problem(group, place) is null).ToArray();
        var kept = works.Intersect(chosen).ToArray();
        if (kept.Length == 0) throw new ArgumentException("A group must stay usable in at least one place where it works.");
        return kept.Length == works.Length ? null : kept.Select(NodePlaces.Id).ToArray();
    }

    /// <summary>Loading refuses a name that is no place.</summary>
    public static void Validate(GraphSnapshot graph)
    {
        if (graph.GroupPlaces is not { } places) return;
        if (places.Count == 0 || places.Distinct(StringComparer.Ordinal).Count() != places.Count || places.Any(id => !NodePlaces.TryParsePlace(id, out _)))
            throw new InvalidDataException("The places of a group must be different names of places, at least one.");
    }

    public static bool Equal(GraphSnapshot left, GraphSnapshot right) =>
        ReferenceEquals(left.GroupPlaces, right.GroupPlaces) || left.GroupPlaces is { } a && right.GroupPlaces is { } b && a.SequenceEqual(b);

    // Reroutes, pins and comments work everywhere, which says nothing.
    private static bool IsOnlyFrame(GraphSnapshot group) => group.Nodes.All(node => GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind) ||
        node.Kind == GraphNodeKind.Comment || node.Kind.Value is "Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage" || node.ChildGraph is { } child && IsOnlyFrame(child));
}
