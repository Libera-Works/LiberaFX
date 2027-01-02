using Avalonia.Controls;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>#399: the entries Add spray and Add foam in the context menu of a Fluid 3D with water.</summary>
internal static class SprayMenu
{
    /// <summary>None for a card that is no water. Grey, with the reason, for a water that can have none.</summary>
    public static IEnumerable<MenuItem> Items(GraphWorkspaceViewModel graph, Guid node)
    {
        if (graph.WaterOf(node) is null) yield break;
        var problem = graph.SprayProblem(node);
        foreach (var foam in new[] { false, true })
        {
            var name = foam ? "AddFoam" : "AddSpray";
            var item = new MenuItem { Name = name, Header = LocalizationService.Shared.Get("Fluid3D." + name), IsEnabled = problem is null && !graph.IsReadOnly };
            ToolTip.SetTip(item, problem ?? LocalizationService.Shared.Get($"Fluid3D.{name}.Tip"));
            ToolTip.SetShowOnDisabled(item, true);
            item.Click += (_, _) => graph.AddSpray(node, foam);
            yield return item;
        }
    }
}
