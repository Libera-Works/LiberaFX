using System.ComponentModel;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>The last row of the inputs of a card whose unused inputs are folded away: how many there are. A press shows them.</summary>
public sealed record GraphFoldedInputs(int Count)
{
    public string Text => LocalizationService.Shared.Get("Inline.Inputs.More", Count);
    public string Help => LocalizationService.Shared.Get("Inline.Inputs.ShowAll");
}

// #519: a card with many inputs can show only the ones in use. This is a matter of the card alone: no value, wire or package follows from it.
public sealed partial class GraphNodeViewModel
{
    internal const string InputsFoldedId = "editor.inputs.folded";
    /// <summary>With fewer unused inputs than this, folding would not make the card easier to read.</summary>
    internal const int LeastFoldedInputs = 4;
    // An input that was in sight stays there until the next fold: a value that passes its default while it is dragged must not lose its field.
    private readonly HashSet<string> _inputsInSight = new(StringComparer.Ordinal);
    private bool? _foldedOnReadOnlyCanvas;
    private bool _offersFoldedInputs;

    public bool AreInputsFolded => _foldedOnReadOnlyCanvas ??
        Parameters?.FirstOrDefault(value => value.Id == InputsFoldedId && value.Type == "bool")?.Value.ValueKind == System.Text.Json.JsonValueKind.True;

    /// <summary>Whether the card has the button: enough inputs without a use, or folded ones.</summary>
    public bool CanFoldInputs => AreInputsFolded ||
        Definition.InputPorts is { Count: >= LeastFoldedInputs } && VisibleInputPorts.Count(port => !IsInUse(port)) >= LeastFoldedInputs;

    /// <summary>The rows of the card: <see cref="GraphInputPortItem"/>, and at the end <see cref="GraphFoldedInputs"/> while some are folded.</summary>
    private readonly KeptRows<object> _cardInputs = new();
    private readonly KeptRows<GraphOutputPortDefinition> _cardOutputs = new();
    private readonly KeptRows<NodeParameterEditorViewModel> _cardValues = new(), _cardAdvancedValues = new();

    /// <summary>The same list as long as its rows are the same: a new one makes the card build all of them again, about a hundred controls for one changed number (#641).</summary>
    private sealed class KeptRows<T>
    {
        private IReadOnlyList<T> _rows = [];
        private (object, object)? _language; // a row can have the same pin and another name for it

        public IReadOnlyList<T> Keep(IReadOnlyList<T> rows)
        {
            (object, object) language = (LocalizationService.Shared.SelectedLanguage, LocalizationService.Shared.SelectedNodeLanguage);
            if (language != _language || !rows.SequenceEqual(_rows)) (_rows, _language) = (rows, language);
            return _rows;
        }
    }

    public IReadOnlyList<object> CardInputs
    {
        get
        {
            var items = VisibleInputPortItems;
            if (!AreInputsFolded || _offersFoldedInputs) return _cardInputs.Keep(items);
            var rows = new List<object>();
            string? header = null;
            var folded = 0;
            foreach (var item in items)
            {
                // The name of a group of inputs goes to the first one of them that is in sight.
                if (item.HasGroupHeader) header = item.GroupHeader;
                else if (!item.IsGrouped) header = null;
                if (!_inputsInSight.Contains(item.Port.Id) && !IsInUse(item.Port))
                {
                    folded++;
                    continue;
                }
                _inputsInSight.Add(item.Port.Id);
                rows.Add(item with { GroupHeader = header });
                header = null;
            }
            if (folded > 0) rows.Add(new GraphFoldedInputs(folded));
            return _cardInputs.Keep(rows);
        }
    }

    /// <summary>A wire, a formula (#621), also one with a mistake, or a value of its own.</summary>
    private bool IsInUse(GraphInputPortDefinition port) => IsWired(port.Id) || _workspace.HasDraft(this, port.Id) ||
        Definition.Parameters.FirstOrDefault(parameter => parameter.Id == port.Id) is { } parameter &&
            !NodeParameter.ValuesEqual(GetParameterValue(parameter), parameter.DefaultValue) ||
        BaseDefinition.Kind == GraphNodeKind.GraphGroup && ChildGraph is { } group && group.Nodes.FirstOrDefault(node =>
            GroupBoundarySchema.IsInput(node.Kind) && GroupBoundarySchema.InputPortId(node.Id) == port.Id) is { } input && HasOwnValue(group, input.Id);

    public void FoldInputs(bool folded)
    {
        if (AreInputsFolded == folded) return;
        _inputsInSight.Clear();
        if (_workspace.IsReadOnly) _foldedOnReadOnlyCanvas = folded; // nothing can be written there, but the card can still be read
        else
        {
            _foldedOnReadOnlyCanvas = null;
            _workspace.SetInputsFolded(this, folded);
        }
        OnPropertyChanged(nameof(CardInputs));
        OnPropertyChanged(nameof(AreInputsFolded));
        OnPropertyChanged(nameof(CanFoldInputs));
    }

    /// <summary>While a wire is drawn, the folded inputs are targets too.</summary>
    internal void OfferFoldedInputs(bool offer)
    {
        if (_offersFoldedInputs == offer) return;
        _offersFoldedInputs = offer;
        if (AreInputsFolded) OnPropertyChanged(nameof(CardInputs));
    }

    internal void RefreshFoldedInputs()
    {
        OnPropertyChanged(nameof(CanFoldInputs));
        if (AreInputsFolded && !_offersFoldedInputs) OnPropertyChanged(nameof(CardInputs));
    }

    protected override void OnPropertyChanged(PropertyChangedEventArgs e)
    {
        ForgetSize(e.PropertyName);
        base.OnPropertyChanged(e);
        if (e.PropertyName != nameof(VisibleInputPortItems)) return;
        base.OnPropertyChanged(new PropertyChangedEventArgs(nameof(CardInputs)));
        base.OnPropertyChanged(new PropertyChangedEventArgs(nameof(AreInputsFolded)));
        base.OnPropertyChanged(new PropertyChangedEventArgs(nameof(CanFoldInputs)));
    }
}
