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

    /// <param name="targetPath">#184: the file being written, when known. Effect node paths are relative to the
    /// project's folder, so saving to another folder (or an unsaved project for the first time) rewrites them.</param>
    public async Task<SavedLiberaFxProject> SaveAsync(Stream stream, GraphWorkspaceViewModel workspace, string? targetPath = null)
    {
        ArgumentNullException.ThrowIfNull(stream);
        ArgumentNullException.ThrowIfNull(workspace);

        // #141: a saved asset always has an identity; the packages exported from it carry the same one.
        workspace.AssetId ??= Guid.NewGuid();
        // #184: an Effect node saves only its reference and its interface; its content stays in its own file.
        var snapshot = EffectNodeAssets.StripCopies(workspace.CreateSnapshot());
        var history = workspace.History.CreateSnapshot(forSaving: true);
        if (targetPath is not null)
        {
            // The history too (#353): a project whose graph is not its history's current state is refused when it opens.
            var from = workspace.ProjectFilePath;
            snapshot = EffectNodeAssets.RebaseLinks(snapshot, from, targetPath);
            history = history.Rewrite(state => EffectNodeAssets.RebaseLinks(state, from, targetPath));
        }
        GraphValidator.ValidateDocument(snapshot);
        if (snapshot.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
        var document = new LiberaFxProjectDocument
        {
            FormatVersion = CurrentFormatVersion,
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
            FixedStepRate = snapshot.FixedStepRate,
            FixedStepMaxSteps = snapshot.FixedStepMaxSteps,
            FixedSeed = snapshot.FixedSeed,
            GameTags = snapshot.GameTags?.ToList(),
            CurveLut = snapshot.CurveLut,
            PreviewRange = snapshot.PreviewRange,
            PreviewMotion = snapshot.PreviewMotion,
            History = history,
            ResourceIdentities = snapshot.ResourceIdentities,
            TargetEngines = snapshot.TargetEngines?.ToList(),
            AssetId = snapshot.AssetId,
            SortGroups = snapshot.SortGroups?.ToList(),
            LodLevels = DrawLevels.Normalize(snapshot.LodLevels),
            RenderView = RenderViews.Normalize(snapshot.RenderView),
            Dependencies = ProjectDependencyCollector.Collect(snapshot, history.Entries.Select(e => e.State),
                workspace.SavedDependencies)
        };

        await JsonSerializer.SerializeAsync(stream, document, SerializerOptions);
        return new SavedLiberaFxProject(snapshot, history);
    }

    public Task<LoadedLiberaFxProject> LoadAsync(Stream stream) => ProjectDocumentReader.LoadAsync(stream);
}
