using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Project;

public sealed class ProjectFileService
{
    public const string FileExtension = ".lfxproj";

    private const int CurrentFormatVersion = ProjectDocumentReader.CurrentFormatVersion;

    private static readonly JsonSerializerOptions SerializerOptions = new()
    {
        Converters = { new JsonStringEnumConverter() },
        WriteIndented = true
    };

    public async Task<SavedLiberaFxProject> SaveAsync(Stream stream, GraphWorkspaceViewModel workspace)
    {
        ArgumentNullException.ThrowIfNull(stream);
        ArgumentNullException.ThrowIfNull(workspace);

        var snapshot = workspace.CreateSnapshot();
        GraphValidator.ValidateDocument(snapshot);
        if (snapshot.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
        var history = workspace.History.CreateSnapshot(forSaving: true);
        var document = new LiberaFxProjectDocument
        {
            FormatVersion = FormatVersionFor(snapshot, history.Entries.Select(e => e.State)),
            Nodes = snapshot.Nodes
                .Select(node => new LiberaFxProjectNode(
                    node.Id,
                    node.Name,
                    node.Kind.ToString(),
                    node.X,
                    node.Y,
                    node.Curve,
                    node.ChildGraph,
                    node.Parameters,
                    node.GroupAsset,
                    node.IsPolymorphic,
                    node.GroupOverrides) { SignalKeys = node.SignalKeys })
                .ToList(),
            Connections = snapshot.Connections
                .Select(connection => new LiberaFxProjectConnection(
                    connection.SourceNodeId,
                    connection.TargetNodeId,
                    connection.TargetPortId,
                    connection.SourcePortId))
                .ToList(),
            AutoDestroyWhenIdle = snapshot.AutoDestroyWhenIdle,
            WarmupTime = snapshot.WarmupTime,
            WarmupFps = snapshot.WarmupFps,
            History = history,
            ResourceIdentities = snapshot.ResourceIdentities,
            TargetEngines = snapshot.TargetEngines?.ToList(),
            Dependencies = ProjectDependencyCollector.Collect(snapshot, history.Entries.Select(e => e.State),
                workspace.SavedDependencies)
        };

        await JsonSerializer.SerializeAsync(stream, document, SerializerOptions);
        return new SavedLiberaFxProject(snapshot, history);
    }

    /// <summary>The oldest project format that can hold this graph and its history states.</summary>
    public static int FormatVersionFor(GraphSnapshot snapshot, IEnumerable<GraphSnapshot> historyStates)
    {
        var states = historyStates.ToArray();
        return GraphLayers.ContainsPointSets(snapshot) || states.Any(e => GraphLayers.ContainsPointSets(e)) ? GraphLayers.PointSetFormatVersion :
                TopologyLayer.Contains(snapshot) || states.Any(e => TopologyLayer.Contains(e)) ? TopologyLayer.ProjectFormatVersion :
                GraphLayers.Contains(snapshot) || states.Any(e => GraphLayers.Contains(e)) ? GraphLayers.ProjectFormatVersion :
                TemporalValueSchema.Contains(snapshot) || states.Any(e => TemporalValueSchema.Contains(e)) ? 29 :
                ParticleEmission.Contains(snapshot) || states.Any(e => ParticleEmission.Contains(e)) ? 28 :
                ParticleTopology.ContainsSuspendedRibbon(snapshot) ||
                states.Any(entry => ParticleTopology.ContainsSuspendedRibbon(entry)) ? 27 :
                ParticleTopology.ContainsIdentifiedTopology(snapshot) || ParticleTopology.ContainsIdentifiedGpuDraft(snapshot) ||
                states.Any(entry => ParticleTopology.ContainsIdentifiedTopology(entry) ||
                    ParticleTopology.ContainsIdentifiedGpuDraft(entry)) ? 26 :
                CpuSpriteTopology.Contains(snapshot) ||
                states.Any(entry => CpuSpriteTopology.Contains(entry)) ? 24 :
                ParticleTopology.ContainsCpuTrail(snapshot) ||
                states.Any(entry => ParticleTopology.ContainsCpuTrail(entry)) ? 22 :
                ParticleTopology.ContainsWidthWave(snapshot) ||
                states.Any(entry => ParticleTopology.ContainsWidthWave(entry)) ? 21 :
                ParticleTopology.ContainsWidthProfile(snapshot) ||
                states.Any(entry => ParticleTopology.ContainsWidthProfile(entry)) ? 19 :
                ParticleTopology.ContainsCrossDiagnostic(snapshot) ||
                states.Any(entry => ParticleTopology.ContainsCrossDiagnostic(entry)) ? 18 :
                ParticleTopology.ContainsDiagnostic(snapshot) ||
                states.Any(entry => ParticleTopology.ContainsDiagnostic(entry)) ? 17 :
                ParticleTopology.ContainsDraft(snapshot) ||
                states.Any(entry => ParticleTopology.ContainsDraft(entry)) ? 15 : 14;
    }

    public Task<LoadedLiberaFxProject> LoadAsync(Stream stream) => ProjectDocumentReader.LoadAsync(stream);
}
