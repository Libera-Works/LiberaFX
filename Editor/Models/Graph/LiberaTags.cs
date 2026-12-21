using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

// Hierarchical tags (world-layers.md §3): "Ki.Goku" is a child of "Ki". Tags are
// chosen from the merged Core + Project tag lists, never typed free-form, so a
// typo or a stray space cannot silently stop two effects from matching.
public static class LiberaTag
{
    public const int MaxLength = 256;
    // Tags under this root belong to the runtime (Derived Fields' own sources); authors cannot choose them.
    public const string InternalRoot = "_libera";

    public static bool IsValid(string? tag) => Error(tag) is null;

    public static string? Error(string? tag)
    {
        if (string.IsNullOrEmpty(tag)) return "A tag cannot be empty.";
        if (tag.Length > MaxLength) return $"A tag is at most {MaxLength} characters.";
        if (Matches(tag, InternalRoot)) return $"Tag '{tag}' is under '{InternalRoot}', which LIBERA FX keeps for itself.";
        foreach (var segment in tag.Split('.'))
        {
            if (segment.Length == 0) return $"Tag '{tag}' has an empty segment.";
            foreach (var c in segment)
                if (!(c is >= 'A' and <= 'Z' or >= 'a' and <= 'z' or >= '0' and <= '9' or '_'))
                    return $"Tag '{tag}' may contain only letters, digits, '_' and '.' (found '{(char.IsWhiteSpace(c) ? "space" : c.ToString())}').";
        }
        return null;
    }

    // A tag matches a query tag when it equals it or is one of its descendants.
    public static bool Matches(string tag, string query) =>
        tag.Length == query.Length ? string.Equals(tag, query, StringComparison.Ordinal)
            : tag.Length > query.Length && tag[query.Length] == '.' && tag.StartsWith(query, StringComparison.Ordinal);

    public static IEnumerable<string> SelfAndParents(string tag)
    {
        for (string? current = tag; current is not null; current = Parent(current)) yield return current;
    }

    public static string? Parent(string tag)
    {
        var dot = tag.LastIndexOf('.');
        return dot < 0 ? null : tag[..dot];
    }
}

public enum LiberaTagQueryMode { Any, All, None }

public sealed record LiberaTagQuery(LiberaTagQueryMode Mode, IReadOnlyList<string> Tags)
{
    public bool Matches(IReadOnlyCollection<string> tags) => Mode switch
    {
        LiberaTagQueryMode.Any => Tags.Any(query => tags.Any(tag => LiberaTag.Matches(tag, query))),
        LiberaTagQueryMode.All => Tags.All(query => tags.Any(tag => LiberaTag.Matches(tag, query))),
        _ => !Tags.Any(query => tags.Any(tag => LiberaTag.Matches(tag, query)))
    };
}

public sealed record LiberaTagEntry(string Tag, string Description, string Source);
public sealed record LiberaTagRedirect(string From, string To, string Source);

// One parsed *.tags.json file. Diagnostics carry the file name and line.
public sealed record LiberaTagList(string Source, IReadOnlyList<LiberaTagEntry> Tags, IReadOnlyList<LiberaTagRedirect> Redirects,
    IReadOnlyList<string> Diagnostics)
{
    public const int SchemaVersion = 1;

    public static LiberaTagList Parse(string source, ReadOnlySpan<byte> json)
    {
        var tags = new List<LiberaTagEntry>();
        var redirects = new List<LiberaTagRedirect>();
        var diagnostics = new List<string>();
        var bytes = json.ToArray();
        int Line(long offset)
        {
            var line = 1;
            for (var index = 0; index < offset && index < bytes.Length; ++index) if (bytes[index] == (byte)'\n') ++line;
            return line;
        }
        void Report(long offset, string message) => diagnostics.Add($"{source}:{Line(offset)}: {message}");
        try
        {
            var reader = new Utf8JsonReader(bytes, new JsonReaderOptions { CommentHandling = JsonCommentHandling.Skip, AllowTrailingCommas = true });
            Expect(ref reader, JsonTokenType.StartObject);
            int? version = null;
            while (Read(ref reader) && reader.TokenType == JsonTokenType.PropertyName)
            {
                var name = reader.GetString();
                Read(ref reader);
                switch (name)
                {
                    case "schemaVersion":
                        version = reader.TokenType == JsonTokenType.Number && reader.TryGetInt32(out var parsed) ? parsed : -1;
                        break;
                    case "tags":
                        ReadArray(ref reader, (ref Utf8JsonReader item, long start, string? tag, string? other) =>
                        {
                            if (LiberaTag.Error(tag) is { } error) Report(start, error);
                            else tags.Add(new LiberaTagEntry(tag!, other ?? string.Empty, source));
                        }, "tag", "description");
                        break;
                    case "redirects":
                        ReadArray(ref reader, (ref Utf8JsonReader item, long start, string? from, string? to) =>
                        {
                            if (LiberaTag.Error(from) is { } fromError) Report(start, "Redirect 'from': " + fromError);
                            else if (LiberaTag.Error(to) is { } toError) Report(start, "Redirect 'to': " + toError);
                            else redirects.Add(new LiberaTagRedirect(from!, to!, source));
                        }, "from", "to");
                        break;
                    default:
                        reader.Skip();
                        break;
                }
            }
            if (version != SchemaVersion) diagnostics.Insert(0, $"{source}: schemaVersion must be {SchemaVersion}.");
        }
        catch (JsonException error)
        {
            diagnostics.Add($"{source}:{(error.LineNumber ?? 0) + 1}: {error.Message}");
        }
        catch (InvalidDataException error)
        {
            diagnostics.Add($"{source}: {error.Message}");
        }
        return new LiberaTagList(source, tags, redirects, diagnostics);

        void ReadArray(ref Utf8JsonReader reader, ItemHandler handler, string first, string second)
        {
            if (reader.TokenType != JsonTokenType.StartArray) throw new InvalidDataException("Expected an array.");
            while (Read(ref reader) && reader.TokenType != JsonTokenType.EndArray)
            {
                var start = reader.TokenStartIndex;
                if (reader.TokenType != JsonTokenType.StartObject) { Report(start, "Expected an object."); reader.Skip(); continue; }
                string? a = null, b = null;
                while (Read(ref reader) && reader.TokenType == JsonTokenType.PropertyName)
                {
                    var name = reader.GetString();
                    Read(ref reader);
                    if (reader.TokenType == JsonTokenType.String && name == first) a = reader.GetString();
                    else if (reader.TokenType == JsonTokenType.String && name == second) b = reader.GetString();
                    else reader.Skip();
                }
                handler(ref reader, start, a, b);
            }
        }
    }

    private delegate void ItemHandler(ref Utf8JsonReader reader, long start, string? first, string? second);

    private static bool Read(ref Utf8JsonReader reader) =>
        reader.Read() ? true : throw new InvalidDataException("The tag list ended unexpectedly.");

    private static void Expect(ref Utf8JsonReader reader, JsonTokenType type)
    {
        if (!reader.Read() || reader.TokenType != type) throw new InvalidDataException("The tag list must be a JSON object.");
    }

    public static string Serialize(IEnumerable<LiberaTagEntry> tags, IEnumerable<LiberaTagRedirect> redirects)
    {
        using var stream = new MemoryStream();
        using (var writer = new Utf8JsonWriter(stream, new JsonWriterOptions { Indented = true }))
        {
            writer.WriteStartObject();
            writer.WriteNumber("schemaVersion", SchemaVersion);
            writer.WriteStartArray("tags");
            foreach (var tag in tags.OrderBy(tag => tag.Tag, StringComparer.Ordinal))
            {
                writer.WriteStartObject();
                writer.WriteString("tag", tag.Tag);
                if (tag.Description.Length > 0) writer.WriteString("description", tag.Description);
                writer.WriteEndObject();
            }
            writer.WriteEndArray();
            var redirectList = redirects.ToArray();
            if (redirectList.Length > 0)
            {
                writer.WriteStartArray("redirects");
                foreach (var redirect in redirectList)
                {
                    writer.WriteStartObject();
                    writer.WriteString("from", redirect.From);
                    writer.WriteString("to", redirect.To);
                    writer.WriteEndObject();
                }
                writer.WriteEndArray();
            }
            writer.WriteEndObject();
        }
        return Encoding.UTF8.GetString(stream.ToArray()) + "\n";
    }
}

// The merged tag registry: union of all lists (later lists win descriptions),
// with implied parents and resolved redirects.
public sealed class LiberaTagRegistry
{
    private readonly Dictionary<string, LiberaTagEntry> _tags;
    private readonly Dictionary<string, string> _redirects;

    public static LiberaTagRegistry Empty { get; } = Merge([]);
    public IReadOnlyList<string> Diagnostics { get; }
    public IReadOnlyCollection<LiberaTagEntry> Entries => _tags.Values;

    private LiberaTagRegistry(Dictionary<string, LiberaTagEntry> tags, Dictionary<string, string> redirects, IReadOnlyList<string> diagnostics)
    {
        _tags = tags;
        _redirects = redirects;
        Diagnostics = diagnostics;
    }

    public static LiberaTagRegistry Merge(IEnumerable<LiberaTagList> lists)
    {
        var tags = new Dictionary<string, LiberaTagEntry>(StringComparer.Ordinal);
        var redirects = new Dictionary<string, (string To, string Source)>(StringComparer.Ordinal);
        var diagnostics = new List<string>();
        foreach (var list in lists)
        {
            diagnostics.AddRange(list.Diagnostics);
            foreach (var entry in list.Tags)
                if (!tags.TryGetValue(entry.Tag, out var existing) || entry.Description.Length > 0 || existing.Description.Length == 0)
                    tags[entry.Tag] = entry;
            foreach (var redirect in list.Redirects) redirects[redirect.From] = (redirect.To, redirect.Source);
        }
        foreach (var tag in tags.Keys.ToArray())
            for (var parent = LiberaTag.Parent(tag); parent is not null; parent = LiberaTag.Parent(parent))
                tags.TryAdd(parent, new LiberaTagEntry(parent, string.Empty, tags[tag].Source));
        var resolved = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var (from, (_, source)) in redirects)
        {
            var seen = new HashSet<string>(StringComparer.Ordinal) { from };
            var target = redirects[from].To;
            while (redirects.TryGetValue(target, out var next))
            {
                if (!seen.Add(target)) { target = string.Empty; break; }
                target = next.To;
            }
            if (target.Length == 0) diagnostics.Add($"{source}: Redirect '{from}' forms a cycle.");
            else if (tags.ContainsKey(from)) diagnostics.Add($"{source}: Redirect '{from}' is also listed as a tag; the redirect wins.");
            if (target.Length > 0) resolved[from] = target;
            if (target.Length > 0 && !tags.ContainsKey(target)) diagnostics.Add($"{source}: Redirect target '{target}' is not a listed tag.");
        }
        foreach (var from in resolved.Keys) tags.Remove(from);
        return new LiberaTagRegistry(tags, resolved, diagnostics);
    }

    public bool Contains(string tag) => _tags.ContainsKey(tag);

    public LiberaTagEntry? Find(string tag) => _tags.GetValueOrDefault(tag);

    // Applies redirects; unknown tags are kept as they are (shown in red, never dropped).
    public string Resolve(string tag) => _redirects.TryGetValue(tag, out var target) ? target : tag;

    public IReadOnlyList<string> Children(string? parent) => _tags.Keys
        .Where(tag => LiberaTag.Parent(tag) == parent)
        .OrderBy(tag => tag, StringComparer.Ordinal)
        .ToArray();

    // Normalizes a stored tag set: redirects applied, duplicates removed, sorted.
    public IReadOnlyList<string> Normalize(IEnumerable<string> tags) => tags
        .Select(Resolve).Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();

    public IReadOnlyList<string> Unknown(IEnumerable<string> tags) => tags.Select(Resolve).Where(tag => !Contains(tag)).Distinct().ToArray();
}
