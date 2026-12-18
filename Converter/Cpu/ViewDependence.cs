namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #285: why a draw depends on the camera that draws it (docs/design/camera-views.md, "Per-view evaluation"). A draw
/// with any bit set is evaluated once per camera that draws it; a draw with none is evaluated once per step and shared
/// by every camera. The package carries the bits per draw ("viewDependent"); Core and the engines read them.
/// Values match the C++ <c>draw::ViewDependence</c> and <c>LIBERA_VIEW_DEPENDENT_*</c>.
/// </summary>
[Flags]
public enum ViewDependence : uint
{
    None = 0,
    /// <summary>The Render Graph reads the Render View matrix rows (Render View, Facing Camera, Camera Wrap, ...).</summary>
    ViewRows = 1,
    /// <summary>The Render Graph reads the Render View's projection.</summary>
    Projection = 2,
    /// <summary>The Render Graph reads LOD Fade, which each camera's LOD band decides.</summary>
    LodFade = 4,
    /// <summary>Particles are sorted by View Depth or Distance from the camera.</summary>
    Sort = 8,
    /// <summary>A ribbon faces the camera (its side vector depends on the camera).</summary>
    RibbonFacing = 16
}

public static class ViewDependenceRules
{
    /// <summary>The bits of a draw from its compiled Render Graph's inputs, its sort mode and its ribbon facing.</summary>
    public static ViewDependence Of(IEnumerable<RenderGraphInputBinding>? renderGraphInputs, string? sortMode = null,
        bool ribbonCameraFacing = false)
    {
        var bits = ViewDependence.None;
        foreach (var input in renderGraphInputs ?? [])
        {
            if (!input.Live) continue; // an unconnected Render View changes nothing

            bits |= input.Source switch
            {
                RenderGraphInputSource.ViewRow => ViewDependence.ViewRows,
                RenderGraphInputSource.ViewProjection => ViewDependence.Projection,
                RenderGraphInputSource.LodFade => ViewDependence.LodFade,
                _ => ViewDependence.None
            };
        }
        if (sortMode is "viewDepth" or "distance" or "ViewDepth" or "Distance") bits |= ViewDependence.Sort;
        if (ribbonCameraFacing) bits |= ViewDependence.RibbonFacing;
        return bits;
    }

    /// <summary>The bits that make a draw evaluated once per camera (LOD Fade splits by band; ribbon facing is the strip shader's).</summary>
    public const ViewDependence PerCamera = ViewDependence.ViewRows | ViewDependence.Projection | ViewDependence.Sort;

    /// <summary>
    /// #285: a CPU draw that reads the camera is evaluated once per camera on the GPU (the GPU chain of CPU sprites and models); a draw
    /// whose graph cannot run there is an error naming it (there is no per-camera evaluation on the CPU).
    /// <paramref name="gpuFallback"/>: why its graph cannot run on the GPU (null when it can).
    /// </summary>
    public static void RequireGpu(string renderer, string name, ViewDependence bits, string? gpuFallback)
    {
        if ((bits & PerCamera) == 0 || gpuFallback is null) return;
        throw new InvalidDataException(Problem(renderer, name, bits, gpuFallback));
    }

    /// <summary>The message of <see cref="RequireGpu"/> (also the editor's red frame on the renderer).</summary>
    public static string Problem(string renderer, string name, ViewDependence bits, string gpuFallback)
    {
        var reads = new List<string>();
        if (bits.HasFlag(ViewDependence.ViewRows)) reads.Add("the Render View");
        if (bits.HasFlag(ViewDependence.Projection)) reads.Add("the Render View's projection");
        if (bits.HasFlag(ViewDependence.Sort)) reads.Add("a View Depth / Distance sort");
        return $"{renderer} '{name}' depends on the camera ({string.Join(", ", reads)}), so it is evaluated once per camera, " +
            $"which runs on the GPU; but it cannot run there: {gpuFallback} (camera-views.md, Per-view evaluation).";
    }
}
