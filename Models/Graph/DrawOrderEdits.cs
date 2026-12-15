using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Draw Stack edits (sort-order.md §1, §3): each returns a new document snapshot, so the editor applies it as one undo
/// step and copy, paste and undo treat the order like any parameter. Only values that change are written.
/// </summary>
public static class DrawOrderEdits
{
    /// <summary>
    /// Moves a renderer to <paramref name="index"/> of a section of its own scope and Target. Under the Framebuffer
    /// <paramref name="groupIndex"/> picks the Sort Group (null keeps the current one); a slot section ignores it. The
    /// destination section (and the source section when the group changes) is renumbered 0..n−1.
    /// </summary>
    public static GraphSnapshot Move(GraphSnapshot root, Guid rendererId, int? groupIndex, int index)
    {
        var scopes = DrawOrder.Build(root);
        if (DrawOrder.Find(scopes, rendererId) is not { } found)
            throw new InvalidOperationException("The renderer is not in the Draw Stack.");
        var (scope, entry) = found;
        int? group = entry.Slot is null ? groupIndex ?? entry.GroupIndex : null;
        if (group is { } target && (target < 0 || target >= scope.Groups.Count))
            throw new ArgumentOutOfRangeException(nameof(groupIndex), "Unknown Sort Group.");
        var changes = new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>();
        var destination = scope.Section(entry.Slot, group).Where(item => item.Renderer.Id != rendererId).ToList();
        destination.Insert(Math.Clamp(index, 0, destination.Count), entry);
        Renumber(destination, changes);
        if (entry.Slot is null && group != entry.GroupIndex)
        {
            Renumber(scope.Section(null, entry.GroupIndex).Where(item => item.Renderer.Id != rendererId).ToList(), changes);
            var name = group == 0 ? "" : scope.Groups[group!.Value].Name;
            changes[rendererId] = With(changes.GetValueOrDefault(rendererId) ?? entry.Renderer.Parameters, DrawOrder.GroupParameterId, "string",
                JsonSerializer.SerializeToElement(name));
        }
        return changes.Count == 0 ? root : Apply(root, changes);
    }

    /// <summary>
    /// Moves a renderer to <paramref name="index"/> of any section in its own scope (including across Targets when
    /// <see cref="RendererCard.Accepts"/> allows <paramref name="targetSlot"/>). Rewrites target, sortGroup, and sortOrder
    /// in one snapshot.
    /// </summary>
    public static GraphSnapshot MoveToTarget(GraphSnapshot root, Guid rendererId, string? targetSlot, int? groupIndex, int index)
    {
        var scopes = DrawOrder.Build(root);
        if (DrawOrder.Find(scopes, rendererId) is not { } found)
            throw new InvalidOperationException("The renderer is not in the Draw Stack.");
        var (scope, entry) = found;
        var card = GraphNodeDefinition.Find(entry.Renderer.Kind)?.Card(entry.Context);
        if (card is not null && !card.Accepts(RenderTargets.Kind(targetSlot)))
            throw new InvalidOperationException("This renderer cannot draw into the selected Target.");
        if (targetSlot == entry.Slot)
            return Move(root, rendererId, groupIndex, index);

        int? group = targetSlot is null ? groupIndex ?? 0 : null;
        if (group is { } target && (target < 0 || target >= scope.Groups.Count))
            throw new ArgumentOutOfRangeException(nameof(groupIndex), "Unknown Sort Group.");

        var changes = new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>();
        Renumber(scope.Section(entry.Slot, entry.GroupIndex).Where(item => item.Renderer.Id != rendererId).ToList(), changes);

        var destination = scope.Section(targetSlot, group).Where(item => item.Renderer.Id != rendererId).ToList();
        destination.Insert(Math.Clamp(index, 0, destination.Count), entry);
        Renumber(destination, changes);

        var currentParams = changes.GetValueOrDefault(rendererId) ?? entry.Renderer.Parameters;
        currentParams = With(currentParams, RenderTargets.ParameterId, "string", JsonSerializer.SerializeToElement(targetSlot ?? ""));
        var groupName = targetSlot is null && group is > 0 ? scope.Groups[group.Value].Name : "";
        currentParams = With(currentParams, DrawOrder.GroupParameterId, "string", JsonSerializer.SerializeToElement(groupName));
        changes[rendererId] = currentParams;

        return Apply(root, changes);
    }

    /// <summary>Adds a Sort Group named Group1, Group2, … at the end of a scope's list (Global Order 0).</summary>
    public static GraphSnapshot AddGroup(GraphSnapshot root, Guid? scopeId, out string name)
    {
        var scope = Scope(root, scopeId);
        if (scope.Groups.Count >= DrawOrder.MaximumGroups)
            throw new InvalidOperationException($"A scope has at most {DrawOrder.MaximumGroups} Sort Groups.");
        var used = scope.Groups.Select(group => group.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var number = scope.Groups.Count;
        do name = "Group" + number++; while (used.Contains(name));
        return SetGroups(root, scopeId, [.. scope.Groups, new SortGroup(name, 0)]);
    }

    /// <summary>Renames a Sort Group; renderers that name it follow.</summary>
    public static GraphSnapshot RenameGroup(GraphSnapshot root, Guid? scopeId, int index, string name)
    {
        var scope = Scope(root, scopeId);
        var old = scope.Groups[index];
        if (old.Name == name) return root;
        var groups = scope.Groups.Select((group, i) => i == index ? group with { Name = name } : group).ToArray();
        DrawOrder.Validate(groups);
        var changes = scope.Entries.Where(entry => entry.StoredGroup == old.Name).ToDictionary(entry => entry.Renderer.Id,
            entry => With(entry.Renderer.Parameters, DrawOrder.GroupParameterId, "string", JsonSerializer.SerializeToElement(name)));
        return SetGroups(Apply(root, changes), scopeId, groups);
    }

    public static GraphSnapshot SetGlobalOrder(GraphSnapshot root, Guid? scopeId, int index, int globalOrder)
    {
        var scope = Scope(root, scopeId);
        if (scope.Groups[index].GlobalOrder == globalOrder) return root;
        return SetGroups(root, scopeId, scope.Groups.Select((group, i) => i == index ? group with { GlobalOrder = globalOrder } : group).ToArray());
    }

    /// <summary>Removes a Sort Group (a scope keeps at least one); its renderers move to the end of the first group.</summary>
    public static GraphSnapshot RemoveGroup(GraphSnapshot root, Guid? scopeId, int index)
    {
        var scope = Scope(root, scopeId);
        if (scope.Groups.Count <= 1) throw new InvalidOperationException("A scope keeps at least one Sort Group.");
        var groups = scope.Groups.Where((_, i) => i != index).ToArray();
        var moved = scope.Section(null, index);
        var firstGroup = index == 0 ? 1 : 0;
        var next = scope.Section(null, firstGroup).Select(entry => entry.SortOrder).DefaultIfEmpty(-1).Max() + 1;
        var changes = new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>();
        foreach (var entry in moved)
            changes[entry.Renderer.Id] = With(With(entry.Renderer.Parameters, DrawOrder.GroupParameterId, "string",
                JsonSerializer.SerializeToElement("")), DrawOrder.OrderParameterId, "int", JsonSerializer.SerializeToElement(next++));
        return SetGroups(Apply(root, changes), scopeId, groups);
    }

    /// <summary>Stores a scope's Sort Groups: the root's SortGroups, or a Spawnable Group's hidden sortGroups parameter.</summary>
    public static GraphSnapshot SetGroups(GraphSnapshot root, Guid? scopeId, IReadOnlyList<SortGroup> groups)
    {
        DrawOrder.Validate(groups);
        var stored = groups.Count == 1 && groups[0] == DrawOrder.DefaultGroups[0] ? null : DrawOrder.Normalize(groups);
        if (scopeId is null) return root with { SortGroups = stored };
        var spawnable = DrawOrder.Build(root).FirstOrDefault(scope => scope.GroupId == scopeId)
            ?? throw new InvalidOperationException("The Spawnable Group is not in the document.");
        var node = Find(root, spawnable.GroupId!.Value)!;
        return Apply(root, new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>
        {
            [node.Id] = With(node.Parameters, DrawOrder.ScopeGroupsParameterId, "string", JsonSerializer.SerializeToElement(DrawOrder.Serialize(stored)))
        });
    }

    /// <summary>
    /// Gives new renderers the next sortOrder of their section (max + 1), as if appended to the end of the Draw Stack.
    /// </summary>
    public static Appender AppenderFor(GraphSnapshot root, IReadOnlyList<Guid> graphPath, IReadOnlySet<Guid>? exclude = null) =>
        new(DrawOrder.ScopeOfPath(DrawOrder.Build(root), graphPath), exclude ?? new HashSet<Guid>());

    public sealed class Appender
    {
        private readonly DrawOrderScope _scope;
        private readonly IReadOnlySet<Guid> _exclude;
        private readonly Dictionary<(string? Slot, int Group), int> _next = [];

        internal Appender(DrawOrderScope scope, IReadOnlySet<Guid> exclude)
        {
            _scope = scope;
            _exclude = exclude;
        }

        public int Next(string? slot, string storedGroup)
        {
            var key = (slot, slot is null ? DrawOrder.GroupIndex(_scope.Groups, storedGroup) : 0);
            if (!_next.TryGetValue(key, out var next))
                next = _scope.Section(slot, slot is null ? key.Item2 : null).Where(entry => !_exclude.Contains(entry.Renderer.Id))
                    .Select(entry => entry.SortOrder).DefaultIfEmpty(-1).Max() + 1;
            _next[key] = next + 1;
            return next;
        }

        /// <summary>A new renderer's parameters with its sortOrder set.</summary>
        public IReadOnlyList<NodeParameterSnapshot> Assign(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
            With(parameters, DrawOrder.OrderParameterId, "int",
                JsonSerializer.SerializeToElement(Next(RenderTargets.Slot(parameters), DrawOrder.Group(parameters))));

        /// <summary>A new node's child graph with every renderer in it appended (child Spawnable Groups excluded).</summary>
        public GraphSnapshot AssignWithin(GraphSnapshot graph) => graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind == GraphNodeKind.SpawnableGroup ? node
                : DrawOrder.IsRenderer(node.Kind) ? node with { Parameters = Assign(node.Parameters) }
                : node.ChildGraph is { } child ? node with { ChildGraph = AssignWithin(child) } : node).ToArray()
        };
    }

    private static DrawOrderScope Scope(GraphSnapshot root, Guid? scopeId) =>
        DrawOrder.Build(root).FirstOrDefault(scope => scope.GroupId == scopeId)
            ?? throw new InvalidOperationException("The scope is not in the document.");

    private static void Renumber(IReadOnlyList<DrawOrderEntry> entries, Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>> changes)
    {
        for (var order = 0; order < entries.Count; order++)
        {
            var entry = entries[order];
            if (entry.SortOrder == order) continue;
            changes[entry.Renderer.Id] = With(changes.GetValueOrDefault(entry.Renderer.Id) ?? entry.Renderer.Parameters,
                DrawOrder.OrderParameterId, "int", JsonSerializer.SerializeToElement(order));
        }
    }

    internal static IReadOnlyList<NodeParameterSnapshot> With(IReadOnlyList<NodeParameterSnapshot>? parameters, string id, string type, JsonElement value)
    {
        var list = (parameters ?? []).ToList();
        var index = list.FindIndex(parameter => parameter.Id == id);
        var item = new NodeParameterSnapshot(id, type, value);
        if (index < 0) list.Add(item);
        else list[index] = item;
        return list;
    }

    /// <summary>Replaces the parameters of the given nodes anywhere in the document.</summary>
    public static GraphSnapshot Apply(GraphSnapshot graph, IReadOnlyDictionary<Guid, IReadOnlyList<NodeParameterSnapshot>> changes)
    {
        if (changes.Count == 0) return graph;
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            var next = node;
            if (changes.TryGetValue(node.Id, out var parameters)) next = next with { Parameters = parameters };
            if (next.ChildGraph is { } child && Apply(child, changes) is var updated && !ReferenceEquals(updated, child))
                next = next with { ChildGraph = updated };
            changed |= !ReferenceEquals(next, node);
            return next;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }

    internal static GraphNodeSnapshot? Find(GraphSnapshot graph, Guid id)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Id == id) return node;
            if (node.ChildGraph is { } child && Find(child, id) is { } found) return found;
        }
        return null;
    }
}
