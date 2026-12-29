using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Project;

/// <summary>#395: the one writer of projects and modules: JSON with the code of the effect as text (docs/design/effect-ir.md). The same graph always gives the same bytes.</summary>
public static class ProjectDocumentWriter
{
    private static readonly JsonSerializerOptions Options = new() { Converters = { new JsonStringEnumConverter() }, DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };

    /// <param name="graph">With the names of its lines (<see cref="GraphSnapshot.Lines"/>), when it was opened from a file.</param>
    /// <param name="history">As it is saved (<see cref="UndoRedoHistorySnapshot.Pack"/>), or null.</param>
    /// <param name="dependencies">What the project needs besides itself.</param>
    /// <param name="lines">The names of the lines in the file, for the next save.</param>
    /// <exception cref="InvalidDataException">The text cannot say this graph. The message names the node.</exception>
    public static byte[] Project(GraphSnapshot graph, UndoRedoHistorySnapshot? history, ProjectDependencies? dependencies, out EffectLines lines)
    {
        var file = EffectPrinter.Print(graph, null, out var read);
        lines = read.Lines!;
        file.Dependencies = dependencies is null ? null : JsonSerializer.SerializeToNode(dependencies, Options);
        file.History = history is null ? null : JsonSerializer.SerializeToNode(history, Options);
        return Encoding.UTF8.GetBytes(file.Write());
    }

    public static byte[] Module(GroupAsset asset)
    {
        var file = EffectPrinter.Print(asset.Graph with { AssetId = asset.Id });
        file.Module = new JsonObject { ["name"] = asset.Name, ["revision"] = asset.Revision, ["locked"] = asset.Locked };
        return Encoding.UTF8.GetBytes(file.Write());
    }
}
