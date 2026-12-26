using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #351 Vertex Animation (docs/design/vertex-animation.md): the card holds the frames of a file. Its settings and its frames change
// together, in one undoable edit; when the file cannot be read, nothing changes and the message says why.
public sealed partial class GraphWorkspaceViewModel
{
    public bool CanReadVertexAnimation(GraphNodeViewModel? node) =>
        node is not null && Nodes.Contains(node) && !IsReadOnly && !node.IsLocked && VertexAnimationCard.Is(node.Definition.Kind);

    /// <summary>Reads <paramref name="path"/> into the card, or the file that the card names again.</summary>
    /// <param name="textures">Finished textures of the model (.exr), up to two; null: those of the card.</param>
    public Task ReadVertexAnimationAsync(GraphNodeViewModel node, string? path = null, params (string Id, string Type, object Value)[] settings) =>
        ReadVertexAnimationAsync(node, path, null, settings);

    public async Task ReadVertexAnimationAsync(GraphNodeViewModel node, string? path, IReadOnlyList<string>? textures, params (string Id, string Type, object Value)[] settings)
    {
        var text = LocalizationService.Shared;
        if (!CanReadVertexAnimation(node)) throw new InvalidOperationException(text.Get("VertexAnimation.SelectCard"));
        var folder = ProjectFolder();
        var before = node.Parameters;
        var card = PointFileSnapshot(node, before);
        if (path is not null)
        {
            var stored = PointFileCard.StoredPath(PointFileCard.FullPath(path, folder), folder);
            if (stored != VertexAnimationCard.File(card)) card = VertexAnimationCard.WithFile(card, stored);
        }
        if (textures is not null)
            card = VertexAnimationCard.WithTextures(card, [.. textures.Select(texture => PointFileCard.StoredPath(PointFileCard.FullPath(texture, folder), folder))]);
        card = VertexAnimationCard.With(card, settings);
        if (VertexAnimationCard.File(card).Length == 0) throw new InvalidOperationException(text.Get("VertexAnimation.Choose"));
        var library = PreviewNativeLibrary.ResolveLibraryPath();
        var read = await Task.Run(() => VertexAnimationCard.Read(card, folder, library));
        // Somebody edited, locked or removed the card while a big file was read.
        if (!CanReadVertexAnimation(node) || !ReferenceEquals(node.Parameters, before)) throw new InvalidOperationException(text.Get("VertexAnimation.Busy"));
        ExecuteEdit(new SetNodeParametersCommand(node, before, [.. read.Parameters!], text.Get("VertexAnimation.History")));
    }

    /// <summary>The animations of the card's file, and the one it plays.</summary>
    internal (IReadOnlyList<string> Names, string? Chosen) VertexAnimationClips(GraphNodeViewModel node) =>
        VertexAnimationCard.Info(PointFileSnapshot(node, node.Parameters)) is { } info ? (info.Clips, info.Clip) : ([], null);

    /// <summary>What Node Properties says about the file: its frames, and whether it has changed since.</summary>
    public string VertexAnimationStatus(GraphNodeViewModel node)
    {
        var text = LocalizationService.Shared;
        var card = PointFileSnapshot(node, node.Parameters);
        var file = VertexAnimationCard.File(card);
        if (file.Length == 0) return text.Get("VertexAnimation.Choose");
        if (VertexAnimationCard.Info(card) is not { } info) return text.Get("VertexAnimation.NotRead");
        var lines = new List<string>
        {
            text.Get(info.Loop ? "VertexAnimation.StatusLoop" : "VertexAnimation.Status", info.Frames, info.Seconds, info.FrameRate),
            info.Pieces ? text.Get("VertexAnimation.Pieces", info.PieceCount, info.Vertices, info.Triangles) : text.Get("VertexAnimation.Vertices", info.Vertices, info.Triangles),
            text.Get("VertexAnimation.Memory", info.Size[0], info.Size[1], info.Size[2], (info.TextureBytes + 1023) / 1024)
        };
        if (info.Layout is not null)
        {
            lines.Add(text.Get("VertexAnimation.Layout", info.Layout));
            if (info.Scaled) lines.Add(text.Get("VertexAnimation.Scaled"));
            else if (info.Unsure) lines.Add(text.Get("VertexAnimation.Unsure"));
            if (info.EitherWay) lines.Add(text.Get("VertexAnimation.EitherWay"));
        }
        // #454: one swing of a sword ends as it began, too. Who wants it once finds the setting here.
        if (info.Loop && VertexAnimationCard.LoopsByItself(card)) lines.Add(text.Get("VertexAnimation.LoopHint"));
        bool? same = null;
        try { same = VertexAnimationSource.IsSame(VertexAnimationCard.Files(card, ProjectFolder()), info.Hash); }
        catch (InvalidDataException) { } // a project that is not saved has no folder to look in
        if (same is null) lines.Add(text.Get("VertexAnimation.Missing"));
        else if (same is false) lines.Add(text.Get("VertexAnimation.Changed"));
        return string.Join("\n", lines);
    }

    // The Render Output of a Model Renderer has the pin Animation while its model is a Vertex Animation. A wired pin stays, so that
    // another model for a moment does not cost the wire. No edit: opening a graph is not something to undo.
    private void ShowVertexAnimationPin()
    {
        if (Nodes.FirstOrDefault(node => node.BaseDefinition.Kind.Value == RenderGraphSchema.OutputKind) is not { } output) return;
        var shown = VertexAnimationPins.Shown(output.Parameters);
        if (VertexAnimationPins.Draws(_rootSnapshot, _graphPath) is not { } draws || draws == shown) return;
        if (!draws && Connections.Any(edge => edge.Target == output && edge.TargetPortId == VertexAnimationPins.PinId)) return;
        output.SetParametersValue(VertexAnimationPins.With(output.Parameters, draws));
    }

    // SetParameter: a changed setting takes the frames along, so that they always belong together.
    private List<NodeParameterSnapshot> WithVertexAnimation(GraphNodeViewModel node, List<NodeParameterSnapshot> parameters, string changed)
    {
        if (!VertexAnimationCard.Is(node.Definition.Kind) || !VertexAnimationCard.IsSetting(changed)) return parameters;
        var card = PointFileSnapshot(node, parameters);
        if (changed == VertexAnimationCard.FileParameter) card = VertexAnimationCard.WithFile(card, VertexAnimationCard.File(card));
        if (VertexAnimationCard.File(card).Length == 0 && VertexAnimationCard.Info(card) is null) return parameters;
        try { return [.. VertexAnimationCard.Read(card, ProjectFolder(), PreviewNativeLibrary.ResolveLibraryPath()).Parameters!]; }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or DllNotFoundException)
        {
            throw new InvalidDataException(exception.Message, exception);
        }
    }
}
