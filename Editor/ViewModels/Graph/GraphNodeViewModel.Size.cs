using Avalonia;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.Project;

namespace LiberaFx.ViewModels.Graph;

// #364: how large the card is and where its pins are. The card tells it when it is drawn; before that, and in a large graph that is seen
// from far away, there is none, and it is reckoned.
public sealed partial class GraphNodeViewModel
{
    private const string PortGeometry = "PortGeometry";
    private double? _height;
    private CardSize.Card? _reckoned;
    private Dictionary<string, Point> _inputAnchors = [];
    private Dictionary<string, Point> _outputAnchors = [];

    internal double RenderedHeight { get => _height ?? 80; set => _height = value; }
    // A layout leaves a little more room than a card needs, 5 for most kinds. For the others the first real card tells it.
    private static readonly Dictionary<(string Kind, bool, bool, bool), double> Slack = [];
    private (string, bool, bool, bool) Look => (Definition.Kind.Value, ShowPortType, HasPicture, PictureCosts is not null);
    private double? _reckonedHeight;

    /// <summary>The card was drawn, and is that high.</summary>
    internal void Measured(double height)
    {
        _height = height;
        if (_reckonedHeight is { } reckoned && !IsInlineExpanded && !IsReroute && !IsDetailsExpanded) Slack[Look] = reckoned - height;
        _reckonedHeight = null; // the card may change from here on
    }

    /// <summary>Whether the height is that of a card or a reckoned one, and not just the first value.</summary>
    internal bool HasHeight => _height is not null;

    /// <summary>The card in the graph.</summary>
    internal Rect CardArea => IsComment ? new(DisplayX, DisplayY, CommentWidth, CommentHeight) : new(DisplayX, DisplayY, _width ??= RenderedWidth, RenderedHeight);

    /// <summary>The pins that the card shows, from its corner.</summary>
    internal IReadOnlyList<(Point Place, Avalonia.Media.IBrush Brush, string Name, bool IsInput)> Pins => _pins ??=
        [.. VisibleInputPorts.Select(port => (InputAnchor(port.Id), PinBrush(port.Category, port.PortType), port.Name, true)), .. VisibleOutputPorts.Select(port => (OutputAnchor(port.Id), PinBrush(port.Category, port.PortType), port.Name, false))];

    // Both are slow to reckon, and a large graph asks for those of each card whenever the view moves.
    private double? _width;
    private (Point, Avalonia.Media.IBrush, string, bool)[]? _pins;

    private void ForgetSize(string? changed)
    {
        if (changed is nameof(RenderedWidth) or null or "") _width = null;
        if (changed is PortGeometry or null or "" || MovesPins(changed)) _pins = null;
    }

    /// <summary>For a card that is not there: what the layout without a view reckons with.</summary>
    internal void Reckon(IReadOnlySet<string> wiredInputs, IReadOnlySet<string> wiredOutputs)
    {
        double? pictures = !HasReferences ? null : !ReferencesOpen ? 0 :
            References.Max(item => PictureRow.Height(item.Resource.Kind) + (item.ShowsName ? PictureRow.NameHeight : 0)) + PictureRow.Gap + PictureRow.Bottom;
        var card = CardSize.Of(GraphWorkspaceViewModel.PlannedSnapshot(this), wiredInputs, wiredOutputs, pictures);
        _reckoned = card;
        _reckonedHeight = card.Height;
        _height = IsReroute ? 24 : card.Height - Slack.GetValueOrDefault(Look, 5) + (IsInlineExpanded ? InlineHeight + 28 : 0);
        _inputAnchors = [];
        _outputAnchors = [];
        _width = null;
        OnPropertyChanged(PortGeometry);
    }

    /// <summary>Whether a change of this property can move the pins of the card, or give it another size.</summary>
    internal static bool MovesPins(string? property) => property is nameof(InputPorts) or nameof(OutputPorts) or nameof(VisibleInputPorts) or nameof(CardInputs) or
        nameof(VisibleOutputPorts) or nameof(HasVisibleUnnamedInput) or nameof(HasPorts) or nameof(HasCustomInputs) or nameof(HasCustomOutputs) or
        nameof(IsDetailsExpanded) or nameof(IsInlineExpanded) or nameof(IsLifecycleNode) or nameof(RenderedWidth);

    // The place of a pin as its card has drawn it; reckoned only until then, because every wire asks at each drawing.
    internal Point InputAnchor(string? id) => _inputAnchors.TryGetValue(id ?? "", out var drawn) ? drawn
        : new(PortHorizontalOffset, _reckoned is { } card && !IsReroute ? card.Input(id) : PortCenterOffset + InputPortOffset(id));
    internal Point OutputAnchor(string? id) => _outputAnchors.TryGetValue(id ?? "", out var drawn) ? drawn
        : new(RenderedWidth - PortHorizontalOffset, _reckoned is { } card && !IsReroute ? card.Output(id) : PortCenterOffset + OutputPortOffset(id));

    internal void SetPortAnchors(Dictionary<string, Point> inputs, Dictionary<string, Point> outputs)
    {
        if (inputs.Count == _inputAnchors.Count && outputs.Count == _outputAnchors.Count &&
            inputs.All(pair => _inputAnchors.TryGetValue(pair.Key, out var point) && point == pair.Value) &&
            outputs.All(pair => _outputAnchors.TryGetValue(pair.Key, out var point) && point == pair.Value)) return;
        _inputAnchors = inputs;
        _outputAnchors = outputs;
        OnPropertyChanged(PortGeometry);
    }
}
