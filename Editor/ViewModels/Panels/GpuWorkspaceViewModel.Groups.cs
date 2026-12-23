using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

// #360 (docs/design/graph-group-inputs.md, part A): the Graph Groups of the open kernel.
public sealed partial class GpuWorkspaceViewModel
{
    /// <summary>A kernel with a Graph Group is edited as a graph; its text shows the nodes that run.</summary>
    public bool IsTextReadOnly => Kernel is { } kernel && GpuGroupCards.HasAny(kernel);

    /// <summary>The groups of the library that can be used in this kernel, with their names and what a search finds them by.</summary>
    public IReadOnlyList<(Guid Id, string Name, string SearchTerms)> LibraryGroups
    {
        get
        {
            if (Kernel is not { } kernel || Graph.GroupAssets is not { } catalog || Graph.Nodes.FirstOrDefault(node => node.Id == ContainerId)?.Definition.Kind != GpuParticleEditorService.Kind) return [];
            var place = GpuKernelGroups.Place(kernel);
            var text = LocalizationService.Shared;
            return [.. catalog.CreatableAssets.Where(asset => GroupPlaces.IsUsable(asset.Graph, place) && asset.Graph.Nodes.Any(node => GroupBoundarySchema.IsOutput(node.Kind) && GpuKernelGroups.Type(node.PortType) is not null))
                .Select(asset => (asset.Id, text.GetNodeLabel(catalog.Metadata(asset.Id)?.NameKey, asset.Name), text.GetNodeSearchTerms(catalog.Metadata(asset.Id)?.NameKey ?? "", asset.Name)))];
        }
    }

    /// <summary>Adds a group of the library, or an empty one, and returns the id of its card.</summary>
    public string AddGroup(Guid? assetId, GpuPosition position)
    {
        if (Kernel is not { } kernel) throw new InvalidOperationException("Open a kernel.");
        var id = "n_" + Guid.NewGuid().ToString("N");
        Edit(new GpuEdit { Action = "group-add", KernelId = kernel.Id, NodeId = id, GroupAsset = assetId, Position = position });
        return id;
    }

    /// <summary>The edits for copied groups: each gets a group of its own. Their wires come back, to be connected after every node is there.</summary>
    private static List<GpuEdit> PasteGroups(string kernel, (GpuNode Card, GraphNodeSnapshot Group, GpuPosition Position)[] cards, GpuNode[] outputs, Dictionary<string, string> ids, List<GpuEdit> edits)
    {
        var wires = new List<GpuEdit>();
        foreach (var (card, group, position) in cards)
        {
            if (group.ChildGraph is null || card.GroupPins?.Count != card.Inputs.Count) throw new ArgumentException("Invalid GPU clipboard nodes.");
            var (copy, pin) = GraphWorkspaceViewModel.CopyGroup(group);
            edits.Add(new() { Action = "group-add", KernelId = kernel, NodeId = ids[card.Id], Group = copy, Position = position });
            foreach (var output in outputs.Where(item => item.Inputs.FirstOrDefault() == card.Id)) ids[output.Id] = ids[card.Id] + "." + pin(output.Attribute ?? "");
            var pins = GpuKernelGroups.Inputs(copy).Select(port => port.Id).ToList();
            for (var index = 0; index < card.Inputs.Count; index++)
                if (card.Inputs[index].Length > 0 && pins.IndexOf(pin(card.GroupPins[index])) is var input and >= 0)
                    wires.Add(new() { Action = "connect", KernelId = kernel, NodeId = ids[card.Id], SourceId = card.Inputs[index], Input = input });
        }
        return [.. wires.Select(wire => wire with { SourceId = ids[wire.SourceId!] })];
    }
}
