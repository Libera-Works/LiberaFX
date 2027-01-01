using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

/// <summary>#395: compares a graph with what comes back from a file. A file has the one form of a graph (<see cref="EffectForm"/>), and no ids of comments and of the keys of curves.</summary>
internal static class SavedGraph
{
    public static bool Same(GraphSnapshot before, GraphSnapshot after) => GraphSnapshot.ContentEquals(AsSaved(before), AsSaved(after));

    /// <summary>A project file with this graph.</summary>
    public static byte[] Bytes(GraphSnapshot graph) => ProjectDocumentWriter.Project(graph, null, null, out _);

    /// <summary>A new Particle card that runs on the GPU, in the graph that is open.</summary>
    public static GraphNodeViewModel GpuCard(GraphWorkspaceViewModel graph, double x = 80, double y = 80)
    {
        var card = graph.CreateNode(new GraphNodeKind("CpuParticle"), x, y);
        graph.SetParameter(card, RunsOnSetting.ParameterId, JsonSerializer.SerializeToElement(RunsOnSetting.Gpu));
        return card;
    }
    public static GraphSnapshot AsSaved(GraphSnapshot graph) => EffectLanguageTests.Bare(EffectForm.Of(graph));
}
