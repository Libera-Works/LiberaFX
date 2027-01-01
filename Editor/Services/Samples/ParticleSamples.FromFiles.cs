using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

namespace LiberaFx.Services.Samples;

// Samples whose bundled file is the source: nobody makes them from code, a change is an edit of the effect or of its text.
public static partial class ParticleSamples
{
    public const string GpuCameraSnowFollow = "GpuCameraSnowFollow", GpuDecalLights = "GpuDecalLights", PointSetBandName = "GpuPointSetBand", RibbonDustName = "GpuRibbonDust",
        RibbonSleeveName = "GpuRibbonSleeve";

    /// <summary>The samples without a generator. This is the one list of them; --bundled-samples reads it too.</summary>
    public static IReadOnlyList<string> FromFiles { get; } =
    [
        GpuCameraSnowFollow, "GpuCollideDebris", "GpuCurl100k", "GpuCurlTurbulence", GpuDecalLights, "GpuFireworks", "GpuFluidVelocity", PointSetBandName, RibbonDustName, RibbonSleeveName, GpuStandardModules
    ];

    private static GraphSnapshot FromFile(string name)
    {
        using var file = EditorAssets.Open("Samples", name, ProjectFileService.FileExtension);
        // From memory: a read that waits would hold the thread of the user interface for ever, which waits here for its result.
        using var copy = new MemoryStream();
        file.CopyTo(copy);
        copy.Position = 0;
        return ProjectDocumentReader.LoadAsync(copy, withHistory: false).GetAwaiter().GetResult().Graph with { AssetId = null, Lines = null };
    }
}
