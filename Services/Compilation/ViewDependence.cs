namespace LiberaFx.Services.Compilation;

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
}
