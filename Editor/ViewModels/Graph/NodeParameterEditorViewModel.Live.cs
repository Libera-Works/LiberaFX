using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class NodeParameterEditorViewModel
{
    /// <summary>Shows the value of a drag (#436) in a connected preview, before it is set; null when the drag is over.</summary>
    internal void ShowLive(string property, string? text)
    {
        // A value of a group's instance, and one whose edit changes more than itself, follow when they are set.
        if (_disposed || _exposed is not null || IsFormula || _graph.IsPointFileSetting(_node, Id) || SharedPointCard.Is(_node.BaseDefinition.Kind) ||
            GlobalGameIoCard.KindOf(_node.BaseDefinition.Kind) is not null || VariableSchema.Is(_node.Definition.Kind)) return;
        if (text is null)
        {
            _graph.ShowLiveParameter(_node, null);
            return;
        }
        if (!CanEditValue || !double.TryParse(text, NumberStyles.Float, CultureInfo.CurrentCulture, out var number) || !double.IsFinite(number)) return;
        JsonElement value;
        if (Type == "int") value = JsonSerializer.SerializeToElement((int)Math.Clamp(Math.Round(number), int.MinValue, int.MaxValue));
        else if (Type == "float") value = JsonSerializer.SerializeToElement(number);
        else
        {
            var index = "XYZW".IndexOf(property, StringComparison.Ordinal);
            var values = Value.EnumerateArray().Select(item => item.GetDouble()).ToArray();
            if (index < 0 || index >= values.Length) return;
            values[index] = number;
            value = JsonSerializer.SerializeToElement(values);
        }
        _graph.ShowLiveParameter(_node, new NodeParameterSnapshot(Id, Type, value));
    }
}
