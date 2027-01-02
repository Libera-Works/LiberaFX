using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #648, step 8a, first part: a node pack has node definition files of its own, in its folder "nodes". Such a node is the same as a standard node with the same file, it goes with its
/// pack, and a file that cannot be used is named with its pack.
/// </summary>
internal static class PackNodeFileTests
{
    private const string PackFile = "liberafx-node-pack.json";
    private static int _count;
    private static string _root = "";

    public static void Run()
    {
        _root = Directory.CreateTempSubdirectory("liberafx-pack-nodes-").FullName;
        try
        {
            PackOfToday();
            SameAsAStandardNode();
            GoesWithThePack();
            InsideAnother();
            TheCommandLine();
            Twice();
            Mistakes();
            TheArchive();
            ThePages();
        }
        finally
        {
            ProjectNodePacks.Use([], null);
            Directory.Delete(_root, recursive: true);
        }
        Console.WriteLine("PASS nodes in the folder of a pack");
    }

    // ---- A project with one pack

    private sealed record Project(string Pack, string Nodes, string Folder, string Settings)
    {
        /// <summary>A definition like the one of the test node Mix, with this name. <paramref name="change"/> may spoil it.</summary>
        public string Write(string kind, Guid? id = null, Action<JsonObject>? change = null, string? file = null, string? folder = null, string? space = null)
        {
            var node = JsonNode.Parse(File.ReadAllText(Path.Combine(NodeContentTests.Nodes, "Mix.json")))!.AsObject();
            (node["typeId"], node["namespace"], node["kind"], node["name"]) = ((id ?? Guid.NewGuid()).ToString("D"), space ?? Pack, kind, kind);
            change?.Invoke(node);
            var path = Path.Combine(Directory.CreateDirectory(folder ?? Path.Combine(Folder, "nodes")).FullName, (file ?? kind) + ".json");
            File.WriteAllText(path, node.ToJsonString());
            return path;
        }

        public void Save(params string[] off) => ProjectSettingsFile.Save(Settings, ProjectSettings.Empty with { Owner = "studio", NodePacksOff = off.Length == 0 ? null : off });
    }

    /// <summary>A project of its own each time: a node that was registered once stays as it was until the program ends.</summary>
    private static Project Made(string more = "")
    {
        var name = $"parts{++_count}";
        var nodes = Path.Combine(_root, name, "nodes");
        var project = new Project($"studio.nodes.{name}", nodes, Directory.CreateDirectory(Path.Combine(nodes, "parts")).FullName, Path.Combine(_root, name, "project.lfxsettings"));
        File.WriteAllText(Path.Combine(project.Folder, PackFile), $$"""{ "schemaVersion": 1, "id": "{{project.Pack}}", "version": "1.0.0"{{more}} }""");
        project.Save();
        return project;
    }

    /// <summary>The nodes of the packs, as the editor and the converter load them after the definitions of the node folder.</summary>
    private static IReadOnlyList<GraphNodeDefinition> Load(Project project, out IReadOnlyList<string> problems, bool all = false)
    {
        var written = GraphNodeDefinition.LoadDirectory(project.Nodes, out var warnings);
        Require(warnings.Count == 0, string.Join("\n", warnings));
        ProjectNodePacks.Use([project.Nodes], "studio");
        Require(ProjectNodePacks.Found is [{ Error: null }], "The pack is refused: " + ProjectNodePacks.Found.SingleOrDefault()?.Error);
        var made = PackNodes.Load(written, out problems);
        return all ? [.. written, .. made] : made;
    }

    private static GraphNodeDefinition One(Project project)
    {
        var loaded = Load(project, out var problems);
        Require(problems.Count == 0 && loaded.Count == 1, $"One node is in the pack, {loaded.Count} came: {string.Join("\n", problems)}");
        return loaded[0];
    }

    // ---- The tests

    /// <summary>A pack without node files is read as before: its hash is that of its file, and other files in its folder are nobody's nodes.</summary>
    private static void PackOfToday()
    {
        var project = Made(""", "operators": [{ "id": "Pulse", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "graph": "sin(time)" }]""");
        File.WriteAllText(Path.Combine(project.Folder, "Parts.deps.json"), "{ \"libraries\": {} }");
        Require(One(project).QualifiedName == project.Pack + ".Pulse", "The node of a formula.");
        Require(ProjectNodePacks.Found[0].Pack!.ContentHash == Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(Path.Combine(project.Folder, PackFile)))), "A pack of today has another content.");
    }

    /// <summary>
    /// The proof that both ways are one: the same definition as a node of the pack and as one of LIBERA FX gives the same instructions. The second is the first with the namespace and the
    /// kind of a standard node, as nothing else tells them apart. No standard node has the file of a test.
    /// </summary>
    private static void SameAsAStandardNode()
    {
        var project = Made();
        project.Write("Mix");
        var own = One(project);
        Require(own.Content is not null && own.SourceFile == Path.Combine(project.Folder, "nodes", "Mix.json"), "The node has its content and its file.");
        var standard = GraphNodeDefinition.RegisterProject(own with { Namespace = "LiberaFx", TypeName = "PackTwin", Kind = new("PackTwin"), TypeId = Guid.NewGuid(), NodePack = null, SourceFile = null });
        foreach (var place in NodeContentTests.Places)
        {
            IReadOnlyList<string> Said(GraphNodeDefinition node) => Instructions(NodeContentTests.Host(place,
                ["src = vector3(NUMBER, 1, 0)", $"first = {node.QualifiedName}(a: src, b: NUMBER, part: 0.25)", $"final = {node.QualifiedName}(a: first, b: src)"],
                new Dictionary<string, Guid> { ["src"] = NodeContentTests.Given("src"), ["first"] = NodeContentTests.Given("first"), ["final"] = NodeContentTests.Given("final") }));
            var (pack, tool) = (Said(own), Said(standard));
            // B - A, and what is made of it with the part: at least two calculations of each card, without its numbers. One that lost its card is not among them.
            foreach (var card in new[] { "first:", "final:" })
            {
                var count = pack.Count(line => line.Contains(card, StringComparison.Ordinal) && !line.EndsWith("()", StringComparison.Ordinal));
                Require(count >= 2, $"{place}: {count} calculations are of the card {card}\n{string.Join("\n", pack)}");
            }
            Require(pack.SequenceEqual(tool), $"{place}: the node of the pack gives other instructions than the same one as a standard node:\n{string.Join("\n", pack.Except(tool).Take(5))}\n  and\n{string.Join("\n", tool.Except(pack).Take(5))}");
        }
    }

    /// <summary>Each instruction of every program with its operation, its operands (by what they are) and its owner, in the order of the letters: an id has the name of the node in it.</summary>
    private static IReadOnlyList<string> Instructions(GraphSnapshot graph)
    {
        var owners = new Dictionary<Guid, NodeContent.Owner>();
        NodeContent.Expand(graph, owners);
        var cards = new[] { "src", "first", "final" }.ToDictionary(NodeContentTests.Given);
        var authored = NodeContentTests.Everything(graph).SelectMany(item => item.Nodes).Select(node => node.Id).ToHashSet();
        string Owner(IrNode node) => Regex.Replace(node.ToString(), "[0-9a-fA-F]{8}-?([0-9a-fA-F]{4}-?){3}[0-9a-fA-F]{12}", found => Guid.Parse(found.Value) is var id && owners.TryGetValue(id, out var line)
            ? $"{cards.GetValueOrDefault(line.Card)}:{line.Line}" : cards.TryGetValue(id, out var card) ? card : authored.Contains(id) ? found.Value : "?") + // "?": a step made it from the id of a line
            // The Spawn and Update of GPU particles name the stage as the node, and the card beside it.
            string.Concat(node.Cards.Select(card => card.Length == 0 ? " no card" : $" {cards.GetValueOrDefault(Guid.Parse(card), card)}: the card"));
        var said = new List<string>();
        foreach (var program in ContentFoldTests.Compiled(graph).All.Select(item => item.After))
        {
            var names = new Dictionary<int, string>();
            foreach (var item in program.Instructions)
            {
                var text = $"{item.Operation.Op} {item.Type} {(item.Is(IrFlags.Constant) ? string.Join(",", item.Words ?? []) : "")} ({string.Join("; ", item.Inputs.Select(input => $"{names[input.Value.Id]}.{input.Lane}"))})";
                names[item.Id] = Convert.ToHexString(SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(text)))[..12];
                said.Add($"{string.Join("+", item.SharedBy.Prepend(item.Node).Select(Owner).Order(StringComparer.Ordinal))} {text}");
            }
        }
        said.Sort(StringComparer.Ordinal);
        return said;
    }

    /// <summary>In the editor: offered with the pack, gone without it, and a graph that has the node says which pack is off. A changed file is a change of the pack.</summary>
    private static void GoesWithThePack()
    {
        var project = Made();
        var file = project.Write("Mix");
        var profiles = new TeamProfilesService(Path.Combine(_root, "profiles.json"));
        Require(profiles.Save(profiles.Active.Id, "Pack nodes", "", project.Nodes) && profiles.SetProjectSettingsFile(profiles.Active.Id, project.Settings), profiles.Status);
        using var catalog = new NodeDefinitionCatalog(profiles);
        GraphNodeDefinition? Offered() => catalog.AvailableDefinitions.SingleOrDefault(item => item.QualifiedName == project.Pack + ".Mix");
        var node = Offered() ?? throw new InvalidOperationException("The editor does not offer the node of the pack. " + catalog.Warnings);
        Require(PackNodes.PackOf(node) == project.Pack && catalog.Warnings.Length == 0, "The node is the pack's: " + catalog.Warnings);
        foreach (var place in new[] { NodePlace.Effect, NodePlace.CpuUpdate, NodePlace.CpuRender, NodePlace.GpuRender })
            Require(NodeAvailability.IsUsable(node, place), $"Not usable in {place}: {PackNodes.CpuProblem(node)}");

        var effect = Effect(node);
        SpawnableGroupPackage.Compile(effect);
        Require(profiles.SaveNodePack(profiles.Active.Id, project.Pack, false), profiles.Status);
        catalog.Refresh();
        Require(Offered() is null && !NodeAvailability.IsUsable(node, NodePlace.Effect) && !NodeAvailability.IsUsable(node, NodePlace.GpuRender), "The node is there without its pack.");
        var said = Refusal(() => SpawnableGroupPackage.Compile(effect));
        Require(said.Contains(project.Pack, StringComparison.Ordinal) && said.Contains("switched off", StringComparison.Ordinal), "An open effect with a node of a pack that is off: " + said);
        // Also with a wrong wire on the card: the pack comes first.
        var wide = GraphNodeDefinition.Find(GraphNodeKind.FloatX3)!;
        var source = new GraphNodeSnapshot(Guid.NewGuid(), wide.Kind, "Wide", 0, 0, wide.PortType, wide.PortCategory);
        var taker = new GraphNodeSnapshot(Guid.NewGuid(), node.Kind, "Card", 0, 0, node.PortType, node.PortCategory);
        var wired = new GraphSnapshot([source, taker], [new(source.Id, taker.Id, "part", wide.OutputPorts?.FirstOrDefault()?.Id)]);
        Says(Refusal(() => NodeContent.Expand(wired)), "'Card'", project.Pack, "switched off");
        Says(Refusal(() => SpawnableGroupPackage.Compile(wired)), "\"Card\"", project.Pack, "switched off");
        Require(profiles.SaveNodePack(profiles.Active.Id, project.Pack, true), profiles.Status);
        catalog.Refresh();
        Require(Offered() is not null, "The node comes back with its pack.");
        Says(Refusal(() => NodeContent.Expand(wired)), "input part", "FloatX3");
        SpawnableGroupPackage.Compile(effect);

        var changed = 0;
        catalog.PacksChanged += (_, _) => changed++;
        catalog.Refresh();
        Require(changed == 0, "Nothing changed.");
        File.AppendAllText(file, "\n");
        catalog.Refresh();
        Require(changed == 1, "A changed node file is not seen as a change of its pack.");
    }

    /// <summary>A node in the project's own folder whose content uses the pack's Mix in line 5, without its part.</summary>
    private static string Wrapped(Project project) => project.Write("Wrap", folder: project.Nodes, space: "Around." + Path.GetFileName(Path.GetDirectoryName(project.Nodes)!), change: node =>
        node["content"] = new JsonArray("A    : input Any", "B    : input Any", "Part : input Scalar", "", $"half = {project.Pack}.Mix(a: A, b: B)", "output Value = half * Part"));

    /// <summary>
    /// The card is of a node that stays, and its content uses one of the pack. In one session, as in the editor: off and on again, off at the start and then on, and a change in the
    /// file of the inner node.
    /// </summary>
    private static void InsideAnother()
    {
        foreach (var on in new[] { true, false })
        {
            var project = Made();
            var file = project.Write("Mix");
            Wrapped(project);
            if (!on) project.Save(project.Pack);
            var profiles = new TeamProfilesService(Path.Combine(_root, $"inside{on}.json"));
            Require(profiles.Save(profiles.Active.Id, "Pack nodes", "", project.Nodes) && profiles.SetProjectSettingsFile(profiles.Active.Id, project.Settings), profiles.Status);
            using var catalog = new NodeDefinitionCatalog(profiles);
            var effect = Effect(catalog.AvailableDefinitions.Single(item => item.TypeName == "Wrap"));
            void Switch(bool use) { Require(profiles.SaveNodePack(profiles.Active.Id, project.Pack, use), profiles.Status); catalog.Refresh(); }
            void Refused() => Says(Refusal(() => SpawnableGroupPackage.Compile(effect)), "Wrap, line 5 of its content", project.Pack, "switched off in the project settings");

            if (!on) { Refused(); Switch(true); }
            var before = NodeContentTests.Package(effect);
            Switch(false);
            Refused();
            Switch(true);
            Require(NodeContentTests.Package(effect).AsSpan().SequenceEqual(before), "With the pack again the package is another one.");

            // A definition that was loaded stays as it is until the program ends, for a card of the node and inside a content alike. The editor names the file and says to start again.
            File.WriteAllText(file, File.ReadAllText(file).Replace("\"defaultValue\":0.5", "\"defaultValue\":0.75", StringComparison.Ordinal));
            Require(File.ReadAllText(file).Contains("0.75", StringComparison.Ordinal), "The file has another default.");
            catalog.Refresh();
            Says(catalog.Warnings, file, "restart");
            Require(NodeContentTests.Package(effect).AsSpan().SequenceEqual(before), "The content has another default than a card of the same node.");
        }
    }

    /// <summary>The converter takes the node with --nodes, and names the pack where it is missing or off.</summary>
    private static void TheCommandLine()
    {
        var project = Made();
        project.Write("Mix");
        var input = Directory.CreateDirectory(Path.Combine(_root, "effects")).FullName;
        void Save(GraphSnapshot graph)
        {
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(graph);
            using var saved = new MemoryStream();
            new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
            File.WriteAllBytes(Path.Combine(input, "Own.lfxproj"), saved.ToArray());
        }
        Save(Effect(One(project)));
        string Converted(int exit, params string[] more)
        {
            var output = Path.Combine(_root, $"out{++_count}");
            var start = new ProcessStartInfo(TestEnvironment.ConverterExecutable(), ["batch", input, output, .. more])
                { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
            using var process = Process.Start(start)!;
            var printed = process.StandardOutput.ReadToEndAsync();
            var errors = process.StandardError.ReadToEnd();
            process.WaitForExit();
            var written = Directory.Exists(output) ? Directory.GetFiles(output, "*", SearchOption.AllDirectories).Length : 0;
            Require(process.ExitCode == exit && written > 0 == (exit == 0), $"{string.Join(' ', more)}: exit {process.ExitCode}, {written} files: {errors}{printed.Result}");
            return errors + printed.Result;
        }
        string[] all = ["--nodes", project.Nodes, "--project", project.Settings];
        Converted(0, all);
        var missing = Converted(1, "--project", project.Settings);
        Require(missing.Contains($"'{project.Pack}', which is not installed", StringComparison.Ordinal), "The pack is missing: " + missing);
        project.Save(project.Pack);
        var off = Converted(1, all);
        Require(off.Contains($"'{project.Pack}', which is switched off", StringComparison.Ordinal), "The pack is off: " + off);
        // A content of the project that uses the node says it at its card.
        project.Save();
        Wrapped(project);
        input = Directory.CreateDirectory(Path.Combine(_root, "wrapped")).FullName;
        Save(Effect(Load(project, out _, all: true).Single(item => item.TypeName == "Wrap")));
        Converted(0, all);
        project.Save(project.Pack);
        Says(Converted(1, all), "Wrap, line 5 of its content", project.Pack, "switched off in the project settings");

        project.Save();
        var wrong = project.Write("Broken", change: node => node["contnet"] = 1);
        var refused = Converted(1, all);
        Require(refused.Contains(wrong, StringComparison.Ordinal) && refused.Contains(project.Pack, StringComparison.Ordinal) && refused.Contains("contnet", StringComparison.Ordinal), "A file with a mistake: " + refused);
    }

    /// <summary>One name or one id twice: nobody could say which is meant. The message has both files, or says that the other is LIBERA FX's.</summary>
    private static void Twice()
    {
        var id = Guid.NewGuid();
        // In the pack: the whole pack is refused, as with its operators.
        foreach (var sameName in new[] { true, false })
        {
            var project = Made();
            var (first, second) = (project.Write("Mix", sameName ? null : id, file: "First"), project.Write(sameName ? "Mix" : "Other", sameName ? null : id, file: "Second"));
            ProjectNodePacks.Use([project.Nodes], "studio");
            Says(ProjectNodePacks.Found.Single().Error ?? "", first, second, project.Pack);
        }
        // Against a standard node.
        var clamp = Made();
        var file = clamp.Write("Clamp", GraphNodeDefinition.Core.Single(item => item.QualifiedName == "LiberaFx.Clamp").TypeId);
        Require(Load(clamp, out var problems).Count == 0, "A node with the id of a standard one is loaded.");
        Says(problems.Single(), file, clamp.Pack, "Core");
        // Against the project's own node folder, also when both files are the same.
        foreach (var same in new[] { true, false })
        {
            var project = Made();
            var (inPack, inFolder) = (project.Write("Mix", id = Guid.NewGuid()), project.Write(same ? "Mix" : "Other", id, folder: project.Nodes, space: same ? null : "Studio"));
            Require(Load(project, out problems).Count == 0, "A node that the project has too is loaded from the pack.");
            Says(problems.Single(), inPack, inFolder, project.Pack);
        }
        // A content and a formula with one name.
        var both = Made(""", "operators": [{ "id": "Mix", "typePolicy": "FloatUnary", "inputs": [{ "id": "a", "type": "Float" }], "graph": "sin(a)" }]""");
        file = both.Write("Mix");
        Load(both, out problems);
        Says(problems.FirstOrDefault() ?? "", file, both.Pack, "formula");
    }

    private static void Mistakes()
    {
        // What the pack's reader sees refuses the pack.
        foreach (var (change, text) in new (Action<JsonObject>, string)[] { (node => node["namespace"] = "Studio", "\"namespace\""), (node => node["typeId"] = "7", "\"typeId\""), (node => node.Remove("kind"), "\"kind\""), (node => node["call"] = "mix", "\"call\"") })
        {
            var project = Made();
            var file = project.Write("Mix", change: change);
            ProjectNodePacks.Use([project.Nodes], "studio");
            Says(ProjectNodePacks.Found.Single().Error ?? "", file, project.Pack, text);
        }
        var text2 = Made();
        var broken = text2.Write("Mix");
        File.WriteAllText(broken, "{ \"schemaVersion\": 1,");
        ProjectNodePacks.Use([text2.Nodes], "studio");
        Says(ProjectNodePacks.Found.Single().Error ?? "", broken, text2.Pack);
        // What the loader of definitions sees leaves the other nodes of the pack.
        var half = Made();
        var wrong = half.Write("Broken", change: node => node["contnet"] = 1);
        half.Write("Mix");
        var loaded = Load(half, out var problems);
        Require(loaded.Count == 1 && problems.Count == 1, $"{loaded.Count} nodes, {problems.Count} problems.");
        Says(problems[0], wrong, half.Pack, "contnet");
        // Neither operators nor nodes.
        var empty = Made();
        ProjectNodePacks.Use([empty.Nodes], "studio");
        Says(ProjectNodePacks.Found.Single().Error ?? "", "\"operators\"");
    }

    /// <summary>A project archive does not take one file out of a pack: it says which folder to copy.</summary>
    private static void TheArchive()
    {
        var project = Made();
        project.Write("Mix");
        var graph = Effect(One(project));
        var archive = ProjectArchive.Export(Path.Combine(_root, "archive"), "Own", [1], ProjectDependencyCollector.Collect(graph), _ => null, graph: graph);
        Require(archive.Files.All(file => !file.StartsWith("nodes/", StringComparison.Ordinal)) && archive.NotCollected.Any(item => item.Contains(project.Pack + "'", StringComparison.Ordinal) && item.Contains("folder", StringComparison.Ordinal)),
            $"{string.Join(", ", archive.Files)}; {string.Join(", ", archive.NotCollected)}");
    }

    /// <summary>The node that the page for users shows is one that works, and both languages show the same.</summary>
    private static void ThePages()
    {
        var shown = new[] { "", "ja/" }.Select(language => File.ReadAllText(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "docs", "site", $"{language}node-packs.md")).ReplaceLineEndings("\n"))
            .Select(page => Regex.Match(page[page.IndexOf("{#own-node-files}", StringComparison.Ordinal)..], "```json\n(.*?)```", RegexOptions.Singleline).Groups[1].Value).ToArray();
        Require(shown[0].Length > 0 && shown[0] == shown[1], "The two pages show different nodes.");
        var project = Made();
        File.WriteAllText(Path.Combine(Directory.CreateDirectory(Path.Combine(project.Folder, "nodes")).FullName, "SoftLimit.json"), shown[0].Replace("studio.nodes.fx", project.Pack, StringComparison.Ordinal));
        var problems = ContentReading.Check(One(project));
        Require(problems.Count == 0, string.Join("\n", problems));
    }

    private static GraphSnapshot Effect(GraphNodeDefinition node) => NodeContentTests.Host(NodeContentTests.Places[1], [$"half = {node.QualifiedName}(a: 1, b: NUMBER, part: 0.5)", "final = vector3(half, 1, 2)"]);

    private static string Refusal(Action run)
    {
        try { run(); return ""; }
        catch (Exception error) when (error is InvalidDataException or GpuValidationException) { return error.Message; }
    }

    private static void Says(string message, params string[] parts)
    {
        foreach (var part in parts) Require(message.Contains(part, StringComparison.Ordinal), $"The message does not say {part}: {message}");
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
