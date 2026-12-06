using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Project;

public static class ProjectDocumentReader
{
    public const int CurrentFormatVersion = TopologyLayer.ProjectFormatVersion;
    private static readonly JsonSerializerOptions Options = new()
    {
        Converters = { new JsonStringEnumConverter() }
    };

    public static async Task<LoadedLiberaFxProject> LoadAsync(Stream stream)
    {
        ArgumentNullException.ThrowIfNull(stream);
        var document = await JsonSerializer.DeserializeAsync<LiberaFxProjectDocument>(stream, Options)
            ?? throw new InvalidDataException("The project file is empty.");
        if (document.FormatVersion < 1 || document.FormatVersion > CurrentFormatVersion)
            throw new InvalidDataException($"Project format version {document.FormatVersion} is not supported.");
        if (document.Nodes is null || document.Connections is null)
            throw new InvalidDataException("The project file is missing its graph data.");

        var nodes = new List<GraphNodeSnapshot>(document.Nodes.Count);
        foreach (var node in document.Nodes)
        {
            if (node is null || !GraphNodeDefinition.TryFind(node.Kind, out var definition))
                throw new InvalidDataException("The project contains an unknown node type.");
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
            ResourceIdentities = document.ResourceIdentities
        };
        WarmupSettings.Validate(graph.WarmupTime, graph.WarmupFps);
        if (document.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
        if (document.FormatVersion < TemporalValueSchema.ProjectFormatVersion && (TemporalValueSchema.Contains(graph) ||
            document.History?.Entries.Any(e => TemporalValueSchema.Contains(e.State)) == true))
            throw new InvalidDataException("Emitter Context and Previous Value require project format 29 or later.");
        if (document.FormatVersion < 28 && (ParticleEmission.Contains(graph) ||
            document.History?.Entries.Any(e => ParticleEmission.Contains(e.State)) == true))
            throw new InvalidDataException("Emission graphs require project format 28 or later.");
        if (document.FormatVersion < GraphLayers.ProjectFormatVersion && (GraphLayers.Contains(graph) ||
            document.History?.Entries.Any(e => GraphLayers.Contains(e.State)) == true))
            throw new InvalidDataException("Field and Topology graphs require project format 30 or later.");
        if (document.FormatVersion < TopologyLayer.ProjectFormatVersion && (TopologyLayer.Contains(graph) ||
            document.History?.Entries.Any(e => TopologyLayer.Contains(e.State)) == true))
            throw new InvalidDataException("Named topologies require project format 31 or later.");
        graph = TopologyLayer.Migrate(ParticleEmission.Migrate(graph));
        if (document.History is { } savedHistory)
        {
            var migratedEntries = savedHistory.Entries.Select(e =>
            {
                var state = e.State;
                var migrated = TopologyLayer.Migrate(ParticleEmission.Migrate(state));
                return ReferenceEquals(state, migrated) ? e : e with { State = migrated };
            }).ToArray();
            var archiveIds = migratedEntries.Where(e => e.ArchiveId is not null).Select(e => e.ArchiveId!.Value).ToHashSet();
            document = document with { History = savedHistory with { Entries = migratedEntries,
                Archives = savedHistory.Archives.Where(a => archiveIds.Contains(a.Id)).ToArray() } };
        }
        ValidateGraph(graph);
        if (document.FormatVersion >= 2 && document.History is null)
            throw new InvalidDataException("The project file is missing its history timeline.");
        if (document.History is { } history) ValidateHistory(history, graph);
        if (document.FormatVersion < 27 &&
            (ParticleTopology.ContainsSuspendedRibbon(graph) ||
             document.History?.Entries.Any(entry => ParticleTopology.ContainsSuspendedRibbon(entry.State)) == true))
            throw new InvalidDataException("Suspended CPU Ribbon settings require project format 27 or later.");
        if (document.FormatVersion < 26 &&
            (ParticleTopology.ContainsIdentifiedTopology(graph) || GpuParticleEditorService.ContainsSharedTopology(graph) ||
             document.History?.Entries.Any(entry => ParticleTopology.ContainsIdentifiedTopology(entry.State) ||
                 GpuParticleEditorService.ContainsSharedTopology(entry.State)) == true))
            throw new InvalidDataException("Identified particle topology requires project format 26 or later.");
        if (document.FormatVersion < 25 &&
            (CpuParticleSchema.ContainsSharedRendererRoles(graph) ||
             document.History?.Entries.Any(entry => CpuParticleSchema.ContainsSharedRendererRoles(entry.State)) == true))
            throw new InvalidDataException("Experimental CPU renderer roles require project format 25 or later.");
        if (document.FormatVersion < 24 &&
            (CpuSpriteTopology.Contains(graph) ||
             document.History?.Entries.Any(entry => CpuSpriteTopology.Contains(entry.State)) == true))
            throw new InvalidDataException("Experimental CPU Sprite topology requires project format 24 or later.");
        if (document.FormatVersion < 23 &&
            (GpuParticleEditorService.ContainsRibbonTrail(graph) ||
             document.History?.Entries.Any(entry => GpuParticleEditorService.ContainsRibbonTrail(entry.State)) == true))
            throw new InvalidDataException("GPU Ribbon Trail requires project format 23 or later.");
        if (document.FormatVersion < 22 &&
            (ParticleTopology.ContainsCpuTrail(graph) ||
             document.History?.Entries.Any(entry => ParticleTopology.ContainsCpuTrail(entry.State)) == true))
            throw new InvalidDataException("CPU Ribbon Trail requires project format 22 or later.");
        if (document.FormatVersion < 21 &&
            (ParticleTopology.ContainsWidthWave(graph) ||
             document.History?.Entries.Any(entry => ParticleTopology.ContainsWidthWave(entry.State)) == true))
            throw new InvalidDataException("CPU Ribbon width waves require project format 21 or later.");
        if (document.FormatVersion < 20 &&
            (GpuParticleEditorService.ContainsRibbonWidthProfile(graph) ||
             document.History?.Entries.Any(entry => GpuParticleEditorService.ContainsRibbonWidthProfile(entry.State)) == true))
            throw new InvalidDataException("GPU Ribbon width profiles require project format 20 or later.");
        if (document.FormatVersion < 19 &&
            (ParticleTopology.ContainsWidthProfile(graph) ||
             document.History?.Entries.Any(entry => ParticleTopology.ContainsWidthProfile(entry.State)) == true))
            throw new InvalidDataException("CPU Ribbon width profiles require project format 19 or later.");
        if (document.FormatVersion < 18 &&
            (ParticleTopology.ContainsCrossDiagnostic(graph) || GpuParticleEditorService.ContainsCrossRibbonSource(graph) ||
             document.History?.Entries.Any(entry => ParticleTopology.ContainsCrossDiagnostic(entry.State) ||
                 GpuParticleEditorService.ContainsCrossRibbonSource(entry.State)) == true))
            throw new InvalidDataException("Cross Ribbon source requires project format 18 or later.");
        if (document.FormatVersion < 17 &&
            (ParticleTopology.ContainsDiagnostic(graph) ||
             document.History?.Entries.Any(entry => ParticleTopology.ContainsDiagnostic(entry.State)) == true))
            throw new InvalidDataException("CPU Ribbon diagnostics require project format 17 or later.");
        if (document.FormatVersion < 16 &&
            (GpuParticleEditorService.ContainsPrivateRibbonSource(graph) ||
             document.History?.Entries.Any(entry => GpuParticleEditorService.ContainsPrivateRibbonSource(entry.State)) == true))
            throw new InvalidDataException("Private GPU Ribbon source requires project format 16 or later.");
        if (document.FormatVersion < 15 &&
            (ParticleTopology.ContainsDraft(graph) ||
             document.History?.Entries.Any(entry => ParticleTopology.ContainsDraft(entry.State)) == true))
            throw new InvalidDataException("Particle topology drafts require project format 15 or later.");
        if (document.FormatVersion < 14 && document.History?.Archives.Count > 0)
            throw new InvalidDataException("Compressed history requires project format 14 or later.");
        if (document.FormatVersion < 12 &&
            (SignalTimeline.ContainsKeys(graph) ||
             document.History?.Entries?.Any(entry => SignalTimeline.ContainsKeys(entry.State)) == true))
            throw new InvalidDataException("Signal timeline keys require project format 12 or later.");
        if (document.FormatVersion < 10 &&
            (GroupExposedItems.ContainsMetadata(graph) ||
             document.History?.Entries?.Any(entry => GroupExposedItems.ContainsMetadata(entry.State)) == true))
            throw new InvalidDataException("This project uses group exposed items with an older format version.");
        return new LoadedLiberaFxProject(graph, document.History);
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
