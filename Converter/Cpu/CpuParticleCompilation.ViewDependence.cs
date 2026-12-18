using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #285 (docs/design/camera-views.md, "Per-view evaluation"): a CPU renderer whose Render Graph reads the camera (the
// Render View, its projection, a View Depth / Distance sort) is evaluated once per camera that draws it, on the GPU (the
// GPU chain of CPU sprites and models). One that cannot run there is a compile error naming it; the editor frames it red with the
// same reason (CameraProblem).
public static partial class CpuParticleCompilation
{
    /// <summary>What a CPU renderer is called in the camera problem (its card), or null for other nodes.</summary>
    private static string? CameraRendererLabel(Guid typeId) =>
        typeId == SpriteDrawTypeId ? "Sprite Renderer" : typeId == ModelDrawTypeId ? "Model Renderer" :
        typeId == MetaballDrawTypeId ? "Metaball Renderer" : typeId == DecalDrawTypeId ? "Decal Renderer" : null;

    private const string NoGpuForm = "its Render Graph has no GPU form";

    /// <summary>Why a draw of this renderer type cannot run on the GPU: only CPU sprites and models have a GPU chain.</summary>
    private static string NoGpuChain(Guid typeId) =>
        typeId == MetaballDrawTypeId ? "CPU metaballs are built on the CPU" : "CPU decals are placed on the CPU";

    /// <summary>
    /// The compile error a CPU renderer would give for reading the camera without a GPU form (localization-neutral
    /// parts: the reads and the reason), or null when it does not read the camera, runs on the GPU, or is no CPU renderer.
    /// A Procedural Model on the Model pin is refused by the compiler only (the renderer node alone does not show it).
    /// Graphs that do not compile for other reasons give null (their own error shows).
    /// </summary>
    public static (string Renderer, ViewDependence Bits, string Reason)? CameraProblem(GraphNodeSnapshot renderer)
    {
        if (GraphNodeDefinition.Find(renderer.Kind) is not { } definition || CameraRendererLabel(definition.TypeId) is not { } label)
            return null;
        try
        {
            var node = RenderGraphSchema.WithDefault(renderer);
            var sorts = definition.TypeId == SpriteDrawTypeId || definition.TypeId == ModelDrawTypeId;
            var bits = ViewDependenceRules.Of(RenderGraphCompilation.Lower(node).Inputs, sorts ? ParticleSort.Resolve(node) : null);
            if ((bits & ViewDependenceRules.PerCamera) == 0) return null;
            if (!sorts) return (label, bits, NoGpuChain(definition.TypeId));
            var (program, fallback) = Services.Gpu.GpuRenderGraph.CompileCpuRenderer(node);
            return program is null ? (label, bits, fallback ?? NoGpuForm) : null;
        }
        catch (InvalidDataException)
        {
            return null;
        }
    }
}
