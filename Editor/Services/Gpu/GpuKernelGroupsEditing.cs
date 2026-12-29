using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using static LiberaFx.Services.Gpu.GpuKernelGroups;

namespace LiberaFx.Services.Gpu;

// #360: adding a Graph Group to a kernel, which only the editor does. Callers write GpuKernelGroups.Add(...), as for the rest of it.
public static class GpuKernelGroupsEditing
{
    extension(GpuKernelGroups)
    {
        /// <summary>The state and the graph of the GPU Particle with one more group: its node in the graph, its card in the kernel.</summary>
        internal static (GpuEditorState State, GraphSnapshot Child) Add(GraphWorkspaceViewModel graph, GraphNodeViewModel particle, GpuEditorState state, GraphSnapshot child, GpuEdit edit)
        {
            var kernel = state.Program.Kernels.SingleOrDefault(item => item.Id == edit.KernelId) ?? throw new ArgumentException("Kernel not found.");
            if (particle.Definition.Kind != GpuParticleEditorService.Kind) throw new ArgumentException("Only the kernels of a GPU Particle take a Graph Group.");
            var group = edit.Group ?? graph.NewGroup(edit.GroupAsset);
            if (group.Kind != GraphNodeKind.GraphGroup || group.ChildGraph is null || child.Nodes.Any(node => node.Id == group.Id)) throw new ArgumentException("A new Graph Group node is required.");
            if (GraphWorkspaceViewModel.GroupPlaceMessage(group.ChildGraph, group.Name, Place(kernel)) is { } elsewhere) throw new InvalidOperationException(elsewhere);
            var id = edit.NodeId ?? "n_" + Guid.NewGuid().ToString("N");
            if (id.Length is 0 or > 64 || kernel.Nodes.Any(node => node.Id == id)) throw new ArgumentException("A new node ID of at most 64 characters is required.");
            kernel.Nodes.Add(new GpuNode { Id = id, Op = GpuOp.Group, Type = GpuType.Float, Attribute = group.Id.ToString("D"), Inputs = [], GroupPins = [] });
            state.Positions[GpuParticleEditorService.Key(kernel.Id, id)] = edit.Position ?? new(60 + kernel.Nodes.Count * 30, 60 + kernel.Nodes.Count * 40);
            child = child with { Nodes = [.. child.Nodes, group with { X = 80, Y = 80 + 180 * child.Nodes.Count }] };
            return (WithPins(state, child), child);
        }

        /// <summary>The Graph Group that a card shows, or null.</summary>
        public static GraphNodeSnapshot? Find(GraphSnapshot? child, GpuNode card) =>
            GpuGroupCards.GroupOf(card) is { } id ? child?.Nodes.FirstOrDefault(node => node.Id == id && IsGroup(node)) : null;

        /// <summary>Whether a value of <paramref name="source"/> can go to an input of a card: the type of the pin, or a number for a vector.</summary>
        internal static bool Takes(GraphSnapshot? child, GpuNode card, int input, GpuType source) =>
            Find(child, card) is { } group && card.GroupPins?.ElementAtOrDefault(input) is { } pin && Inputs(group).FirstOrDefault(port => port.Id == pin) is { } port &&
            Fits(source, Type(port.PortType)!.Value);
    }
}
