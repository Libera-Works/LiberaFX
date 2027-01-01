using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.ViewModels.Graph;

// #347: the keys of a Color Ramp, on its own card or as a setting of a group such as the module Color over Life. The control shows Start and End
// as the first and the last key, and an edit of the control is one undo step.
public sealed partial class NodeParameterEditorViewModel
{
    /// <summary>A value beside the keys: what it is, and the setting of the group that holds it (null: a parameter of the node).</summary>
    private readonly record struct RampPart(JsonElement Value, Guid? Item, bool CanEdit);

    internal bool IsColorRamp => Type == ColorKeysParameter.Type && PictureOperation is null && RampNode is not null;

    private GraphNodeSnapshot? RampNode => _exposed is { } item
        ? _node.ChildGraph?.Nodes.FirstOrDefault(node => node.Id == item.Targets[0].NodeId && ColorRampLowering.IsNode(node.Kind))
        : ColorRampLowering.IsNode(_node.BaseDefinition.Kind) ? _graph.PictureNode(_node) : null;

    private RampPart Part(string id)
    {
        var ramp = RampNode!;
        var definition = GraphNodeDefinition.Find(ramp.Kind)!.Parameters.Single(parameter => parameter.Id == id);
        static JsonElement? Stored(GraphNodeSnapshot node, string parameter) => node.Parameters?.FirstOrDefault(value => value.Id == parameter)?.Value;
        if (_exposed is null)
            return new(Stored(ramp, id) ?? definition.DefaultValue, null, !_node.IsParameterLocked(id) &&
                !_graph.Connections.Any(connection => connection.Target == _node && connection.TargetPortId == id));
        // In a group the value is at the node, or at the input of the group that is wired to it.
        var child = _node.ChildGraph!;
        var (holder, parameterId) = (ramp, id);
        if (child.Connections.FirstOrDefault(edge => edge.TargetNodeId == ramp.Id && edge.TargetPortId == id) is { } wire)
        {
            if (child.Nodes.FirstOrDefault(node => node.Id == wire.SourceNodeId) is not { } source || !GroupBoundarySchema.IsInput(source.Kind)) return new(definition.DefaultValue, null, false);
            (holder, parameterId) = (source, "value");
        }
        var item = child.ExposedItems?.FirstOrDefault(other => other.Editor == "parameter" && other.Targets[0] == new GroupExposedTarget(holder.Id, parameterId));
        var wired = holder != ramp && _graph.Connections.Any(connection => connection.Target == _node && connection.TargetPortId == GroupBoundarySchema.InputPortId(holder.Id));
        return new(_node.GroupOverrides?.FirstOrDefault(value => value.ItemId == item?.Id)?.Components[0].Value ?? Stored(holder, parameterId) ?? definition.DefaultValue,
            item?.Id, item is not null && !wired);
    }

    /// <summary>All keys: Start at 0, the keys between, End at 1.</summary>
    internal ColorRampData ColorRamp
    {
        get
        {
            static RgbaColor Color(JsonElement value) => new(value[0].GetDouble(), value[1].GetDouble(), value[2].GetDouble(), value[3].GetDouble());
            static double Number(float value) => (double)(decimal)value;
            return new([new(0, Color(Part(ColorRampLowering.Start).Value)),
                .. ColorKeysParameter.Parse(Value).Select(key => new ColorRampKey(Number(key.Position), new(Number(key.Red), Number(key.Green), Number(key.Blue), Number(key.Alpha)))),
                new(1, Color(Part(ColorRampLowering.End).Value))],
                Part(ColorRampLowering.Between).Value.GetString() switch { ColorRampLowering.Smooth => ColorRampInterpolation.Smooth, ColorRampLowering.Step => ColorRampInterpolation.Step, _ => ColorRampInterpolation.Linear });
        }
    }

    /// <summary>The first and the last key are Start and End again, wherever they were put; a colour that comes by a wire stays.</summary>
    internal void EditColorRamp(ColorRampData edited)
    {
        if (_disposed || (_hasInspectorTargetGuard || _exposed is not null) && !IsCurrentInspectorTarget() || !CanEditValue || !IsColorRamp) return;
        static JsonElement Color(RgbaColor color) => JsonSerializer.SerializeToElement(new[] { color.R, color.G, color.B, color.A });
        static JsonElement Keys(IEnumerable<ColorRampKey> keys) => ColorKeysParameter.ToJson(keys.Select(key =>
            new PictureColorKey((float)key.Position, (float)key.Color.R, (float)key.Color.G, (float)key.Color.B, (float)key.Color.A)));
        var (before, changes) = (ColorRamp, new List<(string Id, Guid? Item, JsonElement Value)>());
        void Change(string id, JsonElement value) { if (Part(id) is { CanEdit: true } part) changes.Add((id, part.Item, value)); }
        if (!edited.Keys.Skip(1).SkipLast(1).SequenceEqual(before.Keys.Skip(1).SkipLast(1))) changes.Add((ColorRampLowering.Keys, _exposed?.Id, Keys(edited.Keys.Skip(1).SkipLast(1))));
        if (edited.Keys[0].Color != before.Keys[0].Color) Change(ColorRampLowering.Start, Color(edited.Keys[0].Color));
        if (edited.Keys[^1].Color != before.Keys[^1].Color) Change(ColorRampLowering.End, Color(edited.Keys[^1].Color));
        if (edited.Interpolation != before.Interpolation) Change(ColorRampLowering.Between, JsonSerializer.SerializeToElement(edited.Interpolation.ToString().ToLowerInvariant()));
        try
        {
            if (edited.Keys.Count - 2 > ColorRampLowering.MaximumKeys) throw new ArgumentException(LocalizationService.Shared.Get("Vectors.ColorRamp.TooMany", ColorRampLowering.MaximumKeys));
            if (changes.Count > 0 && _exposed is not null) _graph.SetGroupInstanceValues(_node, [.. changes.Select(change => new GroupInstanceValue(change.Item!.Value, [new(change.Value)]))]);
            else if (changes.Count > 0) _graph.SetColorRamp(_node, [.. changes.Select(change => (change.Id, change.Value))]);
            Status = string.Empty;
            Refresh();
        }
        catch (Exception error) when (error is ArgumentException or InvalidOperationException or InvalidDataException) { Reject(MessageLocalization.Error(error.Message)); }
    }
}
