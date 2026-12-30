using System.Text.Json;
using System.Text.RegularExpressions;
using Avalonia.Platform;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// #426: one English text has one Japanese text. A word whose meaning depends on the place is in Fixtures/Translations/translation-words.json,
/// with its Japanese texts and the reason. Labels are Japanese only, so a search has to find them by their English name too.
/// </summary>
internal static class TranslationWordTests
{
    private sealed record Allowed(string Reason, string[] Japanese);
    private sealed record NameException(string TextKey, string EnglishName, string Reason);
    private static readonly Regex ReferenceSpanRegex = new(@"\[\[[^\]]*\]\]", RegexOptions.Compiled);

    public static void Run()
    {
        var english = Catalog("en");
        var japanese = Catalog("ja");
        var allowed = JsonSerializer.Deserialize<Dictionary<string, Allowed>>(
            File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "Fixtures", "Translations", "translation-words.json")),
            new JsonSerializerOptions { PropertyNameCaseInsensitive = true })!;
        VerifyRules();
        var problems = Problems(english, japanese, allowed);
        if (problems.Count > 0)
            throw new InvalidOperationException($"{problems.Count} translation(s) to repair (#426):\n" + string.Join("\n", problems));
        VerifyReferences(english, japanese);
        VerifyReferenceResolution();
        VerifyJapaneseNodeAndPinRules();
        var nameProblems = JapaneseNodeAndPinNameProblems(english, japanese, NodeAndPinDisplayKeys(), NodeAndPinExceptions());
        if (nameProblems.Count > 0)
            throw new InvalidOperationException($"{nameProblems.Count} Japanese translation(s) use an English node or pin name:\n" + string.Join("\n", nameProblems));
        VerifySearch();
        if (Unused(english, japanese, allowed) is { Length: > 0 } unused)
            Console.WriteLine("Note: these can leave translation-words.json: " + string.Join("; ", unused));
        Console.WriteLine($"One Japanese text per English text passed: {english.Count} texts, {allowed.Count} words with several meanings.");
    }

    private static List<string> Problems(IReadOnlyDictionary<string, string> english, IReadOnlyDictionary<string, string> japanese,
        IReadOnlyDictionary<string, Allowed> allowed)
    {
        var problems = new List<string>();
        var words = english.Where(entry => japanese.ContainsKey(entry.Key)).GroupBy(entry => entry.Value, StringComparer.Ordinal)
            .ToDictionary(group => group.Key, group => group.GroupBy(entry => japanese[entry.Key], StringComparer.Ordinal).ToArray(), StringComparer.Ordinal);
        foreach (var (word, texts) in words)
        {
            foreach (var text in texts.Where(text => IsBilingual(word, text.Key)))
                problems.Add($"'{word}' is '{text.Key}' ({string.Join(", ", text.Select(entry => entry.Key))}): write only the Japanese.");
            if (texts.Length < 2) continue;
            var known = allowed.GetValueOrDefault(word)?.Japanese ?? [];
            var fresh = texts.Where(text => !known.Contains(text.Key)).ToArray();
            if (fresh.Length > 0)
                problems.Add($"'{word}' has several Japanese texts: " + string.Join("; ", texts.Select(text =>
                        $"'{text.Key}' ({string.Join(", ", text.Select(entry => entry.Key))})")) +
                    ". Use one of them, or, when the meaning differs, add it to Tests/Fixtures/Translations/translation-words.json with the reason.");
        }
        foreach (var (word, entry) in allowed)
        {
            if (string.IsNullOrWhiteSpace(entry.Reason)) problems.Add($"'{word}' in translation-words.json has no reason.");
        }
        return problems;
    }

    /// <summary>Texts of the list that the editor no longer has. Only a note: two changes that are right alone must not fail together.</summary>
    private static string[] Unused(IReadOnlyDictionary<string, string> english, IReadOnlyDictionary<string, string> japanese,
        IReadOnlyDictionary<string, Allowed> allowed)
    {
        var used = english.Where(entry => japanese.ContainsKey(entry.Key)).Select(entry => (entry.Value, japanese[entry.Key])).ToHashSet();
        return [.. allowed.SelectMany(entry => entry.Value.Japanese.Where(text => !used.Contains((entry.Key, text))).Select(text => $"'{entry.Key}': '{text}'"))];
    }

    /// <summary>"Damping（減衰）" or "減衰 (Damping)" for Damping.</summary>
    private static bool IsBilingual(string english, string japanese)
    {
        var text = japanese.Replace('（', '(').Replace('）', ')').Replace(" (", "(");
        return text.EndsWith(')') && (text.StartsWith(english + "(", StringComparison.OrdinalIgnoreCase) && !english.EndsWith(')') ||
            text.EndsWith("(" + english + ")", StringComparison.OrdinalIgnoreCase));
    }

    private static void VerifyRules()
    {
        var english = new Dictionary<string, string> { ["A"] = "Seed", ["B"] = "Seed", ["C"] = "Up", ["D"] = "Up", ["E"] = "Damping" };
        var japanese = new Dictionary<string, string> { ["A"] = "シード", ["B"] = "シード", ["C"] = "上", ["D"] = "上へ", ["E"] = "減衰" };
        var allowed = new Dictionary<string, Allowed> { ["Up"] = new("A direction and a button.", ["上", "上へ"]) };
        Require(Problems(english, japanese, allowed).Count == 0, "one text per name, and an allowed word, pass");
        Require(Problems(english, japanese, new Dictionary<string, Allowed>()).Count == 1, "two texts without a reason are reported");
        Require(Problems(english, new Dictionary<string, string>(japanese) { ["B"] = "たね" }, allowed).Count == 1, "a second text is reported");
        var third = new Dictionary<string, string>(japanese) { ["D"] = "上方向" };
        Require(Problems(english, third, allowed).Count == 1, "a third text of an allowed word is reported");
        Require(Unused(english, third, allowed) is ["'Up': '上へ'"] && Unused(english, japanese, allowed).Length == 0, "a text that is gone is named");
        foreach (var both in new[] { "Damping（減衰）", "減衰 (Damping)", "減衰（Damping）" })
            Require(Problems(english, new Dictionary<string, string>(japanese) { ["E"] = both }, allowed).Count == 1, $"'{both}' is reported");
    }

    /// <summary>Every node, and the inputs of a GPU program that show a Japanese label, are found by the English name.</summary>
    private static void VerifySearch()
    {
        var text = LocalizationService.Shared;
        var (language, nodeLanguage) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == "ja");
            foreach (var definition in GraphNodeDefinition.All)
            {
                var label = text.GetEnglishOrDefault(definition.DisplayNameKey, definition.Name);
                var entry = new NodeCatalogEntryViewModel(definition);
                if (entry.IsPolymorphic) continue; // listed under the name of its family
                foreach (var name in new[] { definition.Name, label })
                    Require(NodeCatalogViewModel.GroupEntries([entry], name).Count == 1, $"'{name}' finds {definition.Kind} in the Japanese editor");
            }
            // #460: a name that people knew before still finds its node, in the language of today.
            foreach (var (kind, former) in new[] { ("CpuParticle", "CPU パーティクル"), ("TopologyCustom", "カスタムトポロジー"), ("ProceduralMaterial", "プロシージャルマテリアル"),
                         ("PointSetConstrain", "点を拘束"), ("PointSetConstraintShape", "拘束の形") })
            {
                var entry = new NodeCatalogEntryViewModel(GraphNodeDefinition.All.Single(definition => definition.Kind.Value == kind));
                Require(NodeCatalogViewModel.GroupEntries([entry], former).Count == 1 && !entry.Name.Contains(former, StringComparison.Ordinal), $"'{former}' finds {kind}, whose name is '{entry.Name}'");
            }
            foreach (var (_, key) in LiberaFx.Converter.Gpu.GpuFinishUniforms.Ports)
                Require(GpuNodeCards.UniformSearchTerms(key).Contains(text.GetEnglishOrDefault("Gpu.Uniform." + key, "?"), StringComparison.Ordinal),
                    $"the kernel's search finds {key} by its English label");
        }
        finally
        {
            text.SelectedLanguage = language;
            text.SelectedNodeLanguage = nodeLanguage;
        }
    }

    private static void VerifyReferences(IReadOnlyDictionary<string, string> english, IReadOnlyDictionary<string, string> japanese)
    {
        var problems = new List<string>();
        foreach (var (language, catalog) in new[] { ("en", english), ("ja", japanese) })
        {
            foreach (var (key, value) in catalog)
            {
                var cursor = 0;
                while (value.IndexOf(LocalizationService.ReferencePrefix, cursor, StringComparison.Ordinal) is var start and >= 0)
                {
                    var end = value.IndexOf(LocalizationService.ReferenceSuffix, start + LocalizationService.ReferencePrefix.Length, StringComparison.Ordinal);
                    if (end < 0)
                    {
                        problems.Add($"{language} '{key}': unclosed '{LocalizationService.ReferencePrefix}'");
                        break;
                    }
                    var target = value[(start + LocalizationService.ReferencePrefix.Length)..end];
                    if (string.IsNullOrWhiteSpace(target) || target.Contains(LocalizationService.ReferencePrefix, StringComparison.Ordinal))
                        problems.Add($"{language} '{key}': malformed reference '[[{target}]]'");
                    else
                    {
                        if (!english.ContainsKey(target))
                            problems.Add($"{language} '{key}': referenced key '{target}' missing in en");
                        if (!japanese.ContainsKey(target))
                            problems.Add($"{language} '{key}': referenced key '{target}' missing in ja");
                    }
                    cursor = end + LocalizationService.ReferenceSuffix.Length;
                }
            }
        }
        if (problems.Count > 0)
            throw new InvalidOperationException($"{problems.Count} invalid translation reference(s):\n" + string.Join("\n", problems));
    }

    private static void VerifyReferenceResolution()
    {
        var en = new Dictionary<string, string>(StringComparer.Ordinal)
        {
            ["Node.A"] = "Node Alpha",
            ["Node.B"] = "ref [[Node.A]]",
            ["Node.OnlyEn"] = "Only English"
        };
        var ja = new Dictionary<string, string>(StringComparer.Ordinal)
        {
            ["Node.A"] = "ノードアルファ",
            ["Node.B"] = "参照 [[Node.A]]"
        };
        var plain = "No bracket references here.";
        Require(ReferenceEquals(LocalizationService.ResolveReferences(plain, ja, en), plain), "plain text without references returns unchanged instance");
        Require(LocalizationService.ResolveReferences("Use [[Node.A]].", ja, en) == "Use ノードアルファ.", "reference resolves from node language catalog");
        Require(LocalizationService.ResolveReferences("Use [[Node.OnlyEn]].", ja, en) == "Use Only English.", "reference falls back to English catalog when absent in node language");
        Require(LocalizationService.ResolveReferences("Nested [[Node.B]].", ja, en) == "Nested 参照 [[Node.A]].", "nested reference inside referenced text is not resolved recursively");
        Require(LocalizationService.ResolveReferences("Missing [[Unknown.Key]].", ja, en) == "Missing Unknown.Key.", "unknown reference shows key without throwing");
        Require(LocalizationService.ResolveReferences("Broken [[Unclosed", ja, en) == "Broken [[Unclosed", "unclosed reference returns literal text without throwing");
    }

    private static IReadOnlyList<NameException> NodeAndPinExceptions() =>
    [
        new("Field.Help.SceneDepth", "Nearest Point", "World Field Scene Depth output pin 'Nearest Point' has no Japanese name and collides with Topology node."),
        new("Field.Help.CollectExternal", "Nearest Point", "World Field external shape output pin 'Nearest Point' has no Japanese name and collides with Topology node."),
        new("MaterialParameters.Own.WorldOffset", "World Position", "Unreal Engine material pin name 'World Position Offset' in MaterialParameters help."),
        new("QualityLod.TransitionTip", "LOD Fade", "Engine shader helper name 'LIBERA LOD Fade helper' in transition tip."),
        new("NodeAvailability.Place.CustomTopology", "Custom Topology", "Graph place name kept in English like World Field and Local Field."),
        new("Modules.Units.PositionStep", "Delta Time", "Module input parameter name written lowercase, not the Delta Time lifecycle node."),
        new("Modules.Units.VelocityStep", "Delta Time", "Module input parameter name written lowercase, not the Delta Time lifecycle node."),
        new("Modules.Inputs.PositionStep", "Delta Time", "Module input parameter name written lowercase, not the Delta Time lifecycle node."),
        new("Modules.Inputs.VelocityStep", "Delta Time", "Module input parameter name written lowercase, not the Delta Time lifecycle node."),
        new("Modules.Inputs.TransformSpawn", "Local Position", "Transform Spawn module input pin label, kept in English."),
        new("Modules.Inputs.MeshShell", "Surface Normal", "Mesh Shell module input pin label, kept in English."),
        new("Modules.NoiseForce.Description", "Particle Age", "Formula notation referencing the CurlNoise particle age term, not the Particle Age procedural node."),
        new("PointSet.Texture.Asset", "Engine texture", "Point Texture option label for choosing an engine texture asset, distinct from Engine Texture node."),
        new("PointSet.Help.Texture", "Engine texture", "Refers to Point Texture's 'Engine texture' option label, distinct from Engine Texture node."),
        new("Collide.Help.CollideBox", "Half size", "Input label of Collide Box, shown in English (Collide.HalfSize)."),
        new("Collide.HalfSize", "Half size", "The input label itself, shown in English with its unit."),
        new("Modules.Units.Billboard", "World Matrix", "Module output label, shown in English; it has no Japanese name."),
        new("Modules.Outputs.Billboard", "World Matrix", "Module output label, shown in English; it has no Japanese name."),
        new("Modules.Parameter.TimeScaleDescription", "Delta Time", "Module input parameter name written lowercase, not the Delta Time lifecycle node."),
        new("Modules.NoiseForce.Description", "Flow speed", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.Inputs.NoiseForce", "Flow speed", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.SphereLocation.Description", "Inner radius", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.SphereLocation.Description", "Inner radius ratio", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.Inputs.SphereLocation", "Inner radius", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.Inputs.SphereLocation", "Inner radius ratio", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.SizeOverLife.Description", "End scale", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.Inputs.SizeOverLife", "End scale", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.KillInBox.Description", "Half size", "Module input label, shown in English; it has no Japanese name."),
        new("Modules.Inputs.KillInBox", "Half size", "Module input label, shown in English; it has no Japanese name.")
    ];

    private static HashSet<string> NodeAndPinDisplayKeys()
    {
        var keys = new HashSet<string>(StringComparer.Ordinal);
        foreach (var definition in GraphNodeDefinition.All)
        {
            if (!string.IsNullOrWhiteSpace(definition.DisplayNameKey)) keys.Add(definition.DisplayNameKey);
            foreach (var port in definition.InputPorts ?? [])
                if (!string.IsNullOrWhiteSpace(port.DisplayNameKey)) keys.Add(port.DisplayNameKey);
            foreach (var port in definition.OutputPorts ?? [])
                if (!string.IsNullOrWhiteSpace(port.DisplayNameKey)) keys.Add(port.DisplayNameKey);
            foreach (var parameter in definition.Parameters)
            {
                if (!string.IsNullOrWhiteSpace(parameter.DisplayNameKey)) keys.Add(parameter.DisplayNameKey);
                foreach (var choice in parameter.Editor?.Choices ?? [])
                    if (!string.IsNullOrWhiteSpace(choice.DisplayNameKey)) keys.Add(choice.DisplayNameKey);
            }
            if (definition.RenderGraph is { } renderGraph)
            {
                foreach (var output in renderGraph.Outputs)
                    if (!string.IsNullOrWhiteSpace(output.DisplayNameKey)) keys.Add(output.DisplayNameKey);
            }
            foreach (var card in definition.RendererCards.Values)
                if (!string.IsNullOrWhiteSpace(card.DisplayNameKey)) keys.Add(card.DisplayNameKey);
        }
        foreach (var enumDefinition in GraphEnumDefinition.All.Values)
        {
            foreach (var value in enumDefinition.Values)
                if (!string.IsNullOrWhiteSpace(value.DisplayNameKey)) keys.Add(value.DisplayNameKey);
        }
        var modulesPath = Path.Combine(AppContext.BaseDirectory, "Assets", "Modules", "manifest.json");
        if (File.Exists(modulesPath))
        {
            using var document = JsonDocument.Parse(File.ReadAllText(modulesPath));
            foreach (var module in document.RootElement.EnumerateArray())
            {
                if (module.TryGetProperty("nameKey", out var nameKey) && !string.IsNullOrWhiteSpace(nameKey.GetString()))
                    keys.Add(nameKey.GetString()!);
                if (module.TryGetProperty("parameters", out var parameters))
                {
                    foreach (var parameter in parameters.EnumerateArray())
                    {
                        if (parameter.TryGetProperty("nameKey", out var paramKey) && !string.IsNullOrWhiteSpace(paramKey.GetString()))
                            keys.Add(paramKey.GetString()!);
                    }
                }
            }
        }
        return keys;
    }

    private static List<string> JapaneseNodeAndPinNameProblems(
        IReadOnlyDictionary<string, string> english,
        IReadOnlyDictionary<string, string> japanese,
        IEnumerable<string> displayKeys,
        IReadOnlyList<NameException> exceptions)
    {
        var problems = new List<string>();
        foreach (var exception in exceptions)
        {
            if (string.IsNullOrWhiteSpace(exception.Reason))
                problems.Add($"Exception ({exception.TextKey}, '{exception.EnglishName}') has no reason.");
        }
        var allowed = exceptions.Select(item => (item.TextKey, item.EnglishName.ToUpperInvariant())).ToHashSet();

        var names = new List<(string Name, Regex Pattern)>();
        var seenNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var nameKey in displayKeys)
        {
            if (!english.TryGetValue(nameKey, out var enName) || !japanese.TryGetValue(nameKey, out var jaName)) continue;
            if (string.Equals(enName, jaName, StringComparison.Ordinal)) continue;
            var trimmed = enName.Trim();
            if (trimmed.Contains('{') || trimmed.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries).Length < 2) continue;
            if (!seenNames.Add(trimmed)) continue;
            names.Add((trimmed, new Regex($@"(?<![A-Za-z0-9_]){Regex.Escape(trimmed)}(?![A-Za-z0-9_])",
                RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)));
        }

        foreach (var (textKey, jaText) in japanese)
        {
            if (textKey.EndsWith(".Search", StringComparison.Ordinal)) continue;
            var textWithoutRefs = ReferenceSpanRegex.Replace(jaText, " ");
            foreach (var (enName, pattern) in names)
            {
                if (!pattern.IsMatch(textWithoutRefs)) continue;
                if (allowed.Contains((textKey, enName.ToUpperInvariant()))) continue;
                problems.Add($"'{textKey}' uses English name '{enName}': {jaText}");
            }
        }
        return problems;
    }

    private static void VerifyJapaneseNodeAndPinRules()
    {
        var english = new Dictionary<string, string>
        {
            ["Node.Translated"] = "Engine Material",
            ["Node.Untranslated"] = "Procedural Material",
            ["Node.OneWord"] = "Time",
            ["Help.Bad"] = "Connect Engine Material here.",
            ["Help.Ref"] = "Connect [[Node.Translated]] here.",
            ["Help.Exception"] = "Uses Engine Material term.",
            ["Help.Untranslated"] = "Connect Procedural Material here.",
            ["Help.OneWord"] = "Connect Time here."
        };
        var japanese = new Dictionary<string, string>
        {
            ["Node.Translated"] = "エンジンマテリアル",
            ["Node.Untranslated"] = "Procedural Material",
            ["Node.OneWord"] = "時間",
            ["Help.Bad"] = "Engine Material をつなぎます。",
            ["Help.Ref"] = "[[Node.Translated]] をつなぎます。",
            ["Help.Exception"] = "Engine Material 用語です。",
            ["Help.Untranslated"] = "Procedural Material をつなぎます。",
            ["Help.OneWord"] = "Time をつなぎます。"
        };
        string[] keys = ["Node.Translated", "Node.Untranslated", "Node.OneWord"];
        Require(JapaneseNodeAndPinNameProblems(english, japanese, keys, [new("Help.Exception", "Engine Material", "Intentional term.")]).Count == 1,
            "unreferenced translated multi-word English node name is reported, while reference, exception, untranslated and one-word names pass");
        Require(JapaneseNodeAndPinNameProblems(english, new Dictionary<string, string>(japanese) { ["Help.Bad"] = "いいテキスト" },
                keys, [new("Help.Exception", "Engine Material", "")]).Count == 1,
            "exception without a reason is reported");
    }

    private static Dictionary<string, string> Catalog(string language)
    {
        var catalog = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var uri in AssetLoader.GetAssets(new Uri("avares://LiberaFx/Assets/Translations"), null)
                     .Where(uri => uri.AbsolutePath.EndsWith("." + language + ".json", StringComparison.Ordinal)))
        {
            using var stream = AssetLoader.Open(uri);
            foreach (var (key, value) in JsonSerializer.Deserialize<Dictionary<string, string>>(stream)!) catalog.Add(key, value);
        }
        return catalog;
    }

    private static void Require(bool condition, string what)
    {
        if (!condition) throw new InvalidOperationException("Translation words: " + what);
    }
}
