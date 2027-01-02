using System.Text;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Ir;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

namespace LiberaFx.Converter;

/// <summary>Every program of an effect as Pyxis (docs/design/foundation-2.md, P1), for one engine: a line for each instruction, with the line of Carina that it comes from.</summary>
public static partial class PyxisText
{
    /// <param name="engine">Null: the first one of the project.</param>
    public static async Task<string> OfFileAsync(string path, string? engine = null)
    {
        var (graph, project, target) = await ReadAsync(path, engine).ConfigureAwait(false);
        return Of(graph, project, target);
    }

    private static async Task<(GraphSnapshot Graph, GraphSnapshot Authored, EngineDefinition Engine)> ReadAsync(string path, string? engine)
    {
        await using var stream = File.OpenRead(path);
        var project = (await ProjectDocumentReader.LoadAsync(stream, withHistory: false).ConfigureAwait(false)).Graph;
        var graph = new GroupCompilationResolver([]).Resolve(project, path) with
        {
            ResourceIdentities = project.ResourceIdentities, TargetEngines = project.TargetEngines, SortGroups = project.SortGroups, LodLevels = project.LodLevels, AssetId = project.AssetId
        };
        engine ??= EngineTargets.Effective(graph)[0];
        return (graph, project, EngineTargets.Definitions.FirstOrDefault(item => item.Id.Equals(engine, StringComparison.OrdinalIgnoreCase)) ?? EngineTargets.Require(engine));
    }

    /// <param name="graph">As the package compiler takes it.</param>
    /// <param name="authored">As the file has it, with the names of its lines.</param>
    public static string Of(GraphSnapshot graph, GraphSnapshot authored, EngineDefinition engine)
    {
        var lines = Lines(authored);
        var programs = new List<IrListed>();
        var before = IrListing.Listener;
        IrListing.Listener = programs.Add;
        try { EnginePackageExport.CompileFor(graph, engine); }
        finally { IrListing.Listener = before; }

        var text = new StringBuilder();
        var written = new HashSet<string>(StringComparer.Ordinal);
        foreach (var program in programs)
        {
            var body = IrText.Write(program.Program, program.Names, node => Find(node, lines));
            // The same program is written for several places of a package, and again where the compiler only looks at it.
            var name = program.Name.Length > 0 ? Known(program.Name, lines) : GraphOf(program.Program, lines);
            var head = $"{program.Target} {name}".TrimEnd() + $": {program.Program.Instructions.Count} instructions";
            if (program.Program.Instructions.Count == 0 || !written.Add(head + body)) continue;
            text.Append(text.Length > 0 ? "\n" : "").Append(head).Append('\n').Append(body);
        }
        return text.ToString();
    }

    private static Dictionary<string, string> Lines(GraphSnapshot authored)
    {
        var lines = new Dictionary<string, string>(StringComparer.Ordinal);
        Name(authored, "", authored.Lines?.Names ?? new Dictionary<Guid, string>(), lines);
        // #648: a line of a content stands behind its card.
        var owners = new Dictionary<Guid, Cpu.NodeContent.Owner>();
        Cpu.NodeContent.Expand(authored, owners);
        foreach (var (id, owner) in owners) lines.TryAdd(id.ToString("D"), $"{lines[owner.Card.ToString("D")]}/{owner.Line}");
        return lines;
    }

    private static void Name(GraphSnapshot graph, string path, IReadOnlyDictionary<Guid, string> names, Dictionary<string, string> lines)
    {
        foreach (var node in graph.Nodes)
        {
            var line = path + (names.GetValueOrDefault(node.Id) ?? node.Name);
            lines.TryAdd(node.Id.ToString("D"), line);
            if (node.ChildGraph is { } child) Name(child, line + "/", names, lines);
        }
    }

    /// <summary>The graph that most of the nodes stand in.</summary>
    private static string GraphOf(IrProgram program, Dictionary<string, string> lines) => program.Instructions.Select(item => item.Node).Distinct()
        .Select(node => lines.GetValueOrDefault(node.Id)).OfType<string>().Select(line => line.Contains('/') ? line[..line.LastIndexOf('/')] : EffectFile.Main)
        .GroupBy(path => path).OrderByDescending(group => group.Count()).ThenBy(group => group.Key, StringComparer.Ordinal).FirstOrDefault()?.Key ?? "";

    // A node that the converter made has no line. Its id leads to nothing for a reader, so it says only that.
    private static string Find(IrNode node, Dictionary<string, string> lines) =>
        lines.TryGetValue(node.Id, out var line) ? line : node.FromStep ? $"({node.Id})" : $"({Known(node.Id, lines)})";

    /// <summary>An id of several parts, with the names of those that have a line.</summary>
    private static string Known(string id, Dictionary<string, string> lines) =>
        Id().Replace(id, match => lines.TryGetValue(Guid.Parse(match.Value).ToString("D"), out var line) ? line : match.Value[..8]);

    [GeneratedRegex("[0-9a-fA-F]{8}-?([0-9a-fA-F]{4}-?){3}[0-9a-fA-F]{12}")]
    private static partial Regex Id();
}
