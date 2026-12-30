using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

// #391 (docs/design/target-renderers.md): the renderers in the engine definitions. A cell that says "run" names a test that
// exists and runs with that renderer; nodes that draw say what they need; a made engine with one renderer of its own name works.
internal static class EngineRendererTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Engine renderers: " + message);
    }

    public static void Run()
    {
        BesideTheProgram();
        ChecksExist();
        NodesSayWhatTheyNeed();
        OnlyDefinitionsNameRenderers();
        PluginsReportTheIds();
        Texts();
        PluginSentences();
        Refusals();
        EngineWithOneRendererOfItsOwn();
        Console.WriteLine("Engine renderer tests passed.");
    }

    // Node definitions need these while they load, also in a program without the user interface (no asset loader for the embedded copy).
    private static void BesideTheProgram()
    {
        foreach (var file in new[] { "Engines/EngineFeatures.json", "Engines/unreal.json", "Engines/unity.json", "Engines/godot.json",
                     "MaterialParameters/libera.params.json", "Textures/BlueNoise.pgm" })
            Require(File.Exists(Path.Combine(AppContext.BaseDirectory, "Assets", file)), $"Assets/{file} is not beside the program.");
        var reads = 0;
        var embedded = BuiltInAssets.Read("Engines", "godot", stream => ++reads == 1 ? throw new InvalidDataException("damaged") : EngineTargets.Read(stream));
        Require(reads == 2 && embedded.Id == "Godot", "a damaged file beside the program does not fall back to the embedded copy.");
    }

    // Each plugin has one function that says which renderer is in use. The ids it can return are those of the definition.
    private static void PluginsReportTheIds()
    {
        const string unreal = "Plugins/Unreal/LiberaRuntimeForUnreal/Source/LiberaRuntimeForUnreal/Private/Render/LiberaGraphics.cpp";
        foreach (var (engine, file, function, returned) in new[]
        {
            ("Unreal", unreal, "std::string LiberaRendererId(", @"[?:] ""(\w+)""|return ""(\w+)"""),
            ("Unity", "Plugins/Unity/Runtime/Host/LiberaFxGraphics.cs", "internal static string RendererIdOf(", @"\? ""(\w+)"""),
            ("Godot", "Plugins/Godot/src/Host/LiberaFxGodotGraphics.h", "inline auto rendererId(", @"return std::string\(""(\w+)""\)")
        })
        {
            var text = File.ReadAllText(Path.Combine(RepositoryRoot(), file)).ReplaceLineEndings("\n");
            var start = text.IndexOf(function, StringComparison.Ordinal);
            Require(start >= 0, $"{file} has no {function}.");
            var end = text.IndexOf(engine == "Unity" ? "\n        }\n" : "\n}\n", start, StringComparison.Ordinal);
            var ids = Regex.Matches(text[start..end], returned).Select(match => match.Groups.Values.Skip(1).First(group => group.Success).Value);
            var known = EngineTargets.Require(engine).Renderers!.Select(renderer => renderer.Id);
            Require(ids.Order(StringComparer.Ordinal).SequenceEqual(known.Order(StringComparer.Ordinal)),
                $"{file} reports {string.Join(", ", ids)}; the definition of {engine} lists {string.Join(", ", known)}.");
        }
    }

    private static void ChecksExist()
    {
        var root = RepositoryRoot();
        JsonElement Entries(string file, string list) =>
            JsonDocument.Parse(File.ReadAllText(Path.Combine(root, file))).RootElement.GetProperty(list);
        static IEnumerable<string> Names(JsonElement entry, string key) =>
            entry.TryGetProperty(key, out var list) ? list.EnumerateArray().Select(item => item.GetString()!) : [];
        var smokes = Entries("Plugins/Godot/Tests/smokes.json", "smokes");
        var verifications = Entries("Plugins/Unity/Editor/Tests/verifications.json", "verifications");
        var unreal = string.Concat(Directory.EnumerateFiles(Path.Combine(root, "Plugins", "Unreal"), "*Tests.cpp", SearchOption.AllDirectories)
            .Select(File.ReadAllText));

        // The engine's own names of the renderers a test runs with; null: there is no such test.
        IReadOnlyList<string>? RunsWith(string engine, string test) => engine switch
        {
            "godot" => smokes.TryGetProperty(test, out var smoke) ? [.. Names(smoke, "renderers"), .. Names(smoke, "projectRenderers")] : null,
            "unity" => verifications.TryGetProperty(test, out var entry)
                ? Names(entry, "pipelines").ToArray() is { Length: > 0 } pipelines ? pipelines : ["builtin"] : null,
            "unreal" => unreal.Contains($"\"{test}\"", StringComparison.Ordinal) ? ["deferred", "forward", "mobile"] : null, // run-ue-tests.py --renderer runs the tests that the definition names
            _ => null
        };

        foreach (var id in new[] { "Unreal", "Unity", "Godot" })
            foreach (var renderer in EngineTargets.Require(id).Renderers!)
                foreach (var (feature, support) in renderer.Features ?? new Dictionary<string, EngineFeatureSupport>())
                {
                    if (support.From != EngineFeatureSupport.Run) continue;
                    var where = $"{id} {renderer.Name}, {feature}";
                    var parts = support.Check?.Split(':', 2);
                    if (parts is ["shared", var question])   // asked in all three engines (docs/design/engine-tests.md)
                    {
                        var file = Path.Combine(root, "Tests", "Engines", question + ".py");
                        Require(File.Exists(file), $"{where}: there is no test {support.Check}.");
                        var without = Regex.Match(File.ReadAllText(file), @"^WITHOUT = \{(.*?)\}", RegexOptions.Multiline | RegexOptions.Singleline).Groups[1].Value;
                        Require(support.Is == "no" || !Regex.IsMatch(without, $"'{id.ToLowerInvariant()}(\\.{Regex.Escape(renderer.Id)})?':"), $"{where}: {support.Check} does not ask it.");
                        continue;
                    }
                    Require(parts is { Length: 2 } && parts[0] == id.ToLowerInvariant(), $"{where} says run and names no test of {id}.");
                    var runs = RunsWith(parts![0], parts[1]);
                    Require(runs is not null, $"{where}: there is no test {support.Check}.");
                    Require(runs!.Contains(renderer.EngineName), $"{where}: {parts[1]} runs with {string.Join(", ", runs!)}, not with {renderer.EngineName}.");
                }
    }

    private static void NodesSayWhatTheyNeed()
    {
        foreach (var node in GraphNodeDefinition.All)
        {
            var draws = node.IsParticleRenderer || node.RendererCards.Count > 0 ||
                node.TypeName is "GpuParticle" or "Fluid2D" or "Fluid3D" or "ProceduralTexture" or "ProceduralMaterial";
            Require(!draws || node.Needs.Count > 0, $"the node {node.TypeName} draws, and its definition has no \"needs\".");
        }
        IReadOnlyList<string> Needs(string type) => GraphNodeDefinition.All.Single(node => node.TypeName == type).Needs;
        Require(Needs("GpuParticleDecalRenderer").SequenceEqual(["gpuParticles", "decals"]), "the GPU Decal Renderer needs two features.");
        Require(Needs("ImageDepthFade").SequenceEqual(["depthFade"]) && Needs("Comment").Count == 0, "needs are not read from the node files.");
        // Every feature is asked for by a node, except those that a rule finds (target-renderers.md §4) and openOpacity, which is only in the
        // table: nobody knows an opacity before the effect plays (#548).
        var rules = new[] { "movingTextures", "gpuSurfaceMaterials", "decalFluidTextures", "renderTargets", "renderTargetModels", "distortion", "postProcess", "openOpacity" };
        var asked = GraphNodeDefinition.All.SelectMany(node => node.Needs).Concat(rules).ToHashSet(StringComparer.Ordinal);
        Require(asked.SetEquals(EngineFeatures.All.Select(feature => feature.Id)), "a feature is needed by no node and no rule.");
    }

    // Nodes ask for features, and the code and the sentences around them take names from the definitions (user, 2026-12-23): a renderer
    // or an engine that nobody here has heard of needs a definition file and nothing else.
    private static void OnlyDefinitionsNameRenderers()
    {
        var root = RepositoryRoot();
        var engines = EngineTargets.Definitions;
        string[] names = [.. engines.SelectMany(engine => engine.Renderers!.SelectMany(renderer => new[] { $"{engine.Id}/{renderer.Id}", $"{engine.DisplayName} {renderer.Name}" })
            .Append(engine.Id).Append(engine.DisplayName)).Distinct()];
        void Clean(string where, string text)
        {
            foreach (var name in names)
                Require(!System.Text.RegularExpressions.Regex.IsMatch(text, $@"\b{System.Text.RegularExpressions.Regex.Escape(name)}\b"), $"{where} names '{name}'. Only an engine definition may.");
        }
        foreach (var path in Directory.EnumerateFiles(Path.Combine(root, "Editor", "Assets", "Nodes"), "*.json", SearchOption.AllDirectories)) Clean(Path.GetFileName(path), File.ReadAllText(path));
        Clean("EngineFeatures.json", File.ReadAllText(Path.Combine(root, "Editor", "Assets", "Engines", "EngineFeatures.json")));
        foreach (var file in new[] { "TargetRenderers.cs", "RendererJudge.cs", "RendererNeeds.cs", "RendererReport.cs" })
            Clean(file, File.ReadAllText(Path.Combine(root, "Editor", "Models", "Graph", file)));
        foreach (var language in new[] { "en", "ja" })
            foreach (var file in new[] { "EngineFeature", "TargetRenderers" })
                foreach (var (key, value) in JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(Path.Combine(root, "Editor", "Assets", "Translations", $"{file}.{language}.json")))!)
                    // The texts that a definition itself points to: its reasons (why) and its note.
                    if (!key.StartsWith("EngineWhy.", StringComparison.Ordinal) && !key.StartsWith("EngineNote.", StringComparison.Ordinal)) Clean($"{key} ({language})", value);
    }

    // What Unity's plugin says about a setting begins with the editor's own words: the name of the feature, then why.
    private static void PluginSentences()
    {
        var texts = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(Path.Combine(RepositoryRoot(), "Editor/Assets/Translations/EngineFeature.en.json")))!;
        var file = File.ReadAllText(Path.Combine(RepositoryRoot(), "Plugins/Unity/Editor/Importers/LiberaFxRendererCheck.cs"));
        foreach (var (feature, why) in new[] { ("depthFade", "needsUrpDepthTexture"), ("decals", "decalUrp"), ("decals", "decalNeedsUrp"), ("postProcess", "needsUrpFeature"), ("renderTargets", "needsUrpFeature") })
        {
            var said = $"\"{texts["EngineFeature." + feature].Split(": ")[0]}: {texts["EngineWhy." + why].Split(". ")[0].TrimEnd('.')}.\"";
            Require(file.Contains(said, StringComparison.Ordinal), $"LiberaFxRendererCheck.cs does not say {said}.");
            Require(EngineTargets.Require("Unity").Renderers!.Any(renderer => renderer.Features?.GetValueOrDefault(feature)?.Why == "EngineWhy." + why), $"the definition of Unity does not give {why} for {feature}.");
        }
    }

    private static void Texts()
    {
        var root = RepositoryRoot();
        var pages = Path.Combine(root, "docs", "site");
        var keys = EngineFeatures.All.Select(feature => feature.NameKey)
            .Concat(new[] { "Unreal", "Unity", "Godot" }.SelectMany(id => EngineTargets.Require(id).Renderers!)
                .SelectMany(renderer => (renderer.Features?.Values ?? []).Select(support => support.Why).Append(renderer.Note)).OfType<string>())
            .Concat(["EngineThen.leftOut", "EngineThen.effectDoesNotStart"]).ToHashSet(StringComparer.Ordinal);
        foreach (var language in new[] { "en", "ja" })
        {
            var texts = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(
                Path.Combine(root, "Editor", "Assets", "Translations", $"EngineFeature.{language}.json")))!;
            Require(keys.SetEquals(texts.Keys), $"texts ({language}) that are missing or not used: " +
                string.Join(", ", keys.Except(texts.Keys).Concat(texts.Keys.Except(keys))));
        }
        foreach (var feature in EngineFeatures.All)
            Require(File.Exists(Path.Combine(pages, feature.Page.Split('#')[0])), $"the page of {feature.Id} does not exist: {feature.Page}.");
    }

    private static EngineDefinition Read(string renderers) =>
        EngineTargets.Read(new MemoryStream(Encoding.UTF8.GetBytes(
            $$"""{ "id": "Made", "displayName": "Made", "fileSuffix": "made", "bindingFormat": "made.v1", "coordinates": { "axes": [1, 2, 3], "unitsPerMetre": 1 }{{renderers}} }""")));

    private static void Refusals()
    {
        static void Refused(string renderers, string says)
        {
            try { _ = Read(renderers); }
            catch (Exception error) when (error is InvalidDataException or JsonException)
            {
                Require(error.Message.Contains(says, StringComparison.Ordinal), $"{renderers} was refused with: {error.Message}");
                return;
            }
            throw new InvalidOperationException($"Engine renderers: {renderers} was accepted.");
        }
        static string One(string features) => $$""", "renderers": [ { "id": "a", "name": "A", "engineName": "a", "featureLevel": 3, "features": { {{features}} } } ]""";

        Refused("", "needs \"renderers\"");
        Refused(""", "renderers": []""", "needs \"renderers\"");
        Refused(""", "renderers": [ { "id": "a b", "name": "A", "engineName": "a", "featureLevel": 3 } ]""", "id of its own");
        Refused(""", "renderers": [ { "id": "a", "name": "A", "engineName": "a", "featureLevel": 3 }, { "id": "a", "name": "B", "engineName": "b", "featureLevel": 3, "featureLevel": 3 } ]""", "id of its own");
        Refused(""", "renderers": [ { "id": "a", "engineName": "a", "featureLevel": 3 } ]""", "a name");
        Refused(""", "renderers": [ { "id": "a", "name": "A", "engineName": "a", "featureLevel": 3, "usual": true }, { "id": "b", "name": "B", "engineName": "b", "featureLevel": 3, "usual": true } ]""", "only one renderer");
        Refused(""", "renderers": [ { "id": "a", "name": "A", "engineName": "a", "featureLevel": 3, "note": " " } ]""", "\"note\"");
        foreach (var level in new[] { "", """, "featureLevel": 0""", """, "featureLevel": 4""", """, "featureLevel": -1""" })
            Refused($$""", "renderers": [ { "id": "a", "name": "A", "engineName": "a"{{level}} } ]""", "1 (minimal), 2 (reduced) or 3 (full)");
        Refused(One(""" "decal": { "is": "unknown" } """), "Known: cpuSprites");
        Refused(One(""" "decals": { "is": "maybe" } """), "yes, limited, no or unknown");
        Refused(One(""" "decals": { "is": "yes" } """), "run or code");
        Refused(One(""" "decals": { "is": "no", "from": "code" } """), "leftOut");
        Refused(One(""" "decals": { "is": "yes", "from": "code", "then": "leftOut" } """), "leftOut");
        Refused(One(""" "decals": { "is": "yes", "from": "code", "check": "made:test" } """), "names the test");
        Refused(One(""" "decals": { "is": "unknown", "why": "later" } """), "unknown has no");
        Refused(One(""" "decals": { "is": "no", "from": "code", "than": "leftOut" } """), "than");
        try { _ = EngineFeatures.ParseNeeds(["decal"]); }
        catch (InvalidDataException error) when (error.Message.Contains("Known: cpuSprites", StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Engine renderers: a node that needs an unknown feature was accepted.");
    }

    // An engine that took Forward out, or calls its only renderer something else (user, 2026-12-23).
    private static void EngineWithOneRendererOfItsOwn()
    {
        var folder = Path.Combine(Path.GetTempPath(), "liberafx-renderers-" + Guid.NewGuid().ToString("N"));
        var previous = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
        Directory.CreateDirectory(Path.Combine(folder, "LiberaFx", "Engines"));
        try
        {
            File.WriteAllText(Path.Combine(folder, "LiberaFx", "Engines", "atelier.json"), """
                { "id": "Atelier", "displayName": "Atelier", "fileSuffix": "atelier", "bindingFormat": "atelier.v1",
                  "coordinates": { "axes": [1, 2, 3], "unitsPerMetre": 1 },
                  "renderers": [ { "id": "tuna", "name": "Tuna 9", "engineName": "TUNA_9", "featureLevel": 1, "features": {
                    "cpuSprites": { "is": "yes", "from": "run" },
                    "decals": { "is": "no", "from": "code", "then": "leftOut", "why": "Our decals come next year." } } } ] }
                """);
            Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", folder);
            EngineTargets.Reset();
            var renderer = EngineTargets.Require("Atelier").Renderers!.Single();
            Require(renderer is { Id: "tuna", Name: "Tuna 9", EngineName: "TUNA_9" }, "the made engine's renderer was not read.");
            Require(renderer.Support("cpuSprites").Is == EngineFeatureSupport.Yes, "its sprites were not read.");
            Require(renderer.Support("decals") is { Is: EngineFeatureSupport.No, Then: EngineFeatureSupport.LeftOut, Why: "Our decals come next year." },
                "its own sentence was not read.");
            Require(renderer.Support("fluids") == EngineFeatureSupport.Unknown, "a feature that it does not list is not unknown.");
            Require(EngineTargets.Normalize(["Atelier"])!.SequenceEqual(["Atelier"]), "an effect cannot be made for it.");
        }
        finally
        {
            Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", previous);
            EngineTargets.Reset();
            Directory.Delete(folder, true);
        }
    }

    private static string RepositoryRoot()
    {
        for (var directory = new DirectoryInfo(AppContext.BaseDirectory); directory is not null; directory = directory.Parent)
            if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        for (var directory = new DirectoryInfo(Environment.CurrentDirectory); directory is not null; directory = directory.Parent)
            if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        throw new DirectoryNotFoundException("The repository root (LiberaFx.slnx) was not found.");
    }
}
