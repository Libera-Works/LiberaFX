using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Project;

/// <summary>#395: compares a graph with what comes back from a file. A file has the one form of a graph (<see cref="EffectForm"/>), and no ids of comments and of the keys of curves.</summary>
internal static class SavedGraph
{
    /// <remarks>Opening a file runs the conversion (#564), so a graph that code made in an earlier form comes back in today's.</remarks>
    public static bool Same(GraphSnapshot before, GraphSnapshot after) => GraphSnapshot.ContentEquals(Today(before), Today(after));
    private static GraphSnapshot Today(GraphSnapshot graph) => AsSaved(EarlierForm.Steps(graph)?.Graph ?? graph);

    /// <summary>A project file with this graph.</summary>
    public static byte[] Bytes(GraphSnapshot graph) => ProjectDocumentWriter.Project(graph, null, null, out _);

    /// <summary>A project file in the form before the text, as it was saved until then.</summary>
    public static byte[] EarlierBytes(GraphSnapshot graph, UndoRedoHistorySnapshot? history = null) => JsonSerializer.SerializeToUtf8Bytes(new EarlierProject
    {
        Nodes = graph.Nodes.Select(node => new EarlierNode(node.Id, node.Name, node.Kind.Value, node.X, node.Y, node.Curve, node.ChildGraph, node.Parameters, node.GroupAsset, node.IsPolymorphic,
            node.GroupOverrides) { SignalKeys = node.SignalKeys }).ToList(),
        Connections = graph.Connections.Select(edge => new EarlierConnection(edge.SourceNodeId, edge.TargetNodeId, edge.TargetPortId, edge.SourcePortId)).ToList(),
        AssetId = graph.AssetId, AutoDestroyWhenIdle = graph.AutoDestroyWhenIdle, Seed = graph.Seed, WarmupTime = graph.WarmupTime, WarmupFps = graph.WarmupFps, TargetEngines = graph.TargetEngines?.ToList(),
        History = history
    }, Json);

    private static readonly JsonSerializerOptions Json = new() { Converters = { new JsonStringEnumConverter() } };

    public static GraphSnapshot AsSaved(GraphSnapshot graph) => EffectLanguageTests.Bare(EffectForm.Of(graph));
}
