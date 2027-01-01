using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #218: the shared name of an External Points card (#201): one of the project's list, picked by name and kept by its id.
public sealed partial class NodeParameterEditorViewModel
{
    private bool IsSharedNameChoice => _exposed is null && SharedPointCard.Is(_node.Definition.Kind) && Id == SharedPointCard.IdParameter;

    private string SharedNameLastSeen => _node.Parameters?.FirstOrDefault(item => item.Id == SharedPointCard.NameParameter)?.Value is
        { ValueKind: JsonValueKind.String } name ? name.GetString()?.Trim() ?? "" : "";

    /// <summary>The entry the card reads (found as the compiler finds it), else what the card holds: its id, or only a name.</summary>
    private string SharedNameChoice
    {
        get
        {
            var id = Value.GetString() ?? "";
            var entry = SharedPointNames.Resolve(Guid.TryParse(id, out var key) ? key : Guid.Empty, SharedNameLastSeen);
            return entry?.Id.ToString("D") ?? (id.Length > 0 ? id : SharedNameLastSeen);
        }
    }

    private IReadOnlyList<NodeParameterChoice> SharedNameChoices()
    {
        var text = LocalizationService.Shared;
        var choices = new List<NodeParameterChoice> { new("", text.Get("PointSet.None")) };
        choices.AddRange(SharedPointNames.Current.OrderBy(entry => entry.Name, StringComparer.CurrentCultureIgnoreCase)
            .Select(entry => new NodeParameterChoice(entry.Id.ToString("D"), entry.IsGroup ? entry.Name + " " + text.Get("PointSet.SharedNames.Group") : entry.Name)));
        var current = SharedNameChoice;
        if (choices.All(choice => choice.Value != current)) // kept, so it can be seen and changed
            choices.Add(new(current, Guid.TryParse(current, out var id) && SharedPointNames.Bundled.FirstOrDefault(item => item.Id == id) is { } bundled ? bundled.Name
                : text.Get("PointSet.SharedNames.Unregistered", SharedNameLastSeen is { Length: > 0 } name ? name : current)));
        return choices;
    }

    private void ChooseSharedName(string value)
    {
        if (value == SharedNameChoice) return;
        // A card that holds only a name has no id to clear.
        if (value.Length == 0 && (Value.GetString() ?? "").Length == 0)
        {
            if (!CanEditValue || _hasInspectorTargetGuard && !IsCurrentInspectorTarget()) return;
            _graph.SetParameter(_node, SharedPointCard.NameParameter, JsonSerializer.SerializeToElement(""));
            Refresh();
        }
        else SetValue(JsonSerializer.SerializeToElement(value));
    }
}
