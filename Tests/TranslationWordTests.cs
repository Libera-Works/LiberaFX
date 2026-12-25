using System.Text.Json;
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
