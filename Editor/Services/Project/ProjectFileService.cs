using System.Runtime.InteropServices;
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
        Converters = { new JsonStringEnumConverter() }
    };

    /// <param name="targetPath">#184: the file being written, when known. Effect node paths are relative to the
    /// project's folder, so saving to another folder (or an unsaved project for the first time) rewrites them.</param>
    /// <param name="withHistory">#466: false leaves the undo history out, also where the settings save it.</param>
    public async Task<SavedLiberaFxProject> SaveAsync(Stream stream, GraphWorkspaceViewModel workspace, string? targetPath = null, bool withHistory = true)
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
            if (!EffectNodeAssets.SameFolder(from, targetPath))
                history = history.Rewrite(state => EffectNodeAssets.RebaseLinks(state, from, targetPath), EffectNodeSchema.ParameterId);
        }
        GraphValidator.ValidateDocument(snapshot);
        if (snapshot.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
        var written = withHistory && UndoHistoryPreferences.EffectiveMaximumSavedEntries != UndoHistoryPreferences.SaveNone;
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
            Seed = snapshot.Seed,
            GameTags = snapshot.GameTags?.ToList(),
            CurveLut = snapshot.CurveLut,
            PreviewRange = snapshot.PreviewRange,
            PreviewMotion = snapshot.PreviewMotion,
            History = written ? history.Pack() : null,
            ResourceIdentities = snapshot.ResourceIdentities,
            TargetEngines = snapshot.TargetEngines?.ToList(),
            AssetId = snapshot.AssetId,
            SortGroups = snapshot.SortGroups?.ToList(),
            LodLevels = DrawLevels.Normalize(snapshot.LodLevels),
            RenderView = RenderViews.Normalize(snapshot.RenderView),
            Dependencies = ProjectDependencyCollector.Collect(snapshot, workspace.SavedDependencies)
        };

        await stream.WriteAsync(Lines(JsonSerializer.SerializeToUtf8Bytes(document, SerializerOptions)));
        return new SavedLiberaFxProject(snapshot, history) { HistoryWritten = written };
    }

    /// <summary>#417: the document without indentation, but with a line for each property, node, wire and history entry: small, and a
    /// version control system still sees which node changed.</summary>
    internal static byte[] Lines(byte[] json)
    {
        using var document = JsonDocument.Parse(json);
        using var lines = new MemoryStream(json.Length + json.Length / 64);
        Write(document.RootElement, 0);
        lines.WriteByte((byte)'\n');
        return lines.ToArray();

        void Write(JsonElement element, int level)
        {
            var members = element.ValueKind == JsonValueKind.Object ? level < 2 : element.ValueKind == JsonValueKind.Array && level is 1 or 2;
            if (!members || level == 1 && element.ValueKind == JsonValueKind.Object && !element.TryGetProperty("Entries", out _))
            {
                lines.Write(JsonMarshal.GetRawUtf8Value(element));
                return;
            }
            var isObject = element.ValueKind == JsonValueKind.Object;
            var first = true;
            lines.WriteByte((byte)(isObject ? '{' : '['));
            if (isObject)
                foreach (var property in element.EnumerateObject())
                {
                    Next();
                    lines.WriteByte((byte)'"');
                    lines.Write(JsonMarshal.GetRawUtf8PropertyName(property));
                    lines.Write("\":"u8);
                    Write(property.Value, level + 1);
                }
            else
                foreach (var item in element.EnumerateArray())
                {
                    Next();
                    lines.Write(JsonMarshal.GetRawUtf8Value(item));
                }
            if (!first) lines.WriteByte((byte)'\n');
            lines.WriteByte((byte)(isObject ? '}' : ']'));

            void Next()
            {
                if (!first) lines.WriteByte((byte)',');
                first = false;
                lines.WriteByte((byte)'\n');
            }
        }
    }

    public Task<LoadedLiberaFxProject> LoadAsync(Stream stream) => ProjectDocumentReader.LoadAsync(stream);
}
