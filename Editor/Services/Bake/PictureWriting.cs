using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Bake;

/// <summary>What was written last from a card. It stays with the card, so that the pictures can be written again (#425).</summary>
/// <param name="Card">The card it was written from. A copy of the card has another id: it must not replace the pictures of the first.</param>
/// <param name="Folder">Relative to the project's folder where that is possible.</param>
public sealed record PictureCardSettings(Guid Card, string Folder, FluidPictureView? View, PictureSequenceSettings Settings)
{
    public const string ParameterId = "editor.pictures";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web)
        { Converters = { new JsonStringEnumConverter(JsonNamingPolicy.CamelCase, allowIntegerValues: false) } };

    public static PictureCardSettings? Read(GraphNodeSnapshot node)
    {
        if (node.Parameters?.FirstOrDefault(item => item.Id == ParameterId)?.Value is not { ValueKind: JsonValueKind.String } value) return null;
        try { return JsonSerializer.Deserialize<PictureCardSettings>(value.GetString()!, Json) is { Settings: not null, Folder: not null } read ? read : null; }
        catch (JsonException) { return null; }
    }

    public NodeParameterSnapshot Parameter() => new(ParameterId, "string", JsonSerializer.SerializeToElement(JsonSerializer.Serialize(this, Json)));

    public string FullFolder(string? project) => Path.IsPathFullyQualified(Folder) || project is null ? Folder : Path.GetFullPath(Path.Combine(project, Folder));

    public static string StoredFolder(string folder, string? project) =>
        project is not null && Path.GetRelativePath(project, folder) is var inside && !Path.IsPathFullyQualified(inside) && !inside.StartsWith("..", StringComparison.Ordinal)
            ? inside.Replace('\\', '/') : folder;
}

public sealed record PictureWriteRequest(Guid Node, PictureSequenceSettings Settings, string Folder, bool Replace = false, FluidPictureView? View = null);

/// <param name="MovedToOrigin">See <see cref="FluidPictureResult"/>.</param>
/// <param name="WiredInputs">Inputs of the texture are wired in the effect; the pictures have the values on the card.</param>
/// <param name="NoAlpha">See <see cref="ProceduralPictureResult"/>.</param>
/// <param name="CutValues">See <see cref="ProceduralPictureResult"/>.</param>
/// <param name="Imported">The sheet as an asset of the connected engine whose project it was written into (#450).</param>
/// <param name="ImportError">Why that engine did not import it.</param>
public sealed record PictureWriteResult(PictureSequenceResult Pictures, bool MovedToOrigin = false, bool WiredInputs = false, bool NoAlpha = false, bool CutValues = false,
    ImportedPicture? Imported = null, string? ImportError = null);

/// <summary>What can be written as pictures that follow each other: a fluid (#400) or a Procedural Texture (#425).</summary>
public static class PictureWriting
{
    public static bool IsTexture(GraphNodeKind kind) => ProceduralResourceSchema.Name(kind) == "ProceduralTexture";
    public static bool Supports(GraphNodeKind kind) => IsTexture(kind) || GpuParticleEditorService.IsFluid(kind);

    /// <summary>The node, or why it can not be written.</summary>
    public static GraphNodeSnapshot Find(GraphSnapshot root, Guid node)
    {
        var (found, _) = Search(root, node) ?? throw new ArgumentException("The effect has no such node.");
        return Supports(found.Kind) ? found : throw new ArgumentException("Pictures are written from a Fluid 2D, a Fluid 3D or a Procedural Texture.");
    }

    /// <summary>The settings of the last time, or those to start with.</summary>
    public static PictureSequenceSettings Settings(GraphNodeSnapshot node) =>
        PictureCardSettings.Read(node) is { } last ? last.Card == node.Id ? last.Settings : last.Settings with { Name = node.Name }
            : (IsTexture(node.Kind) ? ProceduralPictures.Start : new()) with { Name = node.Name };

    /// <summary>The pictures can be written again as they were: this card wrote them, not the one it is a copy of.</summary>
    public static bool CanRepeat(GraphNodeSnapshot node) => PictureCardSettings.Read(node) is { } last && last.Card == node.Id;

    public static async Task<PictureWriteResult> WriteAsync(GraphSnapshot effect, PictureWriteRequest request, PreviewAssetStore engine,
        Guid? clientId = null, IProgress<double>? progress = null, CancellationToken cancellation = default)
    {
        var result = await DrawAsync(effect, request, engine, clientId, progress, cancellation);
        // A sheet is played by a sprite, so the engine needs it now. Single files are for other programs: engines find them by themselves.
        if (result.Pictures.Description is not { Output: PictureOutput.Sheet, Alpha: PictureAlpha.Straight }) return result;
        try { return result with { Imported = await engine.ImportAsync(result.Pictures.Files.Single(), CancellationToken.None) }; }
        catch (TimeoutException) { return result with { ImportError = "The engine did not answer." }; }
        // The pictures are written: an engine that can not import them does not undo that.
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or IOException or KeyNotFoundException)
        { return result with { ImportError = ex.Message }; }
    }

    private static async Task<PictureWriteResult> DrawAsync(GraphSnapshot effect, PictureWriteRequest request, PreviewAssetStore engine,
        Guid? clientId, IProgress<double>? progress, CancellationToken cancellation)
    {
        var node = Find(effect, request.Node);
        if (!IsTexture(node.Kind))
        {
            var fluid = await FluidPictures.WriteAsync(effect, new(request.Node, request.Settings, request.Folder, request.Replace, request.View), engine, clientId, progress, cancellation);
            return new(fluid.Pictures, fluid.MovedToOrigin);
        }
        var texture = await Task.Run(() => ProceduralPictures.Write(node, request.Settings, request.Folder, request.Replace, progress, cancellation), cancellation);
        return new(texture.Pictures, WiredInputs: HasWiredInputs(effect, request.Node), NoAlpha: texture.NoAlpha, CutValues: texture.CutValues);
    }

    public static bool HasWiredInputs(GraphSnapshot root, Guid node) => Search(root, node) is { } found &&
        found.Graph.Connections.Any(edge => edge.TargetNodeId == node && edge.TargetPortId?.StartsWith("stage_", StringComparison.Ordinal) == true);

    private static (GraphNodeSnapshot Node, GraphSnapshot Graph)? Search(GraphSnapshot graph, Guid id)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Id == id) return (node, graph);
            if (node.ChildGraph is { } child && Search(child, id) is { } found) return found;
        }
        return null;
    }
}
