using System.Text.Json;
using LiberaFx.Models.Commands;

namespace LiberaFx.ViewModels.Graph;

/// <summary>What a curve from 0 to 1 gives for an input outside: nothing is there, the value of the end, or the curve again.</summary>
public enum CurveOutside { Nothing, Hold, Repeat }

public sealed partial class NodeParameterEditorViewModel
{
    private bool IsInputCurve => _exposed is null && Id == "curve" && _node.BaseDefinition.Kind.Value == "ImageCurve";

    internal CurveOutside CurveOutside => !IsInputCurve ? CurveOutside.Nothing :
        _node.Parameters?.FirstOrDefault(item => item.Id == "outside")?.Value is { ValueKind: JsonValueKind.String } value && value.GetString() == "repeat" ? CurveOutside.Repeat : CurveOutside.Hold;

    internal (double Low, double High)? CurveInputRange => IsInputCurve ? _graph.CurveInputRange(_node) : null;
    internal bool CanFitCurveInput => IsInputCurve && _graph.CanFitCurveInput(_node);
    internal void FitCurveInput() { if (IsInputCurve) _graph.RunAuthoringAction(() => _graph.FitCurveInput(_node)); }

    /// <summary>Tells of every edit: another card can change what the wire gives.</summary>
    internal UndoRedoManager History => _graph.History;
}
