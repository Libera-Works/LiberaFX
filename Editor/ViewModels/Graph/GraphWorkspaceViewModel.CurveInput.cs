using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #531: a Curve reads 0 to 1 only. What its wire gives is told, and brought there if somebody wants it.
public sealed partial class GraphWorkspaceViewModel
{
    private GraphConnectionViewModel? CurveWire(GraphNodeViewModel node) => node.BaseDefinition.Kind.Value != "ImageCurve" ? null
        : Connections.FirstOrDefault(wire => wire.Target == node && wire.TargetPortId == "a");

    /// <summary>Between which numbers the wire into a Curve gives its value; null without a wire, or when nobody knows.</summary>
    internal (double Low, double High)? CurveInputRange(GraphNodeViewModel node) =>
        CurveWire(node) is { } wire ? PictureValueRange.Of(CreateCurrentSnapshot(), wire.Source.Id, wire.SourcePortId) : null;

    /// <summary>Whether <see cref="FitCurveInput"/> has something to do: the wire leaves 0 to 1, and it is one that somebody drew.</summary>
    internal bool CanFitCurveInput(GraphNodeViewModel node) => !IsReadOnly && !node.IsLocked && CurveWire(node) is { Source.IsExpressionNode: false } &&
        CurveInputRange(node) is { } range && range.Low < range.High && (range.Low < 0 || range.High > 1);

    /// <summary>Puts a Remap in the wire, from the range that it gives to 0 to 1, in one undo step.</summary>
    internal GraphNodeViewModel? FitCurveInput(GraphNodeViewModel node)
    {
        if (!CanFitCurveInput(node) || CurveWire(node) is not { } wire || CurveInputRange(node) is not { } range) return null;
        var definition = GraphNodeDefinition.Find(new("ImageRemap"))!;
        NodeParameterSnapshot Value(string id, double number) => new(id, definition.Parameters.Single(item => item.Id == id).Type, JsonSerializer.SerializeToElement(number));
        var remap = new GraphNodeViewModel(this, definition, definition.Name, (wire.Source.X + node.X) / 2, (wire.Source.Y + node.Y) / 2, id: Guid.NewGuid(),
            parameters: [Value("inLower", range.Low), Value("inUpper", range.High), Value("outLower", 0), Value("outUpper", 1)]);
        ExecuteEdit(new InsertOnWireCommand(this, wire, remap, new(wire.Source, remap, "a", wire.SourcePortId), new(remap, node, wire.TargetPortId, "value"),
            LocalizationService.Shared.Get("PictureNodes.Curve.Fit")));
        return remap;
    }
}
