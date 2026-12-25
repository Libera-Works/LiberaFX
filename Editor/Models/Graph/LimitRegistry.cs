using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

/// <summary>A limit class: temporary (lifted later), guard (feature not available yet), constraint (real limit).</summary>
public sealed record LimitClassInfo(string Id, string Title, string Summary);

/// <summary>One limit a user can hit (Editor/Assets/Limits/Limits.json, docs/design/limits-and-costs.md).</summary>
public sealed record LimitInfo(string Id, string Class, string Title, string Value, string Behavior, string Description,
    string Fix, IReadOnlyList<string> DiagnosticCodes, int? Count = null);

/// <summary>A statistics counter; Index is its slot in the native statistics (LIBERA_STATISTICS_*).</summary>
public sealed record StatisticsCounterInfo(int Index, string Id, string Kind, string Limit, string Source, string Title);

/// <summary>
/// #128 / #94 section 6: the one registry of limits, read from Editor/Assets/Limits/Limits.json. Compile errors cite it
/// (<see cref="Cite"/>), GPU diagnostics map to it by code, and statistics counters name the limit that caused a drop.
/// </summary>
public static class LimitRegistry
{
    public const string Temporary = "temporary", Guard = "guard", Constraint = "constraint";
    private static readonly Lazy<Definition> Data = new(Load);

    public static IReadOnlyList<LimitClassInfo> Classes => Data.Value.Classes;
    public static IReadOnlyList<LimitInfo> Limits => Data.Value.Limits;
    public static IReadOnlyList<StatisticsCounterInfo> Counters => Data.Value.Counters;

    public static LimitInfo Get(string id) =>
        Data.Value.ById.TryGetValue(id, out var limit) ? limit : throw new KeyNotFoundException($"Unknown limit '{id}'.");

    /// <summary>The number of a limit that code needs. Shaders, Core and the engines have the same one (Tools/Write-LimitsHeader.py).</summary>
    public static int Count(string id) => Get(id).Count ?? throw new KeyNotFoundException($"Limit '{id}' has no count.");

    public static LimitInfo? Find(string id) => Data.Value.ById.GetValueOrDefault(id);

    /// <summary>The limit a compiler diagnostic code stands for (for example RegisterWords), or null.</summary>
    public static LimitInfo? ForDiagnostic(string code) =>
        Limits.FirstOrDefault(limit => limit.DiagnosticCodes.Contains(code, StringComparer.Ordinal));

    public static LimitClassInfo ClassOf(LimitInfo limit) => Classes.First(item => item.Id == limit.Class);

    /// <summary>The citation appended to an error or warning: " [limit field-grid-cells: real constraint]".</summary>
    public static string Cite(string id)
    {
        var limit = Get(id);
        return $" [limit {limit.Id}: {ClassOf(limit).Title.ToLowerInvariant()}]";
    }

    /// <summary>The citation for a GPU diagnostic code, or "" when no limit stands for it.</summary>
    public static string CiteDiagnostic(string code) => ForDiagnostic(code) is { } limit ? Cite(limit.Id) : "";

    private static Definition Load()
    {
        // The copy beside the binaries first (like node definitions), so the compiler runs without the UI's asset loader.
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "Limits", "Limits.json");
        using var stream = File.Exists(path) ? File.OpenRead(path) : BuiltInAssets.Open("Limits", "Limits");
        var file = JsonSerializer.Deserialize<FileJson>(stream, new JsonSerializerOptions { PropertyNameCaseInsensitive = true })
            ?? throw new InvalidDataException("The limit registry is empty.");
        var classes = (file.Classes ?? []).Select(item => new LimitClassInfo(item.Id ?? "", item.Title ?? "", item.Summary ?? "")).ToArray();
        if (!classes.Select(item => item.Id).SequenceEqual([Temporary, Guard, Constraint]))
            throw new InvalidDataException("The limit registry needs the classes temporary, guard and constraint, in that order.");
        var limits = (file.Limits ?? []).Select(item => new LimitInfo(item.Id ?? "", item.Class ?? "", item.Title ?? "",
            item.Value ?? "", item.Behavior ?? "", item.Description ?? "", item.Fix ?? "",
            (IReadOnlyList<string>?)item.DiagnosticCodes ?? [], item.Count)).ToArray();
        var byId = new Dictionary<string, LimitInfo>(StringComparer.Ordinal);
        foreach (var limit in limits)
        {
            if (limit.Id.Length == 0 || limit.Title.Length == 0 || limit.Description.Length == 0 || !byId.TryAdd(limit.Id, limit))
                throw new InvalidDataException($"Limit '{limit.Id}' needs a unique id, a title and a description.");
            if (classes.All(item => item.Id != limit.Class))
                throw new InvalidDataException($"Limit '{limit.Id}' has unknown class '{limit.Class}'.");
        }
        var counters = (file.Counters ?? []).Select((item, index) => new StatisticsCounterInfo(index, item.Id ?? "",
            item.Kind ?? "", item.Limit ?? "", item.Source ?? "", item.Title ?? "")).ToArray();
        foreach (var counter in counters)
            if (counter.Id.Length == 0 || (counter.Limit.Length > 0 && !byId.ContainsKey(counter.Limit)) ||
                counter.Source is not ("runtime" or "engine"))
                throw new InvalidDataException($"Statistics counter '{counter.Id}' needs an id, a known limit and a source.");
        return new(classes, limits, counters, byId);
    }

    private sealed record Definition(IReadOnlyList<LimitClassInfo> Classes, IReadOnlyList<LimitInfo> Limits,
        IReadOnlyList<StatisticsCounterInfo> Counters, IReadOnlyDictionary<string, LimitInfo> ById);

    private sealed class FileJson
    {
        public List<ClassJson>? Classes { get; set; }
        public List<LimitJson>? Limits { get; set; }
        public List<CounterJson>? Counters { get; set; }
    }

    private sealed class ClassJson
    {
        public string? Id { get; set; }
        public string? Title { get; set; }
        public string? Summary { get; set; }
    }

    private sealed class LimitJson
    {
        public string? Id { get; set; }
        public string? Class { get; set; }
        public string? Title { get; set; }
        public string? Value { get; set; }
        public int? Count { get; set; }
        public string? Behavior { get; set; }
        public string? Description { get; set; }
        public string? Fix { get; set; }
        [JsonPropertyName("diagnosticCodes")] public List<string>? DiagnosticCodes { get; set; }
    }

    private sealed class CounterJson
    {
        public string? Id { get; set; }
        public string? Kind { get; set; }
        public string? Limit { get; set; }
        public string? Source { get; set; }
        public string? Title { get; set; }
    }
}
