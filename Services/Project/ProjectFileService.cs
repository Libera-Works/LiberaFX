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
            FormatVersion = TopologyLayer.Contains(snapshot) || history.Entries.Any(e => TopologyLayer.Contains(e.State)) ? CurrentFormatVersion :
                GraphLayers.Contains(snapshot) || history.Entries.Any(e => GraphLayers.Contains(e.State)) ? GraphLayers.ProjectFormatVersion :
                TemporalValueSchema.Contains(snapshot) || history.Entries.Any(e => TemporalValueSchema.Contains(e.State)) ? 29 :
                ParticleEmission.Contains(snapshot) || history.Entries.Any(e => ParticleEmission.Contains(e.State)) ? 28 :
                ParticleTopology.ContainsSuspendedRibbon(snapshot) ||
                history.Entries.Any(entry => ParticleTopology.ContainsSuspendedRibbon(entry.State)) ? 27 :
                ParticleTopology.ContainsIdentifiedTopology(snapshot) || ParticleTopology.ContainsIdentifiedGpuDraft(snapshot) ||
                GpuParticleEditorService.ContainsSharedTopology(snapshot) ||
                history.Entries.Any(entry => ParticleTopology.ContainsIdentifiedTopology(entry.State) ||
                    ParticleTopology.ContainsIdentifiedGpuDraft(entry.State) ||
                    GpuParticleEditorService.ContainsSharedTopology(entry.State)) ? 26 :
                CpuParticleSchema.ContainsSharedRendererRoles(snapshot) ||
                history.Entries.Any(entry => CpuParticleSchema.ContainsSharedRendererRoles(entry.State)) ? 25 :
                CpuSpriteTopology.Contains(snapshot) ||
                history.Entries.Any(entry => CpuSpriteTopology.Contains(entry.State)) ? 24 :
                GpuParticleEditorService.ContainsRibbonTrail(snapshot) ||
                history.Entries.Any(entry => GpuParticleEditorService.ContainsRibbonTrail(entry.State)) ? 23 :
                ParticleTopology.ContainsCpuTrail(snapshot) ||
                history.Entries.Any(entry => ParticleTopology.ContainsCpuTrail(entry.State)) ? 22 :
                ParticleTopology.ContainsWidthWave(snapshot) ||
                history.Entries.Any(entry => ParticleTopology.ContainsWidthWave(entry.State)) ? 21 :
                GpuParticleEditorService.ContainsRibbonWidthProfile(snapshot) ||
                history.Entries.Any(entry => GpuParticleEditorService.ContainsRibbonWidthProfile(entry.State)) ? 20 :
                ParticleTopology.ContainsWidthProfile(snapshot) ||
                history.Entries.Any(entry => ParticleTopology.ContainsWidthProfile(entry.State)) ? 19 :
                ParticleTopology.ContainsCrossDiagnostic(snapshot) || GpuParticleEditorService.ContainsCrossRibbonSource(snapshot) ||
                history.Entries.Any(entry => ParticleTopology.ContainsCrossDiagnostic(entry.State) ||
                    GpuParticleEditorService.ContainsCrossRibbonSource(entry.State)) ? 18 :
                ParticleTopology.ContainsDiagnostic(snapshot) ||
                history.Entries.Any(entry => ParticleTopology.ContainsDiagnostic(entry.State)) ? 17 :
                GpuParticleEditorService.ContainsPrivateRibbonSource(snapshot) ||
                history.Entries.Any(entry => GpuParticleEditorService.ContainsPrivateRibbonSource(entry.State)) ? 16 :
                ParticleTopology.ContainsDraft(snapshot) ||
                history.Entries.Any(entry => ParticleTopology.ContainsDraft(entry.State)) ? 15 : 14,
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
            ResourceIdentities = snapshot.ResourceIdentities
        };

        await JsonSerializer.SerializeAsync(stream, document, SerializerOptions);
        return new SavedLiberaFxProject(snapshot, history);
    }

    public Task<LoadedLiberaFxProject> LoadAsync(Stream stream) => ProjectDocumentReader.LoadAsync(stream);
}
