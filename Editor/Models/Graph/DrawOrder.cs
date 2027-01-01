using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

// Draw order (docs/design/sort-order.md §1, §3, #130). Every renderer card (a node with renderer cards) stores its place
// in the Draw Stack in two hidden parameters that the definition loader adds next to renderTarget / targetBlend:
// "sortGroup" (the Sort Group's name; "" = the scope's first group) and "sortOrder" (an int; lower draws first).
// A scope is the effect root or a Spawnable Group (each instance is placed and sorted on its own). A scope's Sort Groups
// are GraphSnapshot.SortGroups on the root and the hidden "sortGroups" parameter (JSON) of a Spawnable Group; an empty
// list means one group "Default" with Global Order 0. A section is (scope, Target, group): the Framebuffer has one section
// per Sort Group, each Render Texture slot one plain section. Inside a section renderers are ranked by sortOrder, ties
// by their order in the graph (the package order).

/// <summary>A Sort Group of a scope: renderers of one group sort together; Global Order maps to the engine's priority.</summary>
public sealed record SortGroup(
    [property: JsonPropertyName("name")] string Name,
    [property: JsonPropertyName("globalOrder")] int GlobalOrder = 0);

/// <summary>One renderer card in the Draw Stack.</summary>
public sealed record DrawOrderEntry(
    GraphNodeSnapshot Renderer,
    // The CPU Particle, GPU Particle or Direct Draw that holds the renderer; always set (a Ribbon renderer is a card too, #155).
    GraphNodeSnapshot? Owner,
    // The graph path of the graph holding the renderer.
    IReadOnlyList<Guid> GraphPath,
    string? Slot,
    string StoredGroup,
    int GroupIndex,
    int SortOrder,
    // Position in the scope's graph order (the tie-breaker).
    int Sequence)
{
    /// <summary>The graph path of the graph holding the owner (or the renderer itself when standalone).</summary>
    public IReadOnlyList<Guid> OwnerPath => Owner is null ? GraphPath : GraphPath.Take(GraphPath.Count - 1).ToArray();

    /// <summary>The card context the renderer sits in (cpuParticle, gpuParticle, directDraw).</summary>
    public string Context => Owner is null ? RendererCardContext.CpuParticle
        : DirectDrawSchema.IsNode(Owner.Kind) ? RendererCardContext.DirectDraw
        : Services.Gpu.GpuParticleEditorService.IsGpu(Owner.Kind) ? RendererCardContext.GpuParticle
        : RendererCardContext.CpuParticle;
}

/// <summary>A section of a scope: the Framebuffer's Sort Group <see cref="GroupIndex"/>, or a Render Texture slot.</summary>
public sealed record DrawOrderSection(string? Slot, int? GroupIndex, IReadOnlyList<DrawOrderEntry> Entries);

/// <summary>A scope of the Draw Stack: the effect root (GroupId null) or a Spawnable Group.</summary>
public sealed class DrawOrderScope
{
    internal DrawOrderScope(Guid? groupId, string name, IReadOnlyList<Guid> graphPath, IReadOnlyList<SortGroup> groups)
    {
        GroupId = groupId;
        Name = name;
        GraphPath = graphPath;
        Groups = groups;
    }

    public Guid? GroupId { get; }
    public string Name { get; }
    /// <summary>The path of the scope's own graph (empty for the root).</summary>
    public IReadOnlyList<Guid> GraphPath { get; }
    /// <summary>The effective Sort Groups (never empty).</summary>
    public IReadOnlyList<SortGroup> Groups { get; }
    public List<DrawOrderEntry> Entries { get; } = [];

    /// <summary>The entries of one section in draw order (rank 0 first).</summary>
    public IReadOnlyList<DrawOrderEntry> Section(string? slot, int? groupIndex) => Entries
        .Where(entry => entry.Slot == slot && (slot is not null || entry.GroupIndex == groupIndex))
        .OrderBy(entry => entry.SortOrder).ThenBy(entry => entry.Sequence).ToArray();

    /// <summary>
    /// The sections in Draw Stack order: one Framebuffer section per Sort Group (empty ones included, so a renderer can be
    /// moved into them), then one per Render Texture slot in use, in the project's slot order.
    /// </summary>
    public IReadOnlyList<DrawOrderSection> Sections() =>
    [
        .. Groups.Select((_, index) => new DrawOrderSection(null, index, Section(null, index))),
        .. RenderTargets.TargetOrder(Entries.Select(entry => entry.Slot)).OfType<string>()
            .Select(slot => new DrawOrderSection(slot, null, Section(slot, null)))
    ];
}

public static class DrawOrder
{
    public const string GroupParameterId = "sortGroup";
    public const string OrderParameterId = "sortOrder";
    /// <summary>The hidden parameter of a Spawnable Group holding its Sort Groups (a JSON array of {name, globalOrder}).</summary>
    public const string ScopeGroupsParameterId = "sortGroups";
    public const string DefaultGroupName = "Default";
    public const int MaximumGroups = 16;
    /// <summary>Global Order maps to engine priorities; the narrowest of them (Godot render_priority) is −128..127.</summary>
    public const int MinimumGlobalOrder = -128;
    public const int MaximumGlobalOrder = 127;
    public static readonly IReadOnlyList<SortGroup> DefaultGroups = [new(DefaultGroupName, 0)];
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web);

    /// <summary>The effective list: the stored one, or one Default group when none is stored.</summary>
    public static IReadOnlyList<SortGroup> Effective(IReadOnlyList<SortGroup>? groups) => groups is { Count: > 0 } ? groups : DefaultGroups;

    /// <summary>Group names follow the slot name rule: a letter, then letters, digits and '_' (at most 64).</summary>
    public static bool IsGroupName(string? name) => RenderTargets.IsSlotName(name);

    public static void Validate(IReadOnlyList<SortGroup>? groups)
    {
        if (groups is null || groups.Count == 0) return;
        if (groups.Count > MaximumGroups)
            throw new InvalidDataException($"A scope has at most {MaximumGroups} Sort Groups.");
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var group in groups)
        {
            if (group is null || !IsGroupName(group.Name))
                throw new InvalidDataException("A Sort Group name starts with a letter and has only letters, digits and '_' (at most 64).");
            if (!names.Add(group.Name))
                throw new InvalidDataException($"Sort Group '{group.Name}' is defined twice.");
            if (group.GlobalOrder is < MinimumGlobalOrder or > MaximumGlobalOrder)
                throw new InvalidDataException($"Sort Group '{group.Name}': Global Order is {MinimumGlobalOrder}..{MaximumGlobalOrder}.");
        }
    }

    /// <summary>Normalizes a stored list: null when it is empty (the default applies).</summary>
    public static IReadOnlyList<SortGroup>? Normalize(IReadOnlyList<SortGroup>? groups)
    {
        if (groups is not { Count: > 0 }) return null;
        Validate(groups);
        return groups.ToArray();
    }

    public static string Serialize(IReadOnlyList<SortGroup>? groups)
    {
        if (groups is not { Count: > 0 }) return "";
        Validate(groups);
        return JsonSerializer.Serialize(groups, Options);
    }

    public static IReadOnlyList<SortGroup>? Parse(string? json)
    {
        if (string.IsNullOrWhiteSpace(json)) return null;
        List<SortGroup>? groups;
        try { groups = JsonSerializer.Deserialize<List<SortGroup>>(json, Options); }
        catch (JsonException error) { throw new InvalidDataException("A Sort Group list is not valid JSON: " + error.Message); }
        return Normalize(groups);
    }

    /// <summary>The stored Sort Groups of a Spawnable Group (null = default).</summary>
    public static IReadOnlyList<SortGroup>? StoredGroups(GraphNodeSnapshot spawnable) =>
        Parse(Text(spawnable.Parameters, ScopeGroupsParameterId));

    public static string Group(IReadOnlyList<NodeParameterSnapshot>? parameters) => Text(parameters, GroupParameterId);

    public static int Order(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == OrderParameterId)?.Value is { ValueKind: JsonValueKind.Number } value &&
        value.TryGetInt32(out var order) ? order : 0;

    /// <summary>The group a stored name resolves to: "" or an unknown name is the first group.</summary>
    public static int GroupIndex(IReadOnlyList<SortGroup> groups, string? name)
    {
        if (string.IsNullOrEmpty(name)) return 0;
        for (var index = 0; index < groups.Count; index++)
            if (string.Equals(groups[index].Name, name, StringComparison.Ordinal)) return index;
        return 0;
    }

    public static bool IsRenderer(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { RendererCards.Count: > 0 };

    /// <summary>
    /// Every scope of a document with its renderer cards: the root first, then each Spawnable Group depth first. A scope's
    /// renderers are those in its graph and in the child graphs of its nodes (particles, Direct Draws, groups), not in
    /// child Spawnable Groups (the same set the compiler gives the scope).
    /// </summary>
    public static IReadOnlyList<DrawOrderScope> Build(GraphSnapshot root, string rootName = "Effect")
    {
        var scopes = new List<DrawOrderScope>();
        void Scope(GraphSnapshot graph, Guid? groupId, string name, IReadOnlyList<Guid> path, IReadOnlyList<SortGroup> groups)
        {
            var scope = new DrawOrderScope(groupId, name, path, groups);
            scopes.Add(scope);
            var nested = new List<(GraphNodeSnapshot Node, IReadOnlyList<Guid> Path)>();
            void Visit(GraphSnapshot current, IReadOnlyList<Guid> currentPath, GraphNodeSnapshot? container)
            {
                foreach (var node in current.Nodes)
                {
                    if (node.Kind == GraphNodeKind.SpawnableGroup)
                    {
                        if (node.ChildGraph is not null) nested.Add((node, [.. currentPath, node.Id]));
                        continue;
                    }
                    if (IsRenderer(node.Kind))
                    {
                        var owner = container is not null && (CpuParticleSchema.HasChild(container.Kind) ||
                            Services.Gpu.GpuParticleEditorService.IsGpu(container.Kind)) ? container : null;
                        var stored = Group(node.Parameters);
                        scope.Entries.Add(new DrawOrderEntry(node, owner, currentPath, RenderTargets.Slot(node), stored,
                            GroupIndex(groups, stored), Order(node.Parameters), scope.Entries.Count));
                        continue;
                    }
                    if (node.ChildGraph is { } child) Visit(child, [.. currentPath, node.Id], node);
                }
            }
            Visit(graph, path, null);
            foreach (var (node, childPath) in nested)
                Scope(node.ChildGraph!, node.Id, node.Name, childPath, Effective(StoredGroups(node)));
        }
        Scope(root, null, rootName, [], Effective(Normalize(root.SortGroups)));
        return scopes;
    }

    /// <summary>The scope whose graph holds a graph path: the innermost Spawnable Group on the path, or the root.</summary>
    public static DrawOrderScope ScopeOfPath(IReadOnlyList<DrawOrderScope> scopes, IReadOnlyList<Guid> graphPath) =>
        scopes.Where(scope => scope.GraphPath.Count <= graphPath.Count && scope.GraphPath.SequenceEqual(graphPath.Take(scope.GraphPath.Count)))
            .MaxBy(scope => scope.GraphPath.Count)!;

    public static (DrawOrderScope Scope, DrawOrderEntry Entry)? Find(IReadOnlyList<DrawOrderScope> scopes, Guid rendererId) =>
        scopes.SelectMany(scope => scope.Entries.Select(entry => (scope, entry))).FirstOrDefault(item => item.entry.Renderer.Id == rendererId)
            is { scope: not null } found ? (found.scope, found.entry) : null;

    /// <summary>
    /// The place of every renderer among those of its scope that draw into the same target, group after group, and its group index (Framebuffer
    /// only): what the package's "target" carries (sort-order.md §3). The groups of a scope have one point to sort by, so with equal Global
    /// Orders only these places say which draw covers the other. Core puts the scopes one after the other (#647): places that counted
    /// through the document would give Effect nodes of one file different bodies.
    /// </summary>
    public static IReadOnlyDictionary<Guid, (int? Group, int Order)> Ranks(DrawOrderScope scope)
    {
        var ranks = new Dictionary<Guid, (int? Group, int Order)>();
        var next = new Dictionary<string, int>(StringComparer.Ordinal); // by slot; "" is the Framebuffer
        foreach (var section in scope.Sections())
            foreach (var entry in section.Entries)
            {
                var order = next.GetValueOrDefault(section.Slot ?? "");
                ranks[entry.Renderer.Id] = (section.GroupIndex, order);
                next[section.Slot ?? ""] = order + 1;
            }
        return ranks;
    }

    internal static string Text(IReadOnlyList<NodeParameterSnapshot>? parameters, string id) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() ?? "" : "";
}
