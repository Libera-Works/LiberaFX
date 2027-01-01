using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>Whether this is the Render Graph of a GPU renderer (or a group in it).</summary>
    public bool IsGpuRenderGraph => _graphPath.Count > 0 && NodeAvailability.PlaceOf(_document._rootSnapshot, _graphPath) == NodePlace.GpuRender;

    /// <summary>#225: the program of the GPU Particle whose Render Graph this is, or null.</summary>
    internal LiberaFx.Converter.Gpu.GpuProgram? RenderedGpuProgram => RenderParticleCustomSchema.Program(_document._rootSnapshot, _graphPath);
}
