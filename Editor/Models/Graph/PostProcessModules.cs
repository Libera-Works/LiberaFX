using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>An Output Property that the engine's post process reads. Module: null for a value about the whole effect.</summary>
/// <param name="ValueType">The Type of the Output Property node (PropertyValueType).</param>
public sealed record PostProcessProperty(string Name, string? Module, string Parameter, string Type, int ValueType);

/// <summary>#526: what an effect can ask for on the screen (Core/Shared/PostProcess/Modules.json, docs/design/post-process.md §2).</summary>
public static class PostProcessModules
{
    /// <summary>Names that begin with this belong to LIBERA FX.</summary>
    public const string Prefix = "PostProcess.";

    private static readonly Lazy<IReadOnlyList<PostProcessProperty>> Loaded = new(() => BuiltInAssets.Read("PostProcess", "Modules", Read));

    public static IReadOnlyList<PostProcessProperty> Properties => Loaded.Value;

    public static PostProcessProperty? Find(string name) => Properties.FirstOrDefault(property => property.Name == name);

    /// <summary>The effect asks for something on the screen with this node, not only for how strong or how far.</summary>
    public static bool Draws(GraphNodeSnapshot node) => node.Kind == GraphNodeKind.OutputProperty &&
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is { ValueKind: JsonValueKind.String } name &&
        Find(name.GetString()!) is { Module: not null };

    /// <summary>Refuses a reserved name that means nothing, stands on another node, or has another type.</summary>
    public static void Check(string name, bool isOutputProperty, int? valueType)
    {
        if (!name.StartsWith(Prefix, StringComparison.Ordinal)) return;
        if (Find(name) is not { } property)
            throw new InvalidDataException($"Names that begin with '{Prefix}' are LIBERA FX's own, and there is no '{name}'. There are: {string.Join(", ", Properties.Select(item => item.Name))}.");
        if (!isOutputProperty) throw new InvalidDataException($"'{name}' is the name of an Output Property of the effect.");
        if (valueType != property.ValueType) throw new InvalidDataException($"The Output Property '{name}' has the Type {property.Type}.");
    }

    private static IReadOnlyList<PostProcessProperty> Read(Stream stream)
    {
        var file = JsonSerializer.Deserialize<ModuleFile>(stream, new JsonSerializerOptions(JsonSerializerDefaults.Web)
        { ReadCommentHandling = JsonCommentHandling.Skip }) ?? throw new InvalidDataException("PostProcess/Modules.json is empty.");
        if (file is not { SchemaVersion: 1, Modules: { Count: > 0 } modules, Effect: { } effect })
            throw new InvalidDataException("PostProcess/Modules.json: unexpected version or content.");
        PostProcessProperty Of(string? module, Entry entry) => new($"{Prefix}{(module is null ? "" : module + ".")}{entry.Name}", module, entry.Name,
            entry.Type == "WorldPosition" ? "World Position" : entry.Type, entry.Type switch
            {
                "Float" => 0, "Color" => 4, "Bool" => 6, "WorldPosition" => 7,
                _ => throw new InvalidDataException($"PostProcess/Modules.json: unknown type '{entry.Type}'.")
            });
        return [.. modules.SelectMany(module => module.Parameters.Select(entry => Of(module.Name, entry))), .. effect.Select(entry => Of(null, entry))];
    }

    private sealed record ModuleFile(int SchemaVersion, List<ModuleEntry>? Modules, List<Entry>? Effect);
    private sealed record ModuleEntry(string Name, List<Entry> Parameters);
    private sealed record Entry(string Name, string Type);
}
