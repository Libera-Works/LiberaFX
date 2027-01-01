using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Conversion;
using LiberaFx.Models;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Project;

/// <summary>Copied nodes as a text: a line with the version of the graph, then the graph. Nodes from an earlier version are converted (#564).</summary>
public static class GraphClipboard
{
    private const string Prefix = "LIBERA-FX-GRAPH-";
    private const int MaximumLength = 1_000_000;

    public static string Write(GraphSnapshot nodes) => Write(nodes, FormatVersions.Project);

    internal static string Write(GraphSnapshot nodes, int version) =>
        Prefix + version.ToString(CultureInfo.InvariantCulture) + "\n" + JsonSerializer.Serialize(nodes);

    /// <summary>The copied nodes, or null when the text is something else.</summary>
    /// <param name="text">The clipboard.</param>
    /// <param name="toCheck">What the author should look at after a conversion.</param>
    /// <exception cref="InvalidDataException">From a newer version, or a node that cannot be converted: nothing is pasted then.</exception>
    public static GraphSnapshot? Read(string? text, out IReadOnlyList<ConversionNote> toCheck)
    {
        toCheck = [];
        if (text is null || text.Length > MaximumLength || !text.StartsWith(Prefix, StringComparison.Ordinal)) return null;
        var end = text.IndexOf('\n');
        if (end < 0 || !int.TryParse(text.AsSpan(Prefix.Length, end - Prefix.Length), NumberStyles.None, CultureInfo.InvariantCulture, out var version)) return null;
        var json = text[(end + 1)..];
        if (FileConversion.Chain.HasSteps || version != FileConversion.Chain.CurrentVersion)
        {
            if (JsonNode.Parse(json, null, new() { MaxDepth = 256 }) is not JsonObject graph) throw Empty();
            var result = FileConversion.Chain.ConvertGraph(graph, version);
            if (result.Notes.FirstOrDefault(note => note.Kind == ConversionNoteKind.CouldNotConvert) is { } failure)
                throw new InvalidDataException($"{failure.Path}: {failure.Text}");
            toCheck = result.Notes.Where(note => note.Kind == ConversionNoteKind.PleaseCheck).ToArray();
            if (result.Changed) json = graph.ToJsonString(new() { MaxDepth = 256 });
        }
        var nodes = JsonSerializer.Deserialize<GraphSnapshot>(json) ?? throw Empty();
        GpuParticleCards.Refuse(nodes);
        return nodes;
    }

    private static InvalidDataException Empty() => new(LocalizationService.Shared.Get("Editor.ClipboardEmpty"));
}
