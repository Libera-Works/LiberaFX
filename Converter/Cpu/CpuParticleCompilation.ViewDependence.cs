using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #285 (docs/design/camera-views.md, "Per-view evaluation"): a CPU renderer whose Render Graph reads the camera (the
// Render View, its projection, a View Depth / Distance sort) is evaluated once per camera that draws it: sprites and models on
// the GPU (the GPU chain of CPU sprites and models), metaballs and ribbons on the CPU. A sprite or model that cannot run on
// the GPU is a compile error naming it; the editor frames it red with the same reason (CameraProblem). A decal is one
// scene object for every camera: on the CPU and on the GPU it follows one camera, and its card says so (DecalCamera).
public static partial class CpuParticleCompilation
{
    /// <summary>What a CPU renderer is called in the camera problem (its card), or null for other nodes.</summary>
    private static string? CameraRendererLabel(GraphNodeDefinition renderer) => !renderer.IsCpuRenderer ? null :
        renderer.Roles.Draws switch { RendererDrawings.Sprite => "Sprite Renderer", RendererDrawings.Model => "Model Renderer", _ => null };

    private const string NoGpuForm = "its Render Graph has no GPU form";

    /// <summary>
    /// The compile error a CPU renderer would give for reading the camera without a GPU form (localization-neutral
    /// parts: the reads and the reason), or null when it does not read the camera, runs on the GPU, or is no CPU renderer.
    /// A Procedural Model on the Model pin is refused by the compiler only (the renderer node alone does not show it).
    /// Graphs that do not compile for other reasons give null (their own error shows).
    /// </summary>
    public static (string Renderer, ViewDependence Bits, string Reason)? CameraProblem(GraphNodeSnapshot renderer)
    {
        if (GraphNodeDefinition.Find(renderer.Kind) is not { } definition || CameraRendererLabel(definition) is not { } label)
            return null;
        try
        {
            var node = RenderGraphSchema.WithDefault(renderer);
            var bits = ViewDependenceRules.Of(RenderGraphCompilation.Lower(node).Inputs, ParticleSort.Resolve(node));
            if ((bits & ViewDependenceRules.PerCamera) == 0) return null;
            var (program, fallback) = Services.Gpu.GpuRenderGraph.CompileCpuRenderer(node);
            return program is null ? (label, bits, fallback ?? NoGpuForm) : null;
        }
        catch (InvalidDataException)
        {
            return null;
        }
    }

    /// <summary>
    /// #285: what a CPU or GPU Decal Renderer, a Light Renderer (#150), or a project's own renderer (#302), reads of the camera (None:
    /// nothing, another renderer, or a graph that does not compile). Such a draw follows one camera, also where several cameras draw the effect.
    /// </summary>
    public static ViewDependence OneCamera(GraphNodeSnapshot renderer)
    {
        if (GraphNodeDefinition.Find(renderer.Kind) is not { } definition || !(definition.Roles.Draws == RendererDrawings.Decal ||
                definition.Roles.Draws == RendererDrawings.Light && definition.IsCpuRenderer || ProjectRenderers.Is(definition))) return ViewDependence.None;
        try
        {
            return ViewDependenceRules.Of(RenderGraphCompilation.Lower(RenderGraphSchema.WithDefault(renderer)).Inputs, ProjectRenderers.Is(definition) ? ParticleSort.Resolve(renderer) : null) &
                ViewDependenceRules.PerCamera;
        }
        catch (InvalidDataException)
        {
            return ViewDependence.None;
        }
    }
}
