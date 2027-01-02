using LiberaFx.Services.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #399 Add spray and Add foam: from the right click on a Fluid 3D with water (docs/design/fluid-spray.md).
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The water with that id, anywhere in the document; null when the node is something else.</summary>
    public GraphNodeSnapshot? WaterOf(Guid node)
    {
        static GraphNodeSnapshot? Find(GraphSnapshot graph, Guid id) => graph.Nodes.Select(item => item.Id == id ? item : item.ChildGraph is { } child ? Find(child, id) : null)
            .FirstOrDefault(found => found is not null);
        return Find(_document.CreateSnapshot(), node) is { } found && WaterSpray.IsWater(found) ? found : null;
    }

    /// <summary>Why this water can have no spray and no foam, for the user; null when it can.</summary>
    public string? SprayProblem(Guid water) => WaterSpray.Problem(_document.CreateSnapshot(), water) is { } key ? LocalizationService.Shared.Get(key) : null;

    /// <summary>Gives a water spray or foam: its Event Points and the GPU particle that is born there. One undo step. Shows the particle in the Effect Graph.</summary>
    public Guid AddSpray(Guid water, bool foam = false)
    {
        var drops = Guid.Empty;
        _document.EditDocument(foam ? HostTexts.Get("Fluid3D.AddFoam", "Add foam") : HostTexts.Get("Fluid3D.AddSpray", "Add spray"), before => WaterSpray.Add(before, water, out drops, foam));
        _document.ShowInEffectGraph(drops);
        return drops;
    }

    private void ShowInEffectGraph(Guid node)
    {
        NavigateToGraph(0);
        LeaveRootOverview();
        SelectNode(Nodes.FirstOrDefault(item => item.Id == node));
    }
}
