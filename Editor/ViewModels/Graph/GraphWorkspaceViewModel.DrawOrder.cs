using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// The Draw Stack (docs/design/sort-order.md §1, #130): the Draw Order card on the root overview enters it. Like the
// Local Field screen it covers the root canvas; every edit rewrites the renderers' hidden sortGroup / sortOrder
// parameters or a scope's Sort Groups as one undoable document edit.
public sealed partial class GraphWorkspaceViewModel
{
    private bool _drawOrderOverview;

    public bool IsDrawOrderOverview => ReferenceEquals(_document, this) && _drawOrderOverview && _graphPath.Count == 0 &&
        _navigationSpecializedNode is null && !IsInlineWorkspace;

    public void ShowDrawOrderOverview()
    {
        if (!ReferenceEquals(_document, this)) { _document.ShowDrawOrderOverview(); return; }
        if (_graphPath.Count > 0 || _navigationSpecializedNode is not null) NavigateToGraph(0);
        if (_navigationSpecializedNode is not null) return;
        _rootOverview = false;
        _localFieldOverview = false;
        _drawOrderOverview = true;
        _qualityLodPage = false; // #146/#185: the Quality and LOD card switches to its page afterwards
        SelectNode(null);
        RecordNavigation();
        RaiseLayerChanged();
    }

    /// <summary>The Draw Stack: every scope (the effect root first, then each Spawnable Group) with its renderer cards.</summary>
    public IReadOnlyList<DrawOrderScope> DrawOrderScopes() =>
        DrawOrder.Build(_document.CreateSnapshot(), LocalizationService.Shared.Get("DrawOrder.RootName"));

    /// <summary>
    /// The Draw Order card's summary: per scope its Sort Groups with their draw counts, then each slot,
    /// e.g. "Effect: Front (4) · Water (1) | Distortion (2) | Debris: Default (1)".
    /// </summary>
    /// <summary>#245: whether any scope draws something (the root's Effect Graph → Draw arrow is strong).</summary>
    public bool HasDrawEntries => DrawOrderScopes().Any(scope => scope.Entries.Count > 0);

    public string DrawOrderSummary()
    {
        var parts = new List<string>();
        foreach (var scope in DrawOrderScopes())
        {
            if (scope.GroupId is not null && scope.Entries.Count == 0) continue;
            var groups = string.Join(" · ", scope.Groups.Select((group, index) => $"{group.Name} ({scope.Section(null, index).Count})"));
            var slots = scope.Sections().Where(section => section.Slot is not null).Select(section => $"{section.Slot} ({section.Entries.Count})");
            parts.Add(string.Join(" | ", [$"{scope.Name}: {groups}", .. slots]));
        }
        return parts.Count == 0 ? LocalizationService.Shared.Get("DrawOrder.Summary.Empty") : string.Join(" | ", parts);
    }

    /// <summary>Moves a renderer card inside its scope and Target (and into another Sort Group under the Framebuffer).</summary>
    public bool MoveDrawOrderEntry(Guid rendererId, int? groupIndex, int index) =>
        ApplyDrawOrderEdit(root => DrawOrderEdits.Move(root, rendererId, groupIndex, index), "Messages.History.DrawOrderMove");

    /// <summary>Moves a renderer card inside its scope, optionally changing its Target (Framebuffer ↔ Render Texture slot).</summary>
    public bool MoveDrawOrderEntry(Guid rendererId, string? targetSlot, int? groupIndex, int index) =>
        ApplyDrawOrderEdit(root => DrawOrderEdits.MoveToTarget(root, rendererId, targetSlot, groupIndex, index), "Messages.History.DrawOrderMove");

    public bool AddSortGroup(Guid? scopeId) =>
        ApplyDrawOrderEdit(root => DrawOrderEdits.AddGroup(root, scopeId, out _), "Messages.History.SortGroupAdd");

    public bool RenameSortGroup(Guid? scopeId, int index, string name) =>
        ApplyDrawOrderEdit(root => DrawOrderEdits.RenameGroup(root, scopeId, index, name.Trim()), "Messages.History.SortGroupRename");

    public bool SetSortGroupGlobalOrder(Guid? scopeId, int index, int globalOrder) =>
        ApplyDrawOrderEdit(root => DrawOrderEdits.SetGlobalOrder(root, scopeId, index, globalOrder), "Messages.History.SortGroupGlobalOrder");

    public bool RemoveSortGroup(Guid? scopeId, int index) =>
        ApplyDrawOrderEdit(root => DrawOrderEdits.RemoveGroup(root, scopeId, index), "Messages.History.SortGroupRemove");

    /// <summary>Selects a Draw Stack entry's node: a GPU Particle's renderers open its Flow, other owners are selected in their graph.</summary>
    public void OpenDrawOrderEntry(DrawOrderEntry entry)
    {
        if (!ReferenceEquals(_document, this)) { _document.OpenDrawOrderEntry(entry); return; }
        var target = entry.Owner ?? entry.Renderer;
        OpenLocalFieldNode(entry.OwnerPath, target.Id);
    }

    private bool ApplyDrawOrderEdit(Func<GraphSnapshot, GraphSnapshot> edit, string descriptionKey, bool wholeDocument = false)
    {
        var root = _document;
        if (root.IsReadOnly) return false;
        var before = root.CreateSnapshot();
        GraphSnapshot after;
        try { after = edit(before); }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            root.ReportStatus(error.Message);
            return false;
        }
        if (ReferenceEquals(after, before) || GraphSnapshot.ContentEquals(before, after)) return false;
        root.ExecuteEdit(new ReplaceGraphSnapshotCommand(root, before, after, LocalizationService.Shared.Get(descriptionKey)) { Canvas = wholeDocument ? null : [] });
        return true;
    }

    /// <summary>
    /// A new node (#130 append rule): a renderer gets max + 1 of its section; a new particle or Direct Draw appends the
    /// renderers in its child graph the same way.
    /// </summary>
    private IReadOnlyList<NodeParameterSnapshot>? AppendNewRenderer(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        DrawOrder.IsRenderer(definition.Kind)
            ? DrawOrderEdits.AppenderFor(_document.CreateSnapshot(), _graphPath).Assign(parameters)
            : parameters;

    private void AppendNewRenderers(GraphNodeViewModel node)
    {
        if (node.Definition.Kind == GraphNodeKind.SpawnableGroup || node.ChildGraph is not { } child || !ContainsRenderer(child)) return;
        node.SetChildGraphValue(DrawOrderEdits.AppenderFor(_document.CreateSnapshot(), _graphPath).AssignWithin(child));
    }

    /// <summary>Renderers a GPU state edit adds to a GPU Particle's child graph go to the end of their section.</summary>
    private GraphSnapshot AppendSynchronizedRenderers(GraphNodeViewModel gpu, GraphSnapshot before, GraphSnapshot after)
    {
        var existing = before.Nodes.Select(node => node.Id).ToHashSet();
        if (after.Nodes.All(node => existing.Contains(node.Id) || !DrawOrder.IsRenderer(node.Kind))) return after;
        var appender = DrawOrderEdits.AppenderFor(_document.CreateSnapshot(), [.. _graphPath, gpu.Id]);
        return after with
        {
            Nodes = after.Nodes.Select(node => existing.Contains(node.Id) || !DrawOrder.IsRenderer(node.Kind) ? node
                : node with { Parameters = appender.Assign(node.Parameters) }).ToArray()
        };
    }

    /// <summary>
    /// After a renderer moved to another Target (+ Add Target sets its renderTarget), it goes to the end of that
    /// Target's section.
    /// </summary>
    public void AppendToDrawOrder(GraphNodeViewModel renderer)
    {
        if (!Nodes.Contains(renderer) || !DrawOrder.IsRenderer(renderer.Definition.Kind)) return;
        var order = DrawOrderEdits.AppenderFor(_document.CreateSnapshot(), _graphPath, new HashSet<Guid> { renderer.Id })
            .Next(RenderTargets.Slot(renderer.Parameters), DrawOrder.Group(renderer.Parameters));
        if (DrawOrder.Order(renderer.Parameters) == order &&
            renderer.Parameters?.Any(parameter => parameter.Id == DrawOrder.OrderParameterId) == true) return;
        SetParameter(renderer, DrawOrder.OrderParameterId, System.Text.Json.JsonSerializer.SerializeToElement(order));
    }

    private static bool ContainsRenderer(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind != GraphNodeKind.SpawnableGroup &&
        (DrawOrder.IsRenderer(node.Kind) || node.ChildGraph is { } child && ContainsRenderer(child)));
}
