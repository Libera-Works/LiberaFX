using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Preview;

internal static class PreviewResourceBindings
{
    public static bool HasMappings(GraphSnapshot graph) =>
        graph.ResourceIdentities is { } document && (document.Uses.Count > 0 || document.ParameterUses.Count > 0) ||
        ResourceIdentityExport.HasEmbeddedMetadata(graph);
}
