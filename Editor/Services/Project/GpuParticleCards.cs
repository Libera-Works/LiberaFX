using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Project;

/// <summary>A GPU particle as a card of its own is a form of the compiler (docs/design/foundation-2.md): in a file, GPU particles are a Particle that runs on the GPU.</summary>
internal static class GpuParticleCards
{
    public static void Refuse(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Kind == GpuParticleEditorService.Kind) throw new InvalidDataException($"'{node.Name}' is a GPU Particle card of an earlier preview, and files of earlier previews do not open any more.");
            if (node.ChildGraph is { } child) Refuse(child);
        }
    }
}
