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

    public static async Task<LoadedLiberaFxProject> LoadAsync(Stream stream)
    {
        ArgumentNullException.ThrowIfNull(stream);
        var document = await JsonSerializer.DeserializeAsync<LiberaFxProjectDocument>(stream, Options)
            ?? throw new InvalidDataException("The project file is empty.");
        if (document.FormatVersion != CurrentFormatVersion)
            throw new InvalidDataException($"Project format version {document.FormatVersion} is not supported.");
        if (document.Nodes is null || document.Connections is null)
            throw new InvalidDataException("The project file is missing its graph data.");

        // #117: nodes whose definition is missing open as unknown nodes (kept whole) instead of refusing the project.
        UnknownNodes.Register(
            document.Nodes.Where(node => node is not null).Select(node => (node!.Id, node.Kind)),
            document.Connections.Where(edge => edge is not null).Select(edge =>
                new GraphConnectionSnapshot(edge!.SourceNodeId, edge.TargetNodeId, edge.TargetPortId, edge.SourcePortId)),
            document.Nodes.Select(node => node?.ChildGraph)
                .Concat(document.History?.Entries.Select(entry => entry.State) ?? []));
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
        if (document.History is { } savedHistory)
        {
            var migratedEntries = savedHistory.Entries.Select(e =>
            {
                var state = e.State;
                var migrated = ParticleEmission.Migrate(state);
                return ReferenceEquals(state, migrated) ? e : e with { State = migrated };
            }).ToArray();
            var archiveIds = migratedEntries.Where(e => e.ArchiveId is not null).Select(e => e.ArchiveId!.Value).ToHashSet();
            document = document with { History = savedHistory with { Entries = migratedEntries,
                Archives = savedHistory.Archives.Where(a => archiveIds.Contains(a.Id)).ToArray() } };
        }
        ValidateGraph(graph);
        if (document.History is null)
            throw new InvalidDataException("The project file is missing its history timeline.");
        var history = WithGraphsEffectPaths(document.History, graph);
        ValidateHistory(history, graph);
        return new LoadedLiberaFxProject(graph, history) { Dependencies = document.Dependencies };
    }

    // #353: until 2026.12.579 a first save, or a save to another folder, wrote the new Effect node paths into the graph but
    // not into the history, and the file was refused here. The graph's paths are the right ones, so the history takes them;
    // a file that differs in anything else is still refused.
    private static UndoRedoHistorySnapshot WithGraphsEffectPaths(UndoRedoHistorySnapshot history, GraphSnapshot graph)
    {
        if (history.Entries?.FirstOrDefault(entry => entry?.Id == history.CurrentNodeId) is not { } current ||
            GraphSnapshot.ContentEquals(current.State, graph)) return history;
        var paths = new Dictionary<Guid, string>();
        Collect(graph);
        if (paths.Count == 0 || !GraphSnapshot.ContentEquals(Rewrite(current.State), graph)) return history;
        return history.Rewrite(Rewrite);

        void Collect(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
                if (EffectNodeSchema.Read(node) is { } link) paths[node.Id] = link.Path;
                else if (node.ChildGraph is { } child) Collect(child);
        }

        GraphSnapshot Rewrite(GraphSnapshot scope)
        {
            var nodes = scope.Nodes.Select(node =>
            {
                if (EffectNodeSchema.Read(node) is { } link)
                    return paths.TryGetValue(node.Id, out var path) && path != link.Path
                        ? EffectNodeSchema.WithLink(node, link with { Path = path }) : node;
                return node.ChildGraph is { } child && Rewrite(child) is var inner && !ReferenceEquals(inner, child)
                    ? node with { ChildGraph = inner } : node;
            }).ToArray();
            return nodes.Zip(scope.Nodes).All(pair => ReferenceEquals(pair.First, pair.Second)) ? scope : scope with { Nodes = nodes };
        }
    }

    private static void ValidateHistory(UndoRedoHistorySnapshot history, GraphSnapshot graph)
    {
        if (history.Entries is null)
            throw new InvalidDataException("The project history is missing its entries.");
        foreach (var entry in history.Entries)
        {
            if (entry is null || entry.State is null)
                throw new InvalidDataException("The project history contains an empty state.");
            ValidateGraph(entry.State);
        }
        var current = history.Entries.FirstOrDefault(entry => entry.Id == history.CurrentNodeId);
        if (current is null || !GraphSnapshot.ContentEquals(current.State, graph))
            throw new InvalidDataException("The project graph does not match its saved history position.");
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
