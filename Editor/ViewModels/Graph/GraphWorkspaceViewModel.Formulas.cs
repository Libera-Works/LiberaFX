using System.Text.Json;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#621: a formula with a mistake. The last good one (<paramref name="Good"/>) stays in the graph and plays on until this one is repaired.</summary>
internal sealed record FormulaDraft(string? Good, string Text, string Message, int Column);

// #621: the formulas as the rows of the Inspector and the cards see them: by the value that they stand for, also on a constant, which has no input.
public sealed partial class GraphWorkspaceViewModel
{
    private readonly Dictionary<(Guid Node, string Parameter, int Part), FormulaDraft> _formulaDrafts = [];

    /// <summary>A name that a formula can say has changed, or the values that one reads.</summary>
    internal event Action? FormulaNamesChanged;

    internal void RaiseFormulaNames()
    {
        _formulaNodes = null;
        // No field is seen while the text of a Code node is open, and every calculation in it is a formula of its own.
        if (!IsCodeGraph) ForAllFormulas(() => FormulaNamesChanged?.Invoke());
    }

    /// <summary>What the formulas of this graph have in common, while all of them are asked and nothing changes.</summary>
    private sealed class FormulaTexts(GraphWorkspaceViewModel graph)
    {
        private readonly GraphSnapshot _level = graph.CreateCurrentSnapshot();
        private readonly HashSet<ExpressionOwner> _marks = [.. graph.Nodes.Select(node => node.ExpressionOwner).OfType<ExpressionOwner>()];
        private EffectPrinter.Expressions? _printed;
        private Lazy<HashSet<string>>? _taken;

        public bool Has(ExpressionOwner mark) => _marks.Contains(mark);

        public string? Of(Guid node, string? port)
        {
            _printed ??= new(_level, graph.CurrentOwnerKind(), graph.Lines?.Names);
            _taken ??= new(() => ExpressionNodes.TakenNames(_level, graph.CurrentOwnerKind(), graph.Lines?.Names));
            return _printed.Text(node, port) is { } text ? ExpressionNodes.Bare(text, _taken) : null;
        }
    }

    private FormulaTexts? _formulaTexts;
    private bool _asksAllFormulas;

    // Each formula alone works out the names of the whole graph, which with hundreds of them is most of the time of an edit.
    private void ForAllFormulas(Action ask)
    {
        var (before, asks) = (_formulaTexts, _asksAllFormulas);
        (_formulaTexts, _asksAllFormulas) = (null, true);
        try { ask(); }
        finally { (_formulaTexts, _asksAllFormulas) = (before, asks); }
    }

    // After an edit, an undo and a redo, in this graph and in another one: a name that a formula says can be one of further out.
    private void ObserveFormulas()
    {
        var weak = new WeakReference<GraphWorkspaceViewModel>(this);
        var history = _history;
        EventHandler? changed = null;
        changed = (_, _) =>
        {
            if (weak.TryGetTarget(out var graph)) graph.RaiseFormulaNames();
            else history.StateChanged -= changed;
        };
        history.StateChanged += changed;
    }

    /// <summary>Where the caret goes when the row of a formula is built anew while somebody types in it.</summary>
    internal FormulaCaret? FormulaCaret { get; set; }

    private bool _typesFormula;
    private Guid? _formulaStep;

    /// <summary>An edit of a formula that somebody types: until <see cref="EndFormulaTyping"/>, all that it plays is one undo step.</summary>
    internal void TypeFormula(Action edit)
    {
        _typesFormula = true;
        try { edit(); }
        finally { _typesFormula = false; }
    }

    internal void EndFormulaTyping() => _formulaStep = null;

    private void ExecuteStep(IUndoableCommand command)
    {
        _history.Execute(command, _typesFormula ? _formulaStep : null);
        if (_typesFormula) _formulaStep = _history.CurrentNodeId;
    }

    /// <summary>The names that a formula of this card can say.</summary>
    internal IReadOnlyList<(string Name, GraphNodeSnapshot Node, GraphNodeDefinition Definition, NodePins Pins)> FormulaNames(GraphNodeViewModel node) =>
        Nodes.Contains(node) ? ExpressionNodes.Readable(CreateCurrentSnapshot(), node.Id, CurrentOwnerKind(), Lines?.Names, CurrentOuterNames()) : [];

    internal string VariableTypeOf(string name) => Nodes.FirstOrDefault(node => VariableSchema.IsDeclaration(node.BaseDefinition.Kind) && VariableNameOf(node) == name) is { } card
        ? VariableSchema.TypeOf(card.Parameters) : "Float";

    private HashSet<Guid>? _formulaNodes;

    /// <summary>Whether a field of this card has a formula.</summary>
    internal bool HasFormula(GraphNodeViewModel node) => (_formulaNodes ??= [.. Nodes.Select(item => item.ConstantKind is not null ? item.Id : item.ExpressionOwner?.NodeId).OfType<Guid>()]).Contains(node.Id);

    private readonly HashSet<(Guid, string)> _wholeFormulas = [];

    /// <summary>The formula of a vector is shown as one text and not in the boxes of its numbers. Chosen in the row, and not part of the effect.</summary>
    internal bool IsShownWhole(GraphNodeViewModel node, NodeParameterDefinition value) => _wholeFormulas.Contains((node.Id, value.Id));
    internal void ShowWhole(GraphNodeViewModel node, NodeParameterDefinition value, bool whole)
    {
        if (whole) _wholeFormulas.Add((node.Id, value.Id));
        else _wholeFormulas.Remove((node.Id, value.Id));
    }

    /// <summary>What a field takes now, as text: its formula, or the wire that ends there.</summary>
    internal string? WiredText(GraphNodeViewModel node, NodeParameterDefinition value) =>
        node.ConstantKind is null && FormulaPort(node, value, out var port) ? GetExpressionText(node, port) : null;

    /// <summary>The output that has the value of the formula.</summary>
    internal (Guid Node, string? Output)? FormulaSource(GraphNodeViewModel node, NodeParameterDefinition value)
    {
        string? port;
        if (node.ConstantKind is null) { if (!FormulaPort(node, value, out port)) return null; }
        else if (node.IsNamedRerouteDeclaration) port = NamedValues.In;
        else return (node.Id, "value");
        return Connections.FirstOrDefault(wire => wire.Target == node && wire.TargetPortId == port) is { } found ? (found.Source.Id, found.SourcePortId) : null;
    }

    /// <summary>The mistake in a text that is not in the graph yet; null for a good one.</summary>
    internal LineSyntaxException? CheckFormula(GraphNodeViewModel node, NodeParameterDefinition value, string text)
    {
        try
        {
            var graph = CreateCurrentSnapshot();
            if (ConstantFormula.Of(SnapshotOf(node)) is not null) ConstantFormula.WithFormula(graph, node.Id, text, CurrentOwnerKind(), Lines?.Names, CurrentOuterNames());
            else if (FormulaPort(node, value, out var port) && FormulaText.Number(text, value.Type) is null) ExpressionNodes.ToNodes(graph, node.Id, port, text, CurrentOwnerKind(), Lines?.Names, CurrentOuterNames());
            return null;
        }
        catch (LineSyntaxException error) { return error; }
    }

    /// <summary>The input that a formula for this value is wired to; null when there is none.</summary>
    private static bool FormulaPort(GraphNodeViewModel node, NodeParameterDefinition value, out string? port)
    {
        port = node.Definition.InputPorts is null ? null : value.Id;
        return node.Definition.InputPorts is null ? node.Definition.Parameters.Count == 1 && node.Definition.GetInputPortType(null) is not null && !ConstantFormula.Is(node.Definition.Kind)
            : GraphValidator.HasExpressionInput(node.Definition, port) && node.Definition.GetInputPortCategory(port) == GraphPortCategory.Parameter;
    }

    internal bool TakesFormula(GraphNodeViewModel node, NodeParameterDefinition value) => value.Type != "color" && ParameterReads.Constant(value.Type) is not null && !node.IsExpressionNode &&
        (node.ConstantKind is not null || ConstantFormula.Is(node.BaseDefinition.Kind) || FormulaPort(node, value, out _));

    /// <summary>The formula of a value: its whole text, and what each box of a vector has. Null while it is a number or a wire of its own.</summary>
    internal (string Whole, FormulaPart[]? Parts)? FormulaOf(GraphNodeViewModel node, NodeParameterDefinition value)
    {
        if (!IsOpen(node)) return null;
        if (node.ConstantKind is not null)
        {
            if (ConstantFormula.Parts(SnapshotOf(node), lane => Connections.Any(wire => wire.Target == node && wire.TargetPortId == lane) ? FormulaTextOf(node, lane) : null) is { } boxes)
                return (FormulaText.Whole(boxes), boxes);
            return FormulaTextOf(node, NamedValues.In) is { } named ? (named, null) : null;
        }
        if (!FormulaPort(node, value, out var port)) return null;
        var mark = new ExpressionOwner(node.Id, port);
        if (!(_asksAllFormulas ? (_formulaTexts ??= new(this)).Has(mark) : Nodes.Any(item => item.ExpressionOwner == mark)) || FormulaTextOf(node, port) is not { } text) return null;
        return (text, FormulaText.Parts(text, FormulaText.Width(value.Type)));
    }

    // As somebody writes it: time, not time().
    private string? FormulaTextOf(GraphNodeViewModel node, string? port) => _asksAllFormulas ? (_formulaTexts ??= new(this)).Of(node.Id, port) :
        GetExpressionText(node, port) is { } text ? ExpressionNodes.Bare(text, CreateCurrentSnapshot(), CurrentOwnerKind(), Lines?.Names) : null;

    internal FormulaDraft? DraftOf(GraphNodeViewModel node, NodeParameterDefinition value, int part) => _formulaDrafts.GetValueOrDefault((node.Id, value.Id, part));

    /// <summary>A formula with a mistake stands in the field of this input.</summary>
    internal bool HasDraft(GraphNodeViewModel node, string parameter) => _formulaDrafts.Keys.Any(key => key.Node == node.Id && key.Parameter == parameter);

    internal void KeepDraft(GraphNodeViewModel node, NodeParameterDefinition value, int part, FormulaDraft? draft)
    {
        if (draft is null) _formulaDrafts.Remove((node.Id, value.Id, part));
        else _formulaDrafts[(node.Id, value.Id, part)] = draft;
    }

    private void RequireOpenForFormula(GraphNodeViewModel node, NodeParameterDefinition value)
    {
        if (!Nodes.Contains(node)) throw new InvalidOperationException("The node is not in this graph.");
        if (IsReadOnly || node.IsLocked || node.IsParameterLocked(value.Id)) throw new InvalidOperationException("The node or input is locked.");
    }

    /// <summary>Puts a formula into the field of a value, as one undo step. One that is only a number is that number. Throws <see cref="LineSyntaxException"/> for a mistake.</summary>
    internal void SetFormula(GraphNodeViewModel node, NodeParameterDefinition value, string text)
    {
        RequireOpenForFormula(node, value);
        if (ConstantFormula.Of(SnapshotOf(node)) is not null)
        {
            RequireNotExposed(node);
            ApplyLevel(ConstantFormula.WithFormula(CreateCurrentSnapshot(), node.Id, text, CurrentOwnerKind(), Lines?.Names, CurrentOuterNames()), "Messages.History.SetExpression", node.Id);
        }
        else if (FormulaPort(node, value, out var port))
        {
            if (FormulaText.Number(text, value.Type) is { } number) RemoveExpression(node, port, number);
            else SetExpression(node, port, text);
        }
        else throw new InvalidOperationException($"'{value.Name}' takes no formula.");
        RaiseFormulaNames();
    }

    /// <summary>The same for some boxes of a vector.</summary>
    internal void SetFormulaParts(GraphNodeViewModel node, NodeParameterDefinition value, IReadOnlyList<FormulaPart> parts)
    {
        if (ConstantFormula.Of(SnapshotOf(node)) is null)
        {
            try { SetFormula(node, value, FormulaText.Whole(parts)); }
            catch (LineSyntaxException error)
            {
                // Said for the box: the text of the whole vector is nothing that somebody typed.
                var start = $"vector{parts.Count}(".Length;
                foreach (var part in parts)
                {
                    if (error.Column <= start + part.Written.Length + 1) throw LineParser.Error(Math.Max(1, error.Column - start), error.Message);
                    start += part.Written.Length + 2;
                }
                throw;
            }
            return;
        }
        RequireOpenForFormula(node, value);
        RequireNotExposed(node);
        ApplyLevel(ConstantFormula.WithParts(CreateCurrentSnapshot(), node.Id, parts, CurrentOwnerKind(), Lines?.Names, CurrentOuterNames()), "Messages.History.SetExpression", node.Id);
        RaiseFormulaNames();
    }

    /// <summary>For a tool: "=text" is a formula and a number ends one. False when the value is neither.</summary>
    internal bool SetFormulaOrNumber(GraphNodeViewModel node, string parameterId, JsonElement value)
    {
        if (node.RowParameters.FirstOrDefault(item => item.Id == parameterId) is not { } parameter || !TakesFormula(node, parameter)) return false;
        if (value.ValueKind == JsonValueKind.String && value.GetString()!.TrimStart() is ['=', .. var text])
        {
            SetFormula(node, parameter, text);
            return true;
        }
        if (FormulaOf(node, parameter) is null) return false;
        RemoveFormula(node, parameter, value);
        return true;
    }

    /// <summary>The field is a number again.</summary>
    internal void RemoveFormula(GraphNodeViewModel node, NodeParameterDefinition value, JsonElement number)
    {
        RequireOpenForFormula(node, value);
        if (!NodeParameter.IsValidValue(value.Type, number)) throw new ArgumentException("The value is invalid for this parameter.", nameof(number));
        if (node.ConstantKind is not null)
            ApplyLevel(ConstantFormula.WithNumber(CreateCurrentSnapshot(), node.Id, number), "Messages.History.RemoveExpression", node.Id);
        else if (FormulaPort(node, value, out var port)) RemoveExpression(node, port, number);
        RaiseFormulaNames();
    }

    /// <summary>The hidden nodes of a formula become cards like all others, in front of the card that had it. The effect stays the same.</summary>
    internal void ExpandFormula(GraphNodeViewModel node, NodeParameterDefinition value)
    {
        RequireOpenForFormula(node, value);
        var graph = CreateCurrentSnapshot();
        FormulaPort(node, value, out var port);
        bool Own(GraphNodeSnapshot item) => item.ExpressionOwner is { } owner && owner.NodeId == node.Id && (node.ConstantKind is not null || owner.PortId == port);
        var shown = graph.Nodes.Where(Own).Select(item => item.Id).ToHashSet();
        if (shown.Count == 0) return;
        var places = Services.Project.SnapshotLayout.ArrangeAll(new([.. graph.Nodes.Where(item => shown.Contains(item.Id)).Select(item => item with { ExpressionOwner = null })],
            [.. graph.Connections.Where(wire => shown.Contains(wire.SourceNodeId) && shown.Contains(wire.TargetNodeId))]));
        var sizes = Services.Project.SnapshotLayout.Sizes(places.Nodes, places.Connections);
        var right = places.Nodes.Max(item => item.X + sizes[item.Id].Width);
        var top = places.Nodes.Min(item => item.Y);
        var byId = places.Nodes.ToDictionary(item => item.Id, item => item with { X = item.X - right + node.X - 60, Y = item.Y - top + node.Y, ReadsParameter = null });
        ApplyLevel(graph with { Nodes = [.. graph.Nodes.Select(item => byId.TryGetValue(item.Id, out var card) ? card : item.Id == node.Id ? item with { ConstantKind = null } : item)] },
            "Messages.History.ExpandExpression", node.Id);
        RaiseFormulaNames();
    }

    // A Group that offers the number of the card to others would lose it.
    private void RequireNotExposed(GraphNodeViewModel node)
    {
        if ((CreateCurrentSnapshot().ExposedItems ?? []).Any(item => item.Targets.Any(target => target.NodeId == node.Id)))
            throw new InvalidOperationException("Others set this value from outside of the group, so it takes no formula.");
    }

    private void ApplyLevel(GraphSnapshot level, string history, Guid selected)
    {
        var before = CreateSnapshot();
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, ReplaceGraph(_document.CreateSnapshot(), _graphPath, 0, level), LocalizationService.Shared.Get(history)) { Canvas = [.. _graphPath] });
        if (Nodes.FirstOrDefault(node => node.Id == selected) is { } card) KeepSelected(card);
    }

    /// <summary>The hidden constants that read a value of this card (<c>noise1.frequency</c>) have its number at once, so an undo of the card is one of theirs too.</summary>
    internal void FollowReadValues(GraphNodeViewModel source)
    {
        if (_restoringGraph) return;
        var followed = false;
        foreach (var reader in Nodes.Where(node => node.ReadsParameter?.NodeId == source.Id).ToArray())
        {
            if (source.Definition.Parameters.FirstOrDefault(item => item.Id == reader.ReadsParameter!.ParameterId) is not { } value) continue;
            reader.SetParametersValue([new(ParameterReads.Value, value.Type, source.GetParameterValue(value))]);
            followed = true;
        }
        if (followed) RaiseFormulaNames();
    }
}
