using System.Text.Json;
using System.Text.Json.Nodes;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #127 step 6 (docs/design/camera-views.md): the Render View a package scope draws into. The effect root and every
/// Spawnable Group carry one name (GraphSnapshot.RenderView, null = <see cref="Game"/>); the compiler writes it into
/// the scope's render configuration as "renderView". #128: engines draw a scope only into cameras that draw its view (a
/// camera without view tags draws Game; a tagged or mapped camera draws the views it names) and log a view no camera draws.
/// </summary>
public static class RenderViews
{
    public const string Game = "Game";
    public const string Property = "renderView";
    public const int MaximumLength = 32;

    /// <summary>The name a scope draws into: Game when unset.</summary>
    public static string Effective(string? name) => string.IsNullOrEmpty(name) ? Game : name;

    /// <summary>Letters, digits and '_', 1 to 32 characters (null = Game).</summary>
    public static bool IsValid(string? name) =>
        name is null || name.Length is > 0 and <= MaximumLength && name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');

    /// <summary>The stored form: trimmed, null for Game or empty. Throws on an invalid name.</summary>
    public static string? Normalize(string? name)
    {
        var trimmed = name?.Trim();
        if (string.IsNullOrEmpty(trimmed) || trimmed == Game) return null;
        if (!IsValid(trimmed))
            throw new InvalidDataException($"Render View '{trimmed}' must be 1 to {MaximumLength} letters, digits or '_'.");
        return trimmed;
    }

    /// <summary>Every scope's Render View by container id (Guid.Empty = the effect root), validated.</summary>
    public static Dictionary<Guid, string?> Collect(GraphSnapshot root)
    {
        var views = new Dictionary<Guid, string?> { [Guid.Empty] = Normalize(root.RenderView) };
        void Visit(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (node.ChildGraph is not { } child) continue;
                if (node.Kind == GraphNodeKind.SpawnableGroup) views[node.Id] = Normalize(child.RenderView);
                Visit(child);
            }
        }
        Visit(root);
        return views;
    }

    /// <summary>Writes the scope's Render View into its render configuration JSON.</summary>
    public static byte[] AddTo(byte[] render, string? renderView)
    {
        var root = JsonNode.Parse(render)!.AsObject();
        root[Property] = Effective(Normalize(renderView));
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }
}
