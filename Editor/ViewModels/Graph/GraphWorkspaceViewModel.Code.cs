using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Language;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #612 (docs/design/code-node.md): a Code node is a Graph Group whose text is the truth. Everything that changes one, in the text or in the Inspector, comes through SetCode.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>What a new Code node says, so that it has a pin on each side to begin with.</summary>
    internal const string NewCode = "x : input Scalar = 0\n\noutput y = x";

    /// <summary>The open graph is the text of a Code node, which takes the place of the canvas.</summary>
    public bool IsCodeGraph => _graphPath.Count > 0 && _inlinePathExists && GraphAt(_rootSnapshot, _graphPath)?.Code is not null;
    public bool IsCanvasShown => !IsCpuParticleOverview && !IsCodeGraph;

    public bool CanCreateCode => _graphPath.Count < MaxGraphDepth && !IsCodeGraph && !IsPictureGraph && CanCreateNode(GraphNodeKind.GraphGroup, out _);

    /// <summary>A Code node cannot stand here yet (<see cref="GroupPlaces.IsCodeInPicture"/>).</summary>
    internal bool IsPictureGraph => CurrentPlace is NodePlace.ProceduralTexture or NodePlace.ProceduralMaterial;

    public GraphNodeViewModel CreateCodeNode(double? x = null, double? y = null) => CreateCodeNode(NewCode, x, y);

    internal GraphNodeViewModel CreateCodeNode(string text, double? x = null, double? y = null, string? name = null) =>
        CreateNodeCore(GraphNodeKind.GraphGroup, x, y, false, makeChild: card => CodeText.Read(text, card).Graph, name: string.IsNullOrWhiteSpace(name) ? LocalizationService.Shared.Get("Code.Name") : name.Trim());

    /// <summary>The graph of a Code node from the document down; null when the card is none.</summary>
    internal Guid[]? CodePath(GraphNodeViewModel node) => node.ChildGraph?.Code is null ? null
        : ReferenceEquals(node, ContainingSpawnable) ? [.. _graphPath] : Nodes.Contains(node) ? [.. _graphPath, node.Id] : null;

    internal GraphSnapshot? CodeAt(IReadOnlyList<Guid> path) => GraphAt(_document._rootSnapshot, path) is { Code: not null } graph ? graph : null;

    private (GraphSnapshot Graph, CodeRead Read)? _codeRead;

    /// <summary>The mistakes of the text, and where its nodes stand.</summary>
    internal CodeRead? ReadCode(IReadOnlyList<Guid> path)
    {
        if (CodeAt(path) is not { } graph) return null;
        if (_codeRead is not { } known || !ReferenceEquals(known.Graph, graph))
            _codeRead = known = (graph, CodeText.Read(graph.Code!, path[^1], graph, CodePlaceOf(path)));
        return known.Read;
    }

    /// <summary>The first mistake of a text, in the language of the editor and with its line.</summary>
    internal static string? CodeProblem(CodeRead read) => CodeProblem(read.Problems);

    internal static string? CodeProblem(IReadOnlyList<EffectProblem> problems) => problems.FirstOrDefault(problem => problem.Kind != EffectProblemKind.Note) is { } problem
        ? LocalizationService.Shared.Get("Code.Mistake", problem.Line, FormulaMessages.InCode(problem.Message)) : null;

    /// <summary>How many calculations the text has, and whether both sides can do them.</summary>
    internal static (int Calculations, bool Cpu, bool Gpu) CodeCost(GraphSnapshot code)
    {
        bool Runs(NodePlace place) => NodeAvailability.Problems(code, place, []).All(problem => problem.Plays);
        return (code.Nodes.Count(node => !GroupBoundarySchema.IsInput(node.Kind) && !GroupBoundarySchema.IsOutput(node.Kind) && !EffectReader.IsClosed(node.Kind) &&
            node.Kind != NamedValues.Declaration && node.ReadsParameter is null), Runs(NodePlace.CpuUpdate), Runs(NodePlace.GpuUpdate));
    }

    internal NodePlace CodePlaceOf(IReadOnlyList<Guid> path) => NodeAvailability.PlaceOf(_document._rootSnapshot, path);

    internal bool IsCodeLocked(IReadOnlyList<Guid> path)
    {
        if (IsReadOnly) return true;
        var graph = _document._rootSnapshot;
        foreach (var id in path)
        {
            if (graph.Nodes.FirstOrDefault(node => node.Id == id) is not { ChildGraph: { } child } owner) return true;
            try { EnsureAssetUnlocked(owner.GroupAsset); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidOperationException or ArgumentException) { return true; }
            graph = child;
        }
        return false;
    }

    // The wires that went with a pin while somebody types: a line that is cut and put in again has them back.
    private readonly List<GraphConnectionSnapshot> _codeWires = [];
    private Guid? _codeWiresOf;

    /// <summary>Nobody types in this text any more, so the next letter is another undo step.</summary>
    internal void EndCodeTyping(bool leaves)
    {
        EndFormulaTyping();
        if (leaves) _codeWires.Clear();
    }

    /// <summary>Puts a text into a Code node. One with a mistake is taken too, as it has to be saved: the lines that can be read are nodes, and no pin goes.</summary>
    /// <param name="typing">Somebody types, so it belongs to the step before until <see cref="EndCodeTyping"/>.</param>
    /// <param name="removed">A pin that somebody took away, so that it goes also when the text has a mistake without it.</param>
    internal void SetCode(IReadOnlyList<Guid> path, string text, bool typing = false, string? removed = null) => SetCode(path, text, typing, removed, null);

    /// <summary>The text that an assistant wrote, with another name for the card when it gives one. Answers the wires that went.</summary>
    internal IReadOnlyList<string> SetWholeCode(IReadOnlyList<Guid> path, string text, string? name)
    {
        EndCodeTyping(leaves: true);
        return SetCode(path, text, false, null, string.IsNullOrWhiteSpace(name) ? null : name.Trim());
    }

    private IReadOnlyList<string> SetCode(IReadOnlyList<Guid> path, string text, bool typing, string? removed, string? name)
    {
        text = string.Join('\n', CodeText.Lines(text));
        var before = _document.CreateSnapshot();
        if (GraphAt(before, path) is not { Code: { } old } graph) throw new InvalidOperationException("This is no Code node.");
        if (text == old)
        {
            if (name is not null) RenameCodeCard(path, name);
            return [];
        }
        if (IsCodeLocked(path)) throw new InvalidOperationException(LocalizationService.Shared.Get("Messages.GroupLocked"));
        var known = removed is null ? graph : graph with { Nodes = [.. graph.Nodes.Where(node => node.Name != removed)] };
        var read = CodeText.Read(text, path[^1], known, CodePlaceOf(path));
        var level = graph with { Nodes = read.Graph.Nodes, Connections = read.Graph.Connections, Code = text };
        var parent = path.Take(path.Count - 1).ToArray();
        var around = GraphAt(before, parent)!;
        var after = ReplaceGraph(before, path, 0, level);
        var wires = Wires(GraphAt(after, parent)!, around, graph, level, path[^1], typing);
        after = ReplaceGraph(after, parent, 0, GraphAt(after, parent)! with
        {
            Connections = wires,
            Nodes = name is null ? GraphAt(after, parent)!.Nodes : [.. GraphAt(after, parent)!.Nodes.Select(node => node.Id == path[^1] ? node with { Name = name } : node)]
        });
        var selected = Nodes.FirstOrDefault(node => node.Id == path[^1]);
        void Edit() => ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get("Code.History.Edit")) { Canvas = [.. _graphPath] });
        if (typing) TypeFormula(Edit);
        else Edit();
        _codeRead = (GraphAt(_document._rootSnapshot, path)!, read);
        if (selected is not null && Nodes.FirstOrDefault(node => node.Id == selected.Id) is { } card) KeepSelected(card);
        string Called(Guid id) => around.Nodes.FirstOrDefault(node => node.Id == id)?.Name ?? "";
        string Pin(string? port) => graph.Nodes.FirstOrDefault(node => port == GroupBoundarySchema.InputPortId(node.Id) || port == GroupBoundarySchema.OutputPortId(node.Id))?.Name ?? "";
        string[] lost = [.. around.Connections.Where(wire => (wire.SourceNodeId == path[^1] || wire.TargetNodeId == path[^1]) && !wires.Contains(wire))
            .Select(wire => wire.TargetNodeId == path[^1] ? $"{Called(wire.SourceNodeId)} -> {Pin(wire.TargetPortId)}" : $"{Pin(wire.SourcePortId)} -> {Called(wire.TargetNodeId)}")];
        if (lost.Length > 0) SetConnectionStatus("Code.WiresGone", lost.Length);
        CodeChanged?.Invoke();
        return lost;
    }

    /// <summary>The text of a Code node is another one.</summary>
    internal event Action? CodeChanged;

    // The wires around the card: without those whose pin has another type now, and with those that went while somebody types and have their pin again.
    private IReadOnlyList<GraphConnectionSnapshot> Wires(GraphSnapshot now, GraphSnapshot around, GraphSnapshot before, GraphSnapshot level, Guid card, bool typing)
    {
        static Dictionary<string, string> Pins(GraphSnapshot graph) => graph.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind))
            .ToDictionary(node => GroupBoundarySchema.IsInput(node.Kind) ? GroupBoundarySchema.InputPortId(node.Id) : GroupBoundarySchema.OutputPortId(node.Id), node => node.PortType, StringComparer.Ordinal);
        string? Pin(GraphConnectionSnapshot wire) => wire.TargetNodeId == card ? wire.TargetPortId : wire.SourceNodeId == card ? wire.SourcePortId : null;
        var (old, pins) = (Pins(before), Pins(level));
        bool Fits(GraphConnectionSnapshot wire)
        {
            try { GraphValidator.Validate(now with { Connections = [.. now.Connections.Where(other => Pin(other) is null), wire], Nodes = now.Nodes }); return true; }
            catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException or KeyNotFoundException) { return false; }
        }
        var kept = now.Connections.Where(wire => Pin(wire) is not { } pin || old.GetValueOrDefault(pin) == pins.GetValueOrDefault(pin) || Fits(wire)).ToList();
        if (_codeWiresOf != card) _codeWires.Clear();
        _codeWiresOf = card;
        if (!typing) _codeWires.Clear();
        else
        {
            foreach (var wire in _codeWires.ToArray())
            {
                if (Pin(wire) is not { } pin || !pins.ContainsKey(pin) || kept.Any(other => other.TargetNodeId == wire.TargetNodeId && other.TargetPortId == wire.TargetPortId) ||
                    now.Nodes.Count(node => node.Id == wire.SourceNodeId || node.Id == wire.TargetNodeId) != 2 || !Fits(wire)) continue;
                kept.Add(wire);
                _codeWires.Remove(wire);
            }
            _codeWires.AddRange(around.Connections.Where(wire => Pin(wire) is not null && !kept.Contains(wire)));
        }
        return kept;
    }

    /// <summary>Another name for the card, also from inside its text.</summary>
    internal void RenameCodeCard(IReadOnlyList<Guid> path, string name)
    {
        name = name.Trim();
        var before = _document.CreateSnapshot();
        var parent = path.Take(path.Count - 1).ToArray();
        if (name.Length == 0 || GraphAt(before, parent) is not { } around || around.Nodes.FirstOrDefault(node => node.Id == path[^1]) is not { } card || card.Name == name) return;
        var after = ReplaceGraph(before, parent, 0, around with { Nodes = [.. around.Nodes.Select(node => node.Id == card.Id ? node with { Name = name } : node)] });
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get("Code.History.Rename")));
    }

    /// <summary>An edit of the Inspector, as one undo step. False when the text stays as it is.</summary>
    internal bool EditCodePins(IReadOnlyList<Guid> path, Func<string, string?> edit, string? removed = null)
    {
        if (CodeAt(path) is not { Code: { } text } || edit(text) is not { } next || next == text) return false;
        EndCodeTyping(leaves: true);
        SetCode(path, next, removed: removed);
        return true;
    }
}
