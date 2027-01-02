using System.Globalization;
using System.Text.Json;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #621: a value that is written as a formula. The field is a number until somebody asks for one: the fx button for the whole value, or "=" typed first in one box.
public sealed partial class NodeParameterEditorViewModel
{
    private const int WholePart = -1;
    private (string Whole, FormulaPart[]? Parts)? _formula;
    private int _formulaTextsVersion; // of the texts that _formula was looked up in
    private bool _starting;
    // What stands in the box that somebody types in, letter for letter; the graph has it in its own spelling.
    private (int Part, string Text)? _typed;
    private FormulaValue? _formulaValue;
    private int _formulaWatchers;

    /// <summary>The fx button: a formula of the whole value, and back to numbers with the value that it has now.</summary>
    public IRelayCommand FormulaCommand { get; private set; } = null!;
    public IRelayCommand ExpandFormulaCommand { get; private set; } = null!;
    public IRelayCommand ShowPartsCommand { get; private set; } = null!;

    public bool CanHaveFormula
    {
        get
        {
            if (_exposed is not null || _node.IsExpressionNode) return false;
            // Asked after every edit, and the pins of the card say it.
            if (!ReferenceEquals(_takesFormula.Of, _node.Definition)) _takesFormula = (_node.Definition, _graph.TakesFormula(_node, _definition));
            return _takesFormula.Yes;
        }
    }
    private (GraphNodeDefinition? Of, bool Yes) _takesFormula;

    /// <summary>The value, or one of its numbers, is a formula, or one is being written.</summary>
    public bool IsFormula => _formula is not null || _starting || Drafts().Any();
    /// <summary>One text for the whole value; false for boxes, of which some have a formula.</summary>
    public bool IsWholeFormula => _starting || Draft(WholePart) is not null || _formula is { Parts: null } || _formula is not null && _graph.IsShownWhole(_node, _definition);
    public bool IsNotWholeFormula => !IsWholeFormula;
    public bool CanEditFormula => IsEnabled && !IsEffectiveLocked && !_graph.IsReadOnly;
    public string FormulaHint => LocalizationService.Shared.Get(IsWholeFormula ? "Formula.Stop" : "Formula.Start", Name) + (IsFormula ? Environment.NewLine + LocalizationService.Shared.Get("Formula.Menu") : "");

    /// <summary>The text in the field of the whole formula. One with a mistake stays here, and the last good one in the effect.</summary>
    public string FormulaText => _typed is { Part: WholePart, Text: var typed } ? typed : Draft(WholePart)?.Text ?? (IsWholeFormula ? _formula?.Whole : null) ?? (_starting ? StartText() : "");

    /// <summary>What is wrong, and what plays until it is right; empty when all is well.</summary>
    public string FormulaMistake => string.Join(Environment.NewLine, Drafts().Select(draft => LocalizationService.Shared.Get(draft.Good is null ? "Formula.StaysOn" : "Formula.PlaysOn", draft.Message)));
    public bool HasFormulaMistake => Drafts().Any();
    internal bool HasMistakeIn(int part) => Draft(part) is not null;

    /// <summary>The value at the time of the timeline; null when only the running effect has it, or nobody looks.</summary>
    public IReadOnlyList<double>? FormulaResult => _formulaValue?.Now;
    public FormulaSamples? FormulaCurve(int points) => _formulaValue?.Around(points);
    /// <summary>"Now 5.88  6.00  0", for below the field.</summary>
    public string FormulaNow => !IsFormula || _formulaValue is not { IsReady: true } ? "" : FormulaResult is { } now ? LocalizationService.Shared.Get("Formula.Now", Result(now)) : LocalizationService.Shared.Get("Formula.NoNow");
    public string? FormulaNowTip => IsFormula && _formulaValue is { IsReady: true, Now: null } ? LocalizationService.Shared.Get("Formula.NoNowHelp") : null;
    private string Result(IReadOnlyList<double> now) => Type == "bool" ? LocalizationService.Shared.Get(now[0] != 0 ? "Panels.True" : "Panels.False")
        : string.Join("  ", now.Select(number => NumberText.Brief(number, CultureInfo.CurrentCulture)));

    private FormulaDraft? Draft(int part) => _exposed is null ? _graph.DraftOf(_node, _definition, part) : null;
    private IEnumerable<FormulaDraft> Drafts() => Enumerable.Range(WholePart, 5).Select(Draft).OfType<FormulaDraft>();

    // What a box shows while the value has a formula: its own with "=" before it, or its number.
    private string? FormulaPartShown(int index)
    {
        if (_typed is { } typed && typed.Part == index) return typed.Text;
        if (Draft(index) is { } draft) return "=" + draft.Text;
        return PartOf(index) is not { } part ? null : part.Text is { } text ? "=" + text : NumberText.Show(part.Number, CultureInfo.CurrentCulture);
    }

    private void AttachFormula()
    {
        FormulaCommand = new RelayCommand(() =>
        {
            if (_hasInspectorTargetGuard && !IsCurrentInspectorTarget()) return;
            if (IsWholeFormula) BackToNumbers();
            else StartFormula(null);
        }, () => CanHaveFormula && CanEditFormula);
        ExpandFormulaCommand = new RelayCommand(() => Edit(WholePart, "", () => _graph.ExpandFormula(_node, _definition)), () => _formula is not null && CanEditFormula);
        ShowPartsCommand = new RelayCommand(() =>
        {
            _graph.ShowWhole(_node, _definition, false);
            Refresh();
        }, () => IsWholeFormula && _formula is { Parts: not null });
        _formula = _graph.HasFormula(_node) ? _graph.FormulaOf(_node, _definition) : null;
        _graph.FormulaNamesChanged += OnFormulasChanged;
    }

    private void DetachFormula()
    {
        _graph.FormulaNamesChanged -= OnFormulasChanged;
        _formulaValue?.Dispose();
        _formulaValue = null;
    }

    private void OnFormulasChanged()
    {
        if (_disposed || _formula is null && (_node.IsExpressionNode || !_graph.HasFormula(_node))) return;
        var before = _formula;
        // The numbers in the boxes of a constant are values of its card, and no part of a text.
        if (_graph.IsOpen(_node) && (_formulaTextsVersion != _graph.FormulaTextsVersion || _node.ConstantKind is not null))
            (_formula, _formulaTextsVersion) = (_graph.FormulaOf(_node, _definition), _graph.FormulaTextsVersion);
        _formulaValue?.Follow();
        if (before?.Whole != _formula?.Whole) Refresh();
        else if (_raised != Shown()) RaiseFormula();
    }

    // What the field says beside the text. In a graph with hundreds of formulas an edit changes it for one of them.
    private (bool, bool, bool, bool, string) Shown() => (CanHaveFormula, CanEditFormula, IsFormula, IsWholeFormula, FormulaMistake);
    private (bool, bool, bool, bool, string) _raised;

    /// <summary>The whole value becomes a formula, made of the numbers and the formulas that its boxes have; or starts with what was typed behind "=".</summary>
    public void StartFormula(string? typed)
    {
        if (IsWholeFormula || !CanHaveFormula || !CanEditFormula || _hasInspectorTargetGuard && !IsCurrentInspectorTarget()) return;
        _graph.ShowWhole(_node, _definition, true);
        _starting = _formula is null;
        var text = typed ?? (_formula?.Whole ?? StartText());
        _graph.FormulaCaret = new(_node.Id, Id, WholePart, text.Length, text, _hasInspectorTargetGuard, Environment.TickCount64);
        if (typed is not null) _typed = (WholePart, typed);
        Refresh();
    }

    /// <summary>The box in which the caret stands after its row was built anew; null when it is in none.</summary>
    internal FormulaCaret? TakeCaret()
    {
        if (_disposed || _graph.FormulaCaret is not { } caret || caret.Node != _node.Id || caret.Parameter != Id || caret.InInspector != _hasInspectorTargetGuard) return null;
        _graph.FormulaCaret = null;
        if (Environment.TickCount64 - caret.At > 2000) return null; // nobody built the row; the caret is somewhere else by now
        _typed = (caret.Part, caret.Text);
        _starting = _formula is null && caret.Part == WholePart;
        Refresh();
        return caret;
    }

    /// <summary>
    /// The text of a box while somebody types. A good formula plays at once, and all of them until the box is left are one undo step; for one with a mistake the last good one stays.
    /// </summary>
    public void TypeFormula(int part, string text, int caret)
    {
        if (_disposed || !CanHaveFormula || !CanEditFormula || _hasInspectorTargetGuard && !IsCurrentInspectorTarget()) return;
        if (part != WholePart && !text.TrimStart().StartsWith('=')) return;
        _typed = (part, text);
        // Its card can be a new one after the edit, as that of a constant is.
        _graph.FormulaCaret = new(_node.Id, Id, part, caret, text, _hasInspectorTargetGuard, Environment.TickCount64);
        _graph.TypeFormula(() => Commit(part, Body(text)));
        if (_graph.IsOpen(_node)) _graph.FormulaCaret = null;
    }

    /// <summary>The box is left: its text is the one of the graph now, and a formula that is only a number is that number.</summary>
    public void EndTyping()
    {
        if (_disposed || !_graph.IsOpen(_node)) return; // the new card has it now
        _graph.EndFormulaTyping();
        if (_typed is null && !_starting) return;
        _typed = null;
        _starting = false;
        if (_formula is null && Draft(WholePart) is null) _graph.ShowWhole(_node, _definition, false);
        Refresh();
    }

    private void Commit(int part, string body)
    {
        if (body.Length == 0)
        {
            if (_typed is null) _graph.KeepDraft(_node, _definition, part, null);
            else Keep(part, body, new LineSyntaxException(1, "The expression is empty."));
            Refresh();
        }
        else if (body == (part == WholePart ? _formula?.Whole : PartOf(part)?.Text))
        {
            _graph.KeepDraft(_node, _definition, part, null);
            Refresh();
        }
        else if (part == WholePart) Edit(part, body, () => _graph.SetFormula(_node, _definition, body));
        else Edit(part, body, () => _graph.SetFormulaParts(_node, _definition, WithPart(part, new(body, 0))));
    }

    // "=" in the box of a number that stands alone, when the box is left at once.
    private bool TakeFormula(string? text)
    {
        if (!CanHaveFormula || text?.TrimStart().StartsWith('=') != true) return false;
        _graph.ShowWhole(_node, _definition, true);
        Commit(WholePart, Body(text));
        return true;
    }

    // And in one of the boxes of a vector: only that number.
    private bool TakePartFormula(int index, string? text)
    {
        if (!CanHaveFormula || text?.TrimStart().StartsWith('=') != true) return false;
        _typed = null;
        Commit(index, Body(text));
        return true;
    }

    private void SetPart(int index, FormulaPart part)
    {
        if (!CanEditFormula || _hasInspectorTargetGuard && !IsCurrentInspectorTarget()) return;
        _typed = null;
        Edit(index, "", () => _graph.SetFormulaParts(_node, _definition, WithPart(index, part)));
    }

    private FormulaPart? PartOf(int index) => !IsWholeFormula && _formula?.Parts is { } parts && index < parts.Length ? parts[index] : null;

    private FormulaPart[] WithPart(int index, FormulaPart part)
    {
        var parts = _formula?.Parts?.ToArray() ?? [.. Value.EnumerateArray().Select(item => new FormulaPart(null, item.GetDouble()))];
        if (index < parts.Length) parts[index] = part;
        return parts;
    }

    private void Edit(int part, string text, Action edit)
    {
        try
        {
            edit();
            _graph.KeepDraft(_node, _definition, part, null);
            Status = string.Empty;
        }
        catch (LineSyntaxException error) { Keep(part, text, error); }
        catch (Exception error) when (error is ArgumentException or InvalidOperationException or InvalidDataException) { Status = FormulaMessages.Of(error); }
        if (_disposed) return;
        if (_graph.IsOpen(_node)) _formula = _graph.FormulaOf(_node, _definition);
        // The field stays while somebody types in it, also when there is only a number in it.
        _starting = _typed is { Part: WholePart } && _formula is null;
        if (_formula is null && !_starting && Draft(WholePart) is null) _graph.ShowWhole(_node, _definition, false);
        Refresh();
    }

    private void Keep(int part, string text, LineSyntaxException error) =>
        _graph.KeepDraft(_node, _definition, part, new(part == WholePart ? _formula?.Whole : PartOf(part)?.Text, text, Say(error, text), error.Column));

    // The place of a mistake is said when the text is too long to see it at once.
    private string Say(LineSyntaxException error, string text)
    {
        var message = FormulaMessages.Of(error);
        if (FormulaMessages.Unknown(error) is { } word && Completion(WholePart).Near(word) is { } near) message += LocalizationService.Shared.Get("Formula.Suggest", near);
        return text.Length > 24 && error.Column > 1 ? LocalizationService.Shared.Get("Formula.At", message, error.Column) : message;
    }

    /// <summary>The words that can stand in the formula of the whole value, or of one of its numbers.</summary>
    internal Services.Language.FormulaCompletion Completion(int part) =>
        new(_graph, _node, part != WholePart ? "Float" : ParameterReads.Constant(Type)!.PortType);

    private static string Body(string? text)
    {
        var body = (text ?? "").Trim();
        return body.StartsWith('=') ? body[1..].TrimStart() : body;
    }

    private string StartText() => _graph.WiredText(_node, _definition) ?? Type switch
    {
        "vector2" or "vector3" or "vector4" => $"{Type}({string.Join(", ", Value.EnumerateArray().Select(item => NumberText.Show(item.GetDouble(), CultureInfo.InvariantCulture)))})",
        "color" => "(" + string.Join(", ", Value.EnumerateArray().Select(item => NumberText.Show(item.GetDouble(), CultureInfo.InvariantCulture))) + ")",
        "float" => NumberText.Show(Value.GetDouble(), CultureInfo.InvariantCulture),
        _ => Value.GetRawText()
    };

    // The numbers that a constant with a formula still has: those in its boxes; a formula of the whole value left none.
    private JsonElement ConstantNumbers() => _formula?.Parts is { } parts ? JsonSerializer.SerializeToElement(parts.Select(part => part.Number)) : _definition.DefaultValue;

    private void BackToNumbers()
    {
        var number = Baked() ?? Value;
        _typed = null;
        _starting = false;
        for (var part = WholePart; part < 4; part++) _graph.KeepDraft(_node, _definition, part, null);
        _graph.ShowWhole(_node, _definition, false);
        if (_formula is null) Refresh();
        else Edit(WholePart, "", () => _graph.RemoveFormula(_node, _definition, number));
    }

    /// <summary>What the formula gives now, with four digits, as the value of the field.</summary>
    private JsonElement? Baked()
    {
        if ((FormulaResult ?? FormulaValue.Read(_graph, _node, _definition)) is not { } now || now.Any(number => !double.IsFinite(number))) return null;
        static double Round(double number) => double.Parse(number.ToString("G4", CultureInfo.InvariantCulture), CultureInfo.InvariantCulture);
        return Type switch
        {
            "bool" => JsonSerializer.SerializeToElement(now[0] != 0),
            "int" => JsonSerializer.SerializeToElement((int)Math.Clamp(Math.Round(now[0]), int.MinValue, int.MaxValue)),
            "float" => JsonSerializer.SerializeToElement(Round(now[0])),
            _ => JsonSerializer.SerializeToElement(now.Select(Round))
        };
    }

    /// <summary>Somebody looks at the value: it follows the time until all have disposed what they got here.</summary>
    public IDisposable WatchFormula()
    {
        if (_formulaWatchers++ == 0 && !_disposed) _formulaValue = new(_graph, _node, _definition, RaiseFormulaValue);
        return new Watch(this);
    }

    private sealed class Watch(NodeParameterEditorViewModel owner) : IDisposable
    {
        private NodeParameterEditorViewModel? _owner = owner;
        public void Dispose()
        {
            if (_owner is not { } row) return;
            _owner = null;
            if (--row._formulaWatchers > 0) return;
            row._formulaValue?.Dispose();
            row._formulaValue = null;
        }
    }

    private void RaiseFormulaValue()
    {
        if (_disposed) return;
        OnPropertyChanged(nameof(FormulaResult));
        OnPropertyChanged(nameof(FormulaNow));
        OnPropertyChanged(nameof(FormulaNowTip));
    }

    private void RaiseFormula()
    {
        _raised = Shown();
        OnPropertyChanged(nameof(CanHaveFormula));
        OnPropertyChanged(nameof(CanEditFormula));
        OnPropertyChanged(nameof(IsFormula));
        OnPropertyChanged(nameof(IsWholeFormula));
        OnPropertyChanged(nameof(IsNotWholeFormula));
        OnPropertyChanged(nameof(FormulaHint));
        OnPropertyChanged(nameof(FormulaText));
        OnPropertyChanged(nameof(FormulaMistake));
        OnPropertyChanged(nameof(HasFormulaMistake));
        FormulaCommand?.NotifyCanExecuteChanged();
        ExpandFormulaCommand?.NotifyCanExecuteChanged();
        ShowPartsCommand?.NotifyCanExecuteChanged();
        RaiseFormulaValue();
    }
}

/// <summary>The box of a formula that somebody types in, and the place of the caret.</summary>
internal sealed record FormulaCaret(Guid Node, string Parameter, int Part, int Caret, string Text, bool InInspector, long At);
