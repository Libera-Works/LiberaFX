using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>One entry of LIBERA FX's own list (Core/Shared/MaterialParameters/libera.params.json).</summary>
/// <param name="Sprite">The Sprite Renderers always pass it.</param>
/// <param name="Model">The Model Renderers always pass it.</param>
/// <param name="Fill">The particle attribute of each lane, when a renderer passes it only on request; null = it cannot.</param>
/// <param name="World">#375: a world port, a Float3 the renderer passes on request, converted to the engine's axes.</param>
public sealed record LiberaMaterialParameter(MaterialParameter Parameter, int Channel, bool Sprite, bool Model, IReadOnlyList<string>? Fill, bool World)
{
    /// <summary>A Render Output can ask for it.</summary>
    public bool OnRequest => World || Fill is not null;
}

/// <summary>#300: LIBERA FX's own material parameters, channels 0-19, and the world ports, 24-31 (docs/design/shared-materials.md, section 4).</summary>
public static class LiberaMaterialParameters
{
    public const string Owner = "libera";
    private static readonly Lazy<(MaterialParameterList List, IReadOnlyList<LiberaMaterialParameter> Items)> Loaded = new(Load);
    public static MaterialParameterList List => Loaded.Value.List;
    public static IReadOnlyList<LiberaMaterialParameter> Items => Loaded.Value.Items;

    public static LiberaMaterialParameter? Find(string fullName) =>
        Items.FirstOrDefault(item => List.FullName(item.Parameter) == fullName);

    private static (MaterialParameterList, IReadOnlyList<LiberaMaterialParameter>) Load() => BuiltInAssets.Read("MaterialParameters", "libera.params", Read);

    private static (MaterialParameterList, IReadOnlyList<LiberaMaterialParameter>) Read(Stream stream)
    {
        var file = JsonSerializer.Deserialize<ListFile>(stream, new JsonSerializerOptions(JsonSerializerDefaults.Web)
        { ReadCommentHandling = JsonCommentHandling.Skip }) ?? throw new InvalidDataException("libera.params.json is empty.");
        if (file.SchemaVersion != 1 || file.Owner != Owner || file.Parameters is not { Count: > 0 and <= MaterialParameterList.FirstChannel / MaterialParameterList.Lanes })
            throw new InvalidDataException("libera.params.json: unexpected version, owner or number of parameters.");
        var items = file.Parameters.Select((item, index) => new LiberaMaterialParameter(
            new MaterialParameter(item.Name!, item.Meaning ?? "", item.Lanes, item.Default), item.Channel ?? index * MaterialParameterList.Lanes,
            item.Sprite, item.Model, item.Fill, item.World)).ToArray();
        foreach (var item in items)
            if (item.Fill is { } fill && (fill.Count != MaterialParameterList.Lanes || fill.Any(lane => RenderGraphContract.ParticleAttributeType(lane) != "Float")))
                throw new InvalidDataException($"libera.params.json: '{item.Parameter.Name}' fills its lanes from four Float particle attributes.");
        return (new MaterialParameterList(Owner, items.Select(item => item.Parameter).ToArray()), items);
    }

    private sealed record ListFile(int SchemaVersion, string? Owner, List<Entry>? Parameters);
    private sealed record Entry(string? Name, string? Meaning, List<string>? Lanes, List<float>? Default, bool Sprite = false, bool Model = false, List<string>? Fill = null, int? Channel = null, bool World = false);
}

/// <summary>
/// #300: the material parameters a Sprite or Model Renderer passes to its material per particle. The Render Output lists
/// their full names ("studio.params/Glow, libera.params/ParticleTime"); each becomes a Float4 pin. An unconnected pin is the
/// parameter's default, or, for LIBERA FX's own, the particle's values.
/// </summary>
public static class MaterialParameterPins
{
    public const string Parameter = "materialParameters";
    /// <summary>A renderer's output row holds 64 floats, 19 of them a model's placement and colour.</summary>
    public const int MaximumPerRenderer = 10;

    public sealed record Pin(string FullName, int Channel, RenderGraphOutputDefinition Slot, IReadOnlyList<float> Default);

    public static bool Supports(GraphNodeKind renderer) => IsSprite(renderer) || IsModel(renderer);
    public static bool IsSprite(GraphNodeKind renderer) => GraphNodeDefinition.Find(renderer)?.TypeName is "CpuParticleSpriteDraw" or "GpuParticleSpriteRenderer";
    private static bool IsModel(GraphNodeKind renderer) => GraphNodeDefinition.Find(renderer)?.TypeName is "CpuParticleModelDraw" or "GpuParticleModelRenderer";

    public static string Text(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == Parameter)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() ?? "" : "";

    /// <summary>The full names of a text, in order; empty entries are dropped.</summary>
    public static IReadOnlyList<string> Names(string? text) => string.IsNullOrWhiteSpace(text) ? []
        : text.Split([',', ';', '\n'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);

    /// <summary>The pin id of a full name: the same while the parameter exists, so reordering keeps the wires.</summary>
    public static string PinId(string fullName)
    {
        var slash = fullName.LastIndexOf('/');
        var name = slash < 0 ? fullName : fullName[(slash + 1)..];
        return (fullName.StartsWith(LiberaMaterialParameters.Owner + ".", StringComparison.Ordinal) ? "libera_" : "param_") +
            new string(name.Where(c => char.IsAsciiLetterOrDigit(c) || c == '_').Take(MaterialParameterList.MaximumNameLength).ToArray());
    }

    /// <summary>The pins the editor shows: a name the lists lack keeps its pin (and its wire); compiling refuses it.</summary>
    public static IReadOnlyList<RenderGraphOutputDefinition> Slots(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        Names(Text(parameters)).DistinctBy(PinId).Take(MaximumPerRenderer)
            .Select(name => Find(name)?.Slot ?? Slot(name, new float[MaterialParameterList.Lanes], null)).ToArray();

    /// <summary>The pins of a renderer, checked: every name is in a list, once, and of use to this renderer.</summary>
    public static IReadOnlyList<Pin> Of(GraphNodeSnapshot renderer)
    {
        if (!Supports(renderer.Kind) || renderer.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind.Value == RenderGraphSchema.OutputKind) is not { } output)
            return [];
        var names = Names(Text(output.Parameters));
        if (names.Count > MaximumPerRenderer)
            throw new InvalidDataException($"'{renderer.Name}': a renderer passes at most {MaximumPerRenderer} material parameters.");
        var pins = new List<Pin>();
        foreach (var name in names)
        {
            if (LiberaMaterialParameters.Find(name) is { } own)
            {
                if (IsSprite(renderer.Kind) ? own.Sprite : own.Model)
                    throw new InvalidDataException($"'{renderer.Name}': its material always gets '{name}'; remove it from the Render Output's Material parameters.");
                if (!own.OnRequest)
                    throw new InvalidDataException($"'{renderer.Name}': only a Sprite Renderer has a value for '{name}'.");
            }
            var pin = Find(name) ?? throw new InvalidDataException(
                $"'{renderer.Name}': the material parameter '{name}' is not in the project's list (Project settings, Material parameters).");
            if (pins.Any(item => item.Slot.Id == pin.Slot.Id)) throw new InvalidDataException($"'{renderer.Name}' lists the material parameter '{name}' twice.");
            pins.Add(pin);
        }
        if (IsModel(renderer.Kind)) ModelParticleValues.AddPins(output.Parameters, pins);
        if (pins.Count > MaximumPerRenderer)
            throw new InvalidDataException($"'{renderer.Name}': the particle nodes of its Procedural Material need {pins.Count - names.Count} of the {MaximumPerRenderer} material parameters a renderer passes.");
        return pins;
    }

    /// <summary>One of LIBERA FX's own parameters with other particle values in its lanes (<see cref="ModelParticleValues"/>).</summary>
    internal static Pin Own(string name, IReadOnlyList<string> lanes)
    {
        var own = LiberaMaterialParameters.Items.Single(item => item.Parameter.Name == name);
        var fullName = LiberaMaterialParameters.List.FullName(own.Parameter);
        return new Pin(fullName, own.Channel, Slot(fullName, new float[MaterialParameterList.Lanes], lanes), new float[MaterialParameterList.Lanes]);
    }

    private static Pin? Find(string fullName)
    {
        if (LiberaMaterialParameters.Find(fullName) is { } own)
            return new Pin(fullName, own.Channel, own.World
                ? new(PinId(fullName), fullName, "FloatX3", RenderGraphSpace.None, new RenderGraphOutputDefault(null, new double[3]))
                : Slot(fullName, Values(own.Parameter), own.Fill), Values(own.Parameter));
        var list = MaterialParameterList.Current;
        return list.IndexOf(fullName) is >= 0 and var index
            ? new Pin(fullName, MaterialParameterList.Channel(index), Slot(fullName, Values(list.Parameters[index]), null), Values(list.Parameters[index]))
            : null;
    }

    private static float[] Values(MaterialParameter parameter) =>
        Enumerable.Range(0, MaterialParameterList.Lanes).Select(parameter.DefaultLane).ToArray();

    private static RenderGraphOutputDefinition Slot(string fullName, float[] values, IReadOnlyList<string>? fill) =>
        new(PinId(fullName), fullName, "FloatX4", RenderGraphSpace.None,
            new RenderGraphOutputDefault(null, values.Select(value => (double)value).ToArray()) { Lanes = fill });

    /// <summary>
    /// What a draw's package entry says: each passed parameter with its first channel and its place in the output row, and the
    /// defaults of the project's other parameters below the highest channel (an instance holds every channel up to it).
    /// Null when the renderer passes none. <paramref name="engineMaterial"/>: an Engine Material or an Engine Model's own
    /// materials draw it; only those can read a world port.
    /// </summary>
    public static IReadOnlyList<MaterialParameterPayload>? Payload(GraphNodeSnapshot renderer, IEnumerable<(string Id, int Offset)> outputs, bool engineMaterial)
    {
        var pins = Of(renderer);
        if (pins.Count == 0) return null;
        if (!engineMaterial && pins.FirstOrDefault(pin => LiberaMaterialParameters.Find(pin.FullName) is { World: true }) is { } port)
            throw new InvalidDataException($"'{renderer.Name}': '{port.FullName}' needs an Engine Material that reads it; a Procedural Material has no use for it. Connect an Engine Material, or remove it from the Render Output's Material parameters.");
        var offsets = outputs.ToDictionary(item => item.Id, item => item.Offset, StringComparer.Ordinal);
        var result = pins.Select(pin => new MaterialParameterPayload(pin.FullName, pin.Channel, pin.Default) { Offset = offsets[pin.Slot.Id] }).ToList();
        var list = MaterialParameterList.Current;
        for (var index = 0; index < list.Parameters.Count && MaterialParameterList.Channel(index) < pins.Max(pin => pin.Channel); ++index)
            if (!list.Parameters[index].Retired && pins.All(pin => pin.Channel != MaterialParameterList.Channel(index)))
                result.Add(new(list.FullName(list.Parameters[index]), MaterialParameterList.Channel(index), Values(list.Parameters[index])));
        return result.OrderBy(item => item.Channel).ToArray();
    }
}

/// <summary>One material parameter of a draw in the package; no offset = every instance holds the default.</summary>
public sealed record MaterialParameterPayload(
    [property: System.Text.Json.Serialization.JsonPropertyName("name")] string Name,
    [property: System.Text.Json.Serialization.JsonPropertyName("channel")] int Channel,
    [property: System.Text.Json.Serialization.JsonPropertyName("default")] IReadOnlyList<float> Default)
{
    [System.Text.Json.Serialization.JsonPropertyName("offset"),
        System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public int? Offset { get; init; }
}
