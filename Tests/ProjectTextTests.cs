using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Tests;

// #395 stage 5: a project file is JSON with the code of the effect as text. How small a change is, what a damaged file does, and the step from the form before.
internal static class ProjectTextTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Project as text: " + message);
    }

    private static T Wait<T>(Task<T> task) => ConversionOpeningTests.Wait(task);

    private static string Sample(string name) => Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", name + ".lfxproj");

    private static LoadedLiberaFxProject Load(byte[] bytes) => ProjectDocumentReader.LoadAsync(new MemoryStream(bytes)).GetAwaiter().GetResult();

    private static byte[] Written(LoadedLiberaFxProject project) => ProjectDocumentWriter.Project(project.Graph, project.History?.Pack(), project.Dependencies, out _);

    public static void Run()
    {
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-text-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        try
        {
            SmallChanges();
            Bytes();
            Refused();
            ClosedLines(directory);
            DamagedContainers();
            MissingPack();
            RefusedSave(directory);
            Modules(directory);
            Earlier(directory);
            PastAssets();
        }
        finally { Directory.Delete(directory, true); }
        Console.WriteLine("Projects as text: small changes, damaged files, closed lines, modules and the form before passed.");
    }

    private static string[] Lines(byte[] file) => Encoding.UTF8.GetString(file).ReplaceLineEndings("\n").Split('\n');

    // One node moved is one line, one value changed is one line, and a new title leaves the code as it is.
    private static void SmallChanges()
    {
        foreach (var name in new[] { "HitFlash", "CpuFountain", "ElementHits" })
        {
            var before = File.ReadAllBytes(Sample(name));
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(Load(before).Graph);
            byte[] Save(GraphSnapshot graph) => ProjectDocumentWriter.Project(graph with { Lines = workspace.Lines }, null, null, out _);
            var graph = workspace.CreateSnapshot();
            var plain = Save(graph);
            Require(Differences(plain, Written(Load(before) with { History = null, Dependencies = null })) == 0, $"{name}: opening it in the editor and saving it changes the file.");
            var node = graph.Nodes.First(item => item.Kind != GraphNodeKind.Comment && EffectReader.IsClosed(item.Kind) == false);
            Require(Differences(plain, Save(Change(graph, node.Id, item => item with { X = item.X + 40 }))) == 1, $"{name}: a moved card is more than one line.");
            var value = graph.Nodes.First(item => item.Parameters?.Any(parameter => parameter.Type == "float") == true);
            var changed = Save(Change(graph, value.Id, item => item with { Parameters = item.Parameters!.Select(parameter =>
                parameter == item.Parameters!.First(first => first.Type == "float") ? parameter with { Value = JsonSerializer.SerializeToElement(0.123) } : parameter).ToArray() }));
            Require(Differences(plain, changed) == 1, $"{name}: a changed value of '{value.Name}' is {Differences(plain, changed)} lines.");
            if (graph.Nodes.FirstOrDefault(item => item.Kind.Value is "Time" or "Float" or "OwnerMatrix" or "Transform") is not { } titled) continue;
            var renamed = Save(Change(graph, titled.Id, item => item with { Name = "Another title" }));
            Require(Differences(plain, renamed) == 1, $"{name}: another title is {Differences(plain, renamed)} lines.");
        }

        static GraphSnapshot Change(GraphSnapshot graph, Guid id, Func<GraphNodeSnapshot, GraphNodeSnapshot> change) =>
            graph with { Nodes = graph.Nodes.Select(node => node.Id == id ? change(node) : node).ToArray() };
    }

    private static int Differences(byte[] left, byte[] right)
    {
        var (a, b) = (Lines(left), Lines(right));
        return a.Length != b.Length ? Math.Max(1000, Math.Abs(a.Length - b.Length)) : a.Zip(b).Count(pair => pair.First != pair.Second);
    }

    // Line ends, a byte order mark and names in any writing.
    private static void Bytes()
    {
        var file = File.ReadAllBytes(Sample("HitShield"));
        var text = Encoding.UTF8.GetString(file);
        var wanted = Written(Load(file));
        foreach (var (what, bytes) in new (string, byte[])[]
        {
            ("LF", Encoding.UTF8.GetBytes(text.Replace("\r\n", "\n"))), ("CRLF", Encoding.UTF8.GetBytes(text.Replace("\r\n", "\n").Replace("\n", "\r\n"))),
            ("a byte order mark", [0xEF, 0xBB, 0xBF, .. file]), ("one line", Encoding.UTF8.GetBytes(JsonNode.Parse(text)!.ToJsonString()))
        }) Require(Written(Load(bytes)).AsSpan().SequenceEqual(wanted), $"{what}: the file is another one after it was saved.");

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var names = new[] { "火花の速さ", "Größe", "`tick`", "a/b~c", "🔥", "日本語 と spaces", "on", "\"quotes\" \\ back" };
        foreach (var name in names) workspace.RenameNode(workspace.CreateNode(GraphNodeKind.GraphGroup), name);
        var saved = SavedGraph.Bytes(workspace.CreateSnapshot());
        Require(SavedGraph.Same(workspace.CreateSnapshot(), Load(saved).Graph) && Encoding.UTF8.GetString(saved).Contains("火花の速さ", StringComparison.Ordinal), "a name in another writing does not come back, or is not readable.");

        // #395: a card nobody named takes today's name of its node; one with a name of its own and an input keep theirs.
        static string Old(string kind, string name) => $"{{\"Id\":\"{Guid.NewGuid():D}\",\"Kind\":\"{kind}\",\"Name\":\"{name}\",\"X\":0,\"Y\":0}}";
        var former = Load(Encoding.UTF8.GetBytes("{\"FormatVersion\": 1, \"Nodes\": [" + string.Join(',', Old("RandomFloat", "Random Float"), Old("RandomFloat", "My speed"),
            Old("BoolToFloat", "Bool to Float"), Old("SpawnInputFloat", "Spawn Input (Float)")) + "], \"Connections\": []}")).Graph.Nodes.Select(node => node.Name).Order(StringComparer.Ordinal);
        Require(former.SequenceEqual(["Bool to Scalar", "My speed", "Random Scalar", "Spawn Input (Float)"]), "names of an older file: " + string.Join(", ", former));
    }

    private static void Refused()
    {
        var file = File.ReadAllBytes(Sample("HitShield"));
        for (var part = 1; part < 40; part++) Refuses(file[..(file.Length * part / 40)], "whole JSON");
        var lines = Lines(file).ToList();
        var at = lines.FindIndex(line => line.Contains(" = ", StringComparison.Ordinal));
        lines.InsertRange(at + 1, ["=======", lines[at], ">>>>>>> theirs"]);
        lines.Insert(at, "<<<<<<< HEAD");
        Refuses(Encoding.UTF8.GetBytes(string.Join('\n', lines)), $"line {at + 1} ");
        Refuses(Encoding.UTF8.GetBytes("{\"format\": 2, \"graphs\": {}}"), "format 2");
        Refuses(Encoding.UTF8.GetBytes("{\"FormatVersion\": 99, \"Nodes\": [], \"Connections\": []}"), "newer version");
        Refuses([], "whole JSON");

        static void Refuses(byte[] bytes, string words)
        {
            try { Load(bytes); }
            catch (InvalidDataException error) when (error.Message.Contains(words, StringComparison.Ordinal)) { return; }
            catch (InvalidDataException error) { Require(false, $"a damaged file is not refused with '{words}': {error.Message}"); }
            Require(false, $"a damaged file opens ('{words}').");
        }
    }

    // In the editor: the line is a card with its text and the reason, stops the export, and is saved as it was.
    private static void ClosedLines(string directory)
    {
        var path = Path.Combine(directory, "Wrong.lfxproj");
        var lines = Lines(File.ReadAllBytes(Sample("HitFlash")));
        var at = Array.FindIndex(lines, line => line.Contains("fadeSpeed = ", StringComparison.Ordinal));
        lines[at] = lines[at].Replace(" * -12", " * * -12", StringComparison.Ordinal);
        File.WriteAllText(path, string.Join('\n', lines));
        var main = new MainViewModel();
        var document = Wait(main.OpenLocalProjectAsync(path));
        var card = document.Workspace.Nodes.Single(node => node.IsUnknownNode);
        Require(card.UnknownNodeText.Contains("fadeSpeed = timeSinceTheHit01 * * -12", StringComparison.Ordinal) && card.OriginalNodeName.Length > 0 && !card.OriginalNodeName.StartsWith("Editor.", StringComparison.Ordinal),
            "the card does not show its line: " + card.UnknownNodeText);
        Require(main.Log.Entries.Any(entry => entry.Message.Contains("main, line", StringComparison.Ordinal)) && !document.IsDirty, "the log does not name the line, or the project counts as changed.");
        try { SpawnableGroupPackage.Compile(document.Workspace.CreateSnapshot()); Require(false, "an effect with a line that cannot be read is exported."); }
        catch (InvalidDataException error) { Require(error.Message.Contains("fadeSpeed", StringComparison.Ordinal), "the export does not name the line: " + error.Message); }
        Wait(main.SaveLocalProjectAsync(path, overwrite: true));
        Require(Lines(File.ReadAllBytes(path)).Contains(lines[at]), "the line is another one after it was saved.");
        // Somebody corrects the line.
        File.WriteAllText(path, File.ReadAllText(path).Replace(" * * -12", " * -12", StringComparison.Ordinal));
        var again = Load(File.ReadAllBytes(path));
        Require(again.Problems.Count == 0 && SavedGraph.Same(again.Graph, Load(File.ReadAllBytes(Sample("HitFlash"))).Graph), "the corrected file is another effect.");
        main.DisposeStorageFiles();
    }

    // Whatever line of an effect is cut: the project opens, and the text of the line is there after saving.
    private static void DamagedContainers()
    {
        var (count, others) = (0, 0);
        foreach (var name in new[] { "CpuFountain", "SwordTrail", "GpuFireworks", "HitShield", "FluidSmoke", "CpuPointSetTopology", "WeatherSnow", "ReferenceBeam" })
        {
            var good = File.ReadAllText(Sample(name));
            var places = EffectFile.Read(good).Graphs.SelectMany(graph => graph.Value.Code.Select((_, index) => (graph.Key, Index: index))).ToArray();
            Parallel.ForEach(places.Where((_, index) => index % 3 == 0).Take(70), place =>
            {
                foreach (var damage in new Func<string, string>[] { line => line[..(line.Length * 2 / 3)], line => line.Replace("(", "(nobody: 1, ", StringComparison.Ordinal), _ => "?" })
                {
                    var file = EffectFile.Read(good);
                    file.History = null;
                    var code = file.Graphs[place.Key].Code;
                    if (string.IsNullOrWhiteSpace(damage(code[place.Index]))) continue;
                    code[place.Index] = damage(code[place.Index]);
                    LoadedLiberaFxProject project;
                    try { project = Load(Encoding.UTF8.GetBytes(file.Write())); }
                    catch (Exception error) { throw new InvalidOperationException($"{name}, {place}: '{code[place.Index]}' stops the project from opening: {error.Message}", error); }
                    var written = Written(project with { History = null, Dependencies = null });
                    var saved = EffectFile.Read(written);
                    foreach (var problem in project.Problems.Where(problem => problem.Kind == EffectProblemKind.Closed))
                        Require(saved.Graphs[problem.Graph].Code.Contains(file.Graphs[problem.Graph].Code[problem.Line - 1]), $"{name}, {place}: a closed line is lost: {problem}");
                    Require(saved.Graphs.Count >= file.Graphs.Count, $"{name}, {place}: a graph is lost.");
                    var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
                    try { workspace.InitializeFromSnapshot(project.Graph); }
                    catch (Exception error) { throw new InvalidOperationException($"{name}, {place}: '{code[place.Index]}' stops the editor from showing the project: {error.Message}", error); }
                    byte[] edited;
                    try { edited = ProjectDocumentWriter.Project(workspace.CreateSnapshot() with { Lines = workspace.Lines ?? project.Graph.Lines }, null, null, out _); }
                    catch (Exception error) { throw new InvalidOperationException($"{name}, {place}: '{code[place.Index]}' stops the editor from saving: {error.Message}", error); }
                    // The editor puts the graphs beside the effect graph last; a line of one that is closed is a card like others.
                    if (!Lines(edited).Select(line => line.TrimEnd(',')).Order(StringComparer.Ordinal).SequenceEqual(Lines(written).Select(line => line.TrimEnd(',')).Order(StringComparer.Ordinal)))
                    {
                        var (a, b) = (Lines(written), Lines(edited));
                        var at = Enumerable.Range(0, Math.Min(a.Length, b.Length)).FirstOrDefault(index => a[index] != b[index]);
                        Interlocked.Increment(ref others);
                        if (others < 12) Console.WriteLine($"{name}, {place}: '{code[place.Index]}': the editor saves another file: {a[at]} | {b[at]}");
                    }
                    Interlocked.Increment(ref count);
                }
            });
        }
        Require(others == 0, $"{others} of {count} damaged projects are changed by opening them in the editor.");
        Console.WriteLine($"{count} damaged projects open, and keep their lines.");
    }

    private static void MissingPack()
    {
        var good = File.ReadAllText(Sample("HitFlash"));
        var text = good.Replace("fadeSpeed = timeSinceTheHit01 * -12", "fadeSpeed = acme.glow.Boost(timeSinceTheHit01, strength: 2, name: 'x')", StringComparison.Ordinal);
        Require(text != good, "the sample has another line now.");
        var project = Load(Encoding.UTF8.GetBytes(text));
        Require(UnknownNodes.Find(project.Graph).Single().Kind.Value == "acme.glow.Boost" && project.Problems.All(problem => problem.Kind != EffectProblemKind.Closed), "a node of a pack that is missing is no unknown node.");
        Require(Encoding.UTF8.GetString(Written(project)).Contains("acme.glow.Boost(timeSinceTheHit01, strength: 2, name: 'x')", StringComparison.Ordinal), "a node of a pack that is missing is written in another way.");
    }

    // What the text cannot say stops the save before the file is touched.
    private static void RefusedSave(string directory)
    {
        var path = Path.Combine(directory, "Kept.lfxproj");
        File.Copy(Sample("HitFlash"), path);
        var before = File.ReadAllBytes(path);
        var main = new MainViewModel();
        var document = Wait(main.OpenLocalProjectAsync(path));
        document.Workspace.RenameNode(document.Workspace.Nodes.First(), "half \uD83D"); // half a character: no file can hold it
        try { Wait(main.SaveLocalProjectAsync(path, overwrite: true)); Require(false, "a graph that the text cannot say is saved."); }
        catch (Exception error) when (error is not InvalidOperationException) { Require(error.Message.Length > 20, "nobody says why it is not saved."); }
        Require(File.ReadAllBytes(path).AsSpan().SequenceEqual(before) && Directory.GetFiles(directory, "*.tmp").Length == 0, "a refused save changed the file, or left one.");
        main.DisposeStorageFiles();
    }

    private static void Modules(string directory)
    {
        var library = new GroupAssetLibrary(Path.Combine(directory, "library"));
        var graph = Load(File.ReadAllBytes(Sample("HitFlash"))).Graph with { AssetId = null, TargetEngines = null };
        var made = library.Create("モジュール", graph);
        var file = Directory.GetFiles(Path.Combine(directory, "library"), "*.lfxgroup").Single();
        Require(EffectFile.Is(File.ReadAllBytes(file)) && File.ReadAllText(file).Contains("モジュール", StringComparison.Ordinal), "a module is not saved as text.");
        var back = library.Load(made.Id);
        Require(back.Name == "モジュール" && back.Revision == 1 && !back.Locked && back.Graph.AssetId is null && SavedGraph.Same(graph, back.Graph), "a module is another one after it was saved.");
        try { Load(File.ReadAllBytes(file)); Require(false, "a module opens as a project."); }
        catch (InvalidDataException) { }
    }

    // A file of the form before: it opens, says so, is saved as text and keeps the original beside it.
    private static void Earlier(string directory)
    {
        var path = Path.Combine(directory, "Before.lfxproj");
        var graph = Load(File.ReadAllBytes(Sample("HitFlash"))).Graph;
        var clamp = GraphNodeDefinition.Find(new("Clamp"))!;
        var old = new GraphNodeSnapshot(Guid.NewGuid(), clamp.Kind, "Old limits", 0, 0, clamp.PortType, clamp.PortCategory, Parameters: [new("min", "float", JsonSerializer.SerializeToElement(0.25))]);
        var json = JsonNode.Parse(SavedGraph.EarlierBytes(graph with { Nodes = [.. graph.Nodes, old] }))!;
        json["FromTomorrow"] = 5;
        var original = Encoding.UTF8.GetBytes(json.ToJsonString());
        File.WriteAllBytes(path, original);
        var main = new MainViewModel();
        var shown = 0;
        main.ShowConversionReport = _ => shown++;
        var document = Wait(main.OpenLocalProjectAsync(path));
        var notes = document.Converted!.Result.Notes;
        Require(shown == 1 && document.IsDirty && notes.Any(note => note.NodeId == old.Id && note.Text.Contains("min = 0.25", StringComparison.Ordinal)) && notes.Any(note => note.Text.Contains("'FromTomorrow'", StringComparison.Ordinal)),
            "the report does not name what was removed: " + string.Join("; ", notes.Select(note => note.Text)));
        Require(File.ReadAllBytes(path).AsSpan().SequenceEqual(original), "opening changed the file.");
        Wait(main.SaveLocalProjectAsync(path, overwrite: true));
        Require(EffectFile.Is(File.ReadAllBytes(path)) && File.ReadAllBytes(Path.Combine(directory, "Before.v1.lfxproj~")).AsSpan().SequenceEqual(original) && document.Converted is null, "the original is not beside the new file.");
        Require(Load(File.ReadAllBytes(path)) is { Conversion.Result.Changed: false }, "the new file is converted again.");
        main.DisposeStorageFiles();
    }

    // Every effect that an earlier version saved: the same effect from the text, with the same package.
    private static void PastAssets()
    {
        var folder = PastAssetTests.Resolve(null, false);
        var files = Directory.GetFiles(folder, "*.lfxproj", SearchOption.AllDirectories);
        Require(files.Length > 100, "the past assets are not there.");
        var clock = Stopwatch.StartNew();
        var removed = 0;
        Parallel.ForEach(files, file =>
        {
            var project = Load(File.ReadAllBytes(file));
            Require(project.Conversion!.Result.Changed, $"{file} is in today's form; it has to stay as it was.");
            Interlocked.Add(ref removed, project.Conversion.Result.Notes.Count(note => note.NodeId != Guid.Empty));
            Require(project.Conversion.Result.Notes.All(note => note.Kind == LiberaFx.Conversion.ConversionNoteKind.Changed), $"{file}: {project.Conversion.Result.Notes.FirstOrDefault(note => note.Kind != LiberaFx.Conversion.ConversionNoteKind.Changed)}");
            var again = Load(Written(project));
            Require(again.Problems.All(problem => problem.Kind == EffectProblemKind.Note) && SavedGraph.Same(project.Graph, again.Graph), $"{file} is another effect as text.");
        });
        Console.WriteLine($"{files.Length} past assets are converted, {removed} nodes lost values that nothing reads ({clock.ElapsedMilliseconds} ms).");
    }
}
