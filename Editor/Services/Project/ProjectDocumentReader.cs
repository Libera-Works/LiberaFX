using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Project;

public static class ProjectDocumentReader
{
    public const int CurrentFormatVersion = FormatVersions.Project;
    private static readonly JsonSerializerOptions Options = new()
    {
        Converters = { new JsonStringEnumConverter() }
    };

    /// <summary>#417: said for a file with undo steps in the form before the compressed one. Opening it without them would lose
    /// them at the next save, so it does not open.</summary>
    public const string OldHistory = "This project file holds its undo history in the form of an earlier version, which this version " +
        "does not read. The file was not changed. To use it here, open it in the version that saved it, set the number of saved " +
        "history entries to 1 and save it.";

    /// <param name="withHistory">False when only the graph is asked for: the undo history is not decoded then.</param>
    public static async Task<LoadedLiberaFxProject> LoadAsync(Stream stream, bool withHistory = true)
    {
        ArgumentNullException.ThrowIfNull(stream);
        var document = await JsonSerializer.DeserializeAsync<LiberaFxProjectDocument>(stream, Options)
            ?? throw new InvalidDataException("The project file is empty.");
        if (document.FormatVersion != CurrentFormatVersion)
            throw new InvalidDataException($"Project format version {document.FormatVersion} is not supported.");
        if (document.Nodes is null || document.Connections is null)
            throw new InvalidDataException("The project file is missing its graph data.");

        // Held here, so that each block is decoded once for all that follows.
        var history = withHistory ? document.History : null;
        if (history is { Entries.Count: > 1 } && history.Entries.Any(entry => entry.HadStateAsText)) throw new InvalidDataException(OldHistory);
        var states = history?.Archives.Select(block => block.States).ToArray() ?? [];

        // #117: nodes whose definition is missing open as unknown nodes (kept whole) instead of refusing the project.
        UnknownNodes.Register(
            document.Nodes.Where(node => node is not null).Select(node => (node!.Id, node.Kind)),
            document.Connections.Where(edge => edge is not null).Select(edge =>
                new GraphConnectionSnapshot(edge!.SourceNodeId, edge.TargetNodeId, edge.TargetPortId, edge.SourcePortId)),
            document.Nodes.Select(node => node?.ChildGraph)
                .Concat(states.SelectMany(block => block)));
        var nodes = new List<GraphNodeSnapshot>(document.Nodes.Count);
        foreach (var node in document.Nodes)
        {
            if (node is null || !GraphNodeDefinition.TryFind(node.Kind, out var definition))
                throw new InvalidDataException("The project contains an empty or nameless node.");
            nodes.Add(new GraphNodeSnapshot(node.Id, definition!.Kind, node.Name, node.X, node.Y,
                definition.PortType, definition.PortCategory, node.Curve, node.ChildGraph, node.Parameters,
                node.GroupAsset, node.IsPolymorphic, node.GroupOverrides) { SignalKeys = node.SignalKeys });
        }
        var connections = document.Connections.Select(connection => connection is null
            ? throw new InvalidDataException("The project contains an empty connection.")
            : new GraphConnectionSnapshot(connection.SourceNodeId, connection.TargetNodeId,
                connection.TargetPortId, connection.SourcePortId)).ToArray();
        var graph = new GraphSnapshot(nodes, connections)
        {
            AutoDestroyWhenIdle = document.AutoDestroyWhenIdle,
            WarmupTime = document.WarmupTime,
            WarmupFps = document.WarmupFps > 0 ? document.WarmupFps : WarmupSettings.DefaultFps,
            FixedStepRate = document.FixedStepRate,
            FixedStepMaxSteps = document.FixedStepMaxSteps,
            FixedSeed = document.FixedSeed,
            GameTags = GameTags.Normalize(document.GameTags),
            CurveLut = document.CurveLut,
            PreviewRange = document.PreviewRange,
            PreviewMotion = PreviewMotion.Normalize(document.PreviewMotion),
            ResourceIdentities = document.ResourceIdentities,
            TargetEngines = EngineTargets.Normalize(document.TargetEngines),
            SortGroups = DrawOrder.Normalize(document.SortGroups),
            LodLevels = DrawLevels.Normalize(document.LodLevels),
            RenderView = RenderViews.Normalize(document.RenderView),
            AssetId = document.AssetId is { } assetId && assetId != Guid.Empty ? assetId : null
        };
        WarmupSettings.Validate(graph.WarmupTime, graph.WarmupFps);
        FixedStepSettings.Validate(graph.FixedStepRate, graph.FixedStepMaxSteps);
        PreviewTimeRange.Validate(graph.PreviewRange);
        PreviewMotion.Validate(graph.PreviewMotion);
        if (document.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
        graph = ParticleEmission.Migrate(graph);
        ValidateGraph(graph);
        if (history is null) return new LoadedLiberaFxProject(graph, null) { Dependencies = document.Dependencies };
        int lost;
        try { history = history.Open(graph, out lost); }
        catch (InvalidDataException) { (history, lost) = (null, Math.Max(1, document.History!.Entries.Count)); } // the graph opens in any case
        GC.KeepAlive(states);
        return new LoadedLiberaFxProject(graph, history) { Dependencies = document.Dependencies, LostHistoryEntries = lost };
    }

    private static void ValidateGraph(GraphSnapshot snapshot)
    {
        try { GraphValidator.ValidateDocument(snapshot); }
        catch (ArgumentNullException ex)
        {
            throw new InvalidDataException("The project contains an incomplete graph snapshot.", ex);
        }
        if (snapshot.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
    }
}
