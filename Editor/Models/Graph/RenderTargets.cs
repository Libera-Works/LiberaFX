using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

// Render targets (docs/design/post-process.md §1.2–§1.3, #112). A renderer card does not know where it draws: the
// Target card above it does. Every renderer node stores its Target in the hidden "renderTarget" parameter that the
// definition loader adds to every definition with renderer cards: "" is the Framebuffer, any other value the name
// of a render target slot of the project. The Target cards in the editor group the renderer cards by that value.
// Target card definitions, the known consumers and the default slot list are data: Editor/Assets/RenderTargets.

/// <summary>One channel of a render target slot: what a material author writes there (documentation only).</summary>
public sealed record RenderTargetChannel(string Label = "", string Range = RenderTargetChannel.Unit)
{
    public const string Signed = "signed";
    public const string Unit = "unit";
}

/// <summary>
/// A named screen buffer of the project (post-process.md §1.3). The runtime owns the texture: a game registers
/// one per slot name; an unbound slot skips its renderers and its consumer.
/// </summary>
public sealed record RenderTargetSlot(string Name, IReadOnlyList<RenderTargetChannel> Channels, string Blend,
    IReadOnlyList<double> Clear, bool DepthTest, string? Consumer, string ClearMode = RenderTargetSlot.ClearEveryFrame)
{
    public const string BlendAdd = "Add";
    public const string BlendMax = "Max";
    public const string BlendAlpha = "Alpha";
    /// <summary>dst × src: a fade draws a view-covering quad first with exp(−rate × Δt) (post-process.md §4).</summary>
    public const string BlendMultiply = "Multiply";
    public static readonly IReadOnlyList<string> Blends = [BlendAdd, BlendMax, BlendAlpha, BlendMultiply];

    /// <summary>Cleared to Clear at the start of every frame (the default).</summary>
    public const string ClearEveryFrame = "EveryFrame";
    /// <summary>Kept between frames while something draws into it; cleared once and its consumer skipped when nothing does.</summary>
    public const string ClearInUse = "InUse";
    public static readonly IReadOnlyList<string> ClearModes = [ClearEveryFrame, ClearInUse];
}

/// <summary>A Target card (framebuffer or render texture) as the definition file declares it.</summary>
public sealed record RenderTargetCardDefinition(string Kind, string Name, string? DisplayNameKey, bool Removable, bool PicksSlot);

public static class RenderTargets
{
    public const string ParameterId = "renderTarget";
    /// <summary>
    /// Hidden per-renderer blend override for a Render Texture target (post-process.md §4): "" uses the slot's blend,
    /// otherwise Add, Max, Alpha or Multiply. Ignored under the Framebuffer (the renderer's own blend applies).
    /// </summary>
    public const string BlendParameterId = "targetBlend";
    public const string Framebuffer = "framebuffer";
    public const string RenderTexture = "renderTexture";
    public const int MaximumSlots = 8;
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web)
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
    };
    private static DefinitionFile? _definitions;
    private static IReadOnlyList<RenderTargetSlot>? _current;

    private static DefinitionFile Definitions => _definitions ??= LoadDefinitions();

    /// <summary>The Target cards, Framebuffer first.</summary>
    public static IReadOnlyList<RenderTargetCardDefinition> Cards => Definitions.Cards;
    public static RenderTargetCardDefinition Card(string kind) => Cards.Single(card => card.Kind == kind);
    /// <summary>Post-process materials a slot may name as its consumer (post-process.md §1.5).</summary>
    public static IReadOnlyList<string> Consumers => Definitions.Consumers;
    /// <summary>The slot list of a new project: Distortion (RG signed UV offset, Add, depth test, distortion composite).</summary>
    public static IReadOnlyList<RenderTargetSlot> DefaultSlots => Definitions.DefaultSlots;

    /// <summary>
    /// The active project's slot list: what Target cards offer and what the compiler resolves slot names against.
    /// The editor sets it from the active team project; tools and tests use the default list.
    /// </summary>
    public static IReadOnlyList<RenderTargetSlot> Current
    {
        get => _current ?? DefaultSlots;
        set
        {
            Validate(value);
            _current = value;
        }
    }

    /// <summary>Tests and tools: back to the default list.</summary>
    public static void ResetCurrent() => _current = null;

    public static RenderTargetSlot? FindSlot(string? name) =>
        string.IsNullOrEmpty(name) ? null : Current.FirstOrDefault(slot => slot.Name == name);

    public static bool IsSlotName(string? name) =>
        name is { Length: > 0 and <= 64 } && Regex.IsMatch(name, "^[A-Za-z][A-Za-z0-9_]*$");

    public static void Validate(IReadOnlyList<RenderTargetSlot>? slots)
    {
        if (slots is null) throw new InvalidDataException("A render target slot list is required.");
        if (slots.Count > MaximumSlots)
            throw new InvalidDataException($"A project defines at most {MaximumSlots} render target slots.");
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var slot in slots)
        {
            if (slot is null || !IsSlotName(slot.Name))
                throw new InvalidDataException("A render target slot name starts with a letter and has only letters, digits and '_' (at most 64).");
            if (!names.Add(slot.Name))
                throw new InvalidDataException($"Render target slot '{slot.Name}' is defined twice.");
            if (slot.Channels is not { Count: 4 } || slot.Channels.Any(channel => channel is null ||
                    channel.Label is null || channel.Label.Length > 64 || channel.Label.Any(char.IsControl) ||
                    channel.Range is not (RenderTargetChannel.Signed or RenderTargetChannel.Unit)))
                throw new InvalidDataException($"Render target slot '{slot.Name}' needs four channels (R, G, B, A), each signed or unit.");
            if (!RenderTargetSlot.Blends.Contains(slot.Blend))
                throw new InvalidDataException($"Render target slot '{slot.Name}' blends Add, Max, Alpha or Multiply.");
            if (!RenderTargetSlot.ClearModes.Contains(slot.ClearMode))
                throw new InvalidDataException($"Render target slot '{slot.Name}' clears EveryFrame or InUse.");
            if (slot.Clear is not { Count: 4 } || slot.Clear.Any(value => !double.IsFinite(value) || Math.Abs(value) > 65504))
                throw new InvalidDataException($"Render target slot '{slot.Name}' needs a finite RGBA clear value.");
            if (!string.IsNullOrEmpty(slot.Consumer) && !Consumers.Contains(slot.Consumer))
                throw new InvalidDataException($"Render target slot '{slot.Name}': unknown consumer '{slot.Consumer}'. Known: {string.Join(", ", Consumers)}.");
        }
    }

    public static IReadOnlyList<RenderTargetSlot> ParseSlots(string json)
    {
        var slots = JsonSerializer.Deserialize<List<RenderTargetSlot>>(json, Options)
            ?? throw new InvalidDataException("A render target slot list is empty.");
        Validate(slots);
        return slots;
    }

    public static string SerializeSlots(IReadOnlyList<RenderTargetSlot> slots)
    {
        Validate(slots);
        return JsonSerializer.Serialize(slots, Options);
    }

    /// <summary>The slot a renderer node draws into, or null for the Framebuffer.</summary>
    public static string? Slot(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value is { ValueKind: JsonValueKind.String } value &&
        value.GetString() is { Length: > 0 } slot ? slot : null;

    public static string? Slot(GraphNodeSnapshot node) => Slot(node.Parameters);

    /// <summary>A renderer's blend override for its slot, or null for the slot's own blend.</summary>
    public static string? BlendOverride(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == BlendParameterId)?.Value is { ValueKind: JsonValueKind.String } value &&
        value.GetString() is { Length: > 0 } blend ? blend : null;

    /// <summary>The Target kind of a renderer: framebuffer, or renderTexture when it names a slot.</summary>
    public static string Kind(string? slot) => string.IsNullOrEmpty(slot) ? Framebuffer : RenderTexture;

    /// <summary>
    /// The package's "target" of a renderer entry: {kind:"framebuffer", group, order} or {kind:"renderTexture", slot, order}
    /// (sort-order.md §3: group = the scope's Sort Group index, order = the rank inside the section).
    /// </summary>
    public static RenderTargetPayload Payload(string? slot, string? blend = null, int group = 0, int order = 0) =>
        new(Kind(slot), string.IsNullOrEmpty(slot) ? null : slot, string.IsNullOrEmpty(slot) ? null : blend)
        {
            Group = string.IsNullOrEmpty(slot) ? group : null,
            Order = order
        };

    /// <summary>
    /// A renderer's draw order as the package writes it. The compiler's draw order pass (DrawOrderLowering) has replaced
    /// sortGroup by the group index (a number) and sortOrder by the dense rank; an unlowered node gives group 0.
    /// </summary>
    private static (int Group, int Order) Sort(GraphNodeSnapshot renderer)
    {
        var group = renderer.Parameters?.FirstOrDefault(parameter => parameter.Id == DrawOrder.GroupParameterId)?.Value is
            { ValueKind: JsonValueKind.Number } value && value.TryGetInt32(out var index) && index >= 0 ? index : 0;
        return (group, Math.Max(0, DrawOrder.Order(renderer.Parameters)));
    }

    /// <summary>
    /// Checks a renderer's Target at compile time: the slot must be one of the project's slots, and the renderer must
    /// declare a card that may sit under a Render Texture target (rendererCards.*.targets).
    /// </summary>
    public static RenderTargetPayload Resolve(GraphNodeSnapshot renderer)
    {
        var slot = Slot(renderer);
        var (group, order) = Sort(renderer);
        var levels = DrawLevels.LoweredEntry(renderer);
        if (slot is null) return Payload(null, group: group, order: order) with { Levels = levels };
        var blend = BlendOverride(renderer.Parameters);
        if (blend is not null && !RenderTargetSlot.Blends.Contains(blend))
            throw new InvalidDataException($"Renderer '{renderer.Name}' (node {renderer.Id:D}) overrides its slot blend with '{blend}'; " +
                $"use one of {string.Join(", ", RenderTargetSlot.Blends)}.");
        if (FindSlot(slot) is null)
            throw new InvalidDataException($"Renderer '{renderer.Name}' (node {renderer.Id:D}) draws into render target slot '{slot}', " +
                $"which this project does not define. Known slots: {(Current.Count == 0 ? "none" : string.Join(", ", Current.Select(item => item.Name)))}.");
        var definition = GraphNodeDefinition.Find(renderer.Kind);
        if (definition is not null && !definition.RendererCards.Values.Any(card => card.Accepts(RenderTexture)))
            throw new InvalidDataException($"Renderer '{renderer.Name}' (node {renderer.Id:D}) cannot draw into a Render Texture target; " +
                "move it under the Framebuffer.");
        return Payload(slot, blend, order: order) with { Levels = levels };
    }

    /// <summary>The slot names a set of renderer nodes draws into, in the project's slot order.</summary>
    public static IReadOnlyList<string> UsedSlots(IEnumerable<GraphNodeSnapshot> renderers)
    {
        var used = renderers.Select(Slot).OfType<string>().ToHashSet(StringComparer.Ordinal);
        return Current.Select(slot => slot.Name).Where(used.Contains)
            .Concat(used.Where(name => FindSlot(name) is null).Order(StringComparer.Ordinal)).ToArray();
    }

    /// <summary>
    /// The Target cards of one place (a CPU particle, a GPU particle or a Direct Draw) in display order: the Framebuffer
    /// (null) first when a renderer draws into it, then each Render Texture slot its renderers use, in the project's
    /// slot order; slots the project does not define come last (they fail to compile until defined). A Target exists
    /// while it holds a renderer, so a place with no renderers has no Targets and draws nothing (not an error).
    /// </summary>
    public static IReadOnlyList<string?> TargetOrder(IEnumerable<string?> slotsInUse)
    {
        var all = slotsInUse.ToArray();
        var used = all.OfType<string>().Where(slot => slot.Length > 0).ToHashSet(StringComparer.Ordinal);
        IEnumerable<string?> framebuffer = all.Any(string.IsNullOrEmpty) ? [null] : [];
        return [.. framebuffer, .. Current.Select(slot => slot.Name).Where(used.Contains),
            .. used.Where(name => FindSlot(name) is null).Order(StringComparer.Ordinal)];
    }

    /// <summary>Whether a place still lacks a Framebuffer target (+ Add Target offers it; at most one per place).</summary>
    public static bool FramebufferFree(IEnumerable<string?> slotsInUse) => !slotsInUse.Any(string.IsNullOrEmpty);

    /// <summary>The project's slots that have no Target in this place yet (+ Add Target: at most one per slot).</summary>
    public static IReadOnlyList<RenderTargetSlot> FreeSlots(IEnumerable<string?> slotsInUse)
    {
        var used = slotsInUse.OfType<string>().ToHashSet(StringComparer.Ordinal);
        return Current.Where(slot => !used.Contains(slot.Name)).ToArray();
    }

    /// <summary>A slot's channel summary for a Target card: "R U offset (signed), G V offset (signed)".</summary>
    public static string ChannelSummary(RenderTargetSlot slot)
    {
        string[] names = ["R", "G", "B", "A"];
        return string.Join(", ", slot.Channels.Select((channel, index) => (channel, index))
            .Where(item => item.channel.Label.Length > 0)
            .Select(item => $"{names[item.index]} {item.channel.Label} ({item.channel.Range})"));
    }

    private static DefinitionFile LoadDefinitions()
    {
        // The copy beside the binaries first (like node definitions), so the compiler runs without the UI's asset loader.
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "RenderTargets", "RenderTargets.json");
        using var stream = File.Exists(path) ? File.OpenRead(path) : BuiltInAssets.Open("RenderTargets", "RenderTargets");
        var file = JsonSerializer.Deserialize<DefinitionJson>(stream, Options)
            ?? throw new InvalidDataException("The render target definitions are empty.");
        var cards = (file.Targets ?? []).Select(card => new RenderTargetCardDefinition(card.Kind ?? "", card.Name ?? "",
            card.DisplayNameKey, card.Removable, card.PicksSlot)).ToArray();
        if (cards.Length != 2 || cards[0].Kind != Framebuffer || cards[0].PicksSlot ||
            cards[1].Kind != RenderTexture || !cards[1].PicksSlot || cards.Any(card => string.IsNullOrWhiteSpace(card.Name)))
            throw new InvalidDataException("The render target definitions need a Framebuffer card and a Render Texture card that picks a slot.");
        var definitions = new DefinitionFile(cards, file.Consumers ?? [], []);
        _definitions = definitions;
        var slots = file.DefaultSlots ?? [];
        Validate(slots);
        return definitions with { DefaultSlots = slots };
    }

    private sealed record DefinitionFile(IReadOnlyList<RenderTargetCardDefinition> Cards, IReadOnlyList<string> Consumers,
        IReadOnlyList<RenderTargetSlot> DefaultSlots);

    private sealed class DefinitionJson
    {
        public List<CardJson>? Targets { get; set; }
        public List<string>? Consumers { get; set; }
        public List<RenderTargetSlot>? DefaultSlots { get; set; }
    }

    private sealed class CardJson
    {
        public string? Kind { get; set; }
        public string? Name { get; set; }
        public string? DisplayNameKey { get; set; }
        public bool Removable { get; set; }
        public bool PicksSlot { get; set; }
    }
}

/// <summary>A renderer entry's "target" in a package (post-process.md §2.1).</summary>
public sealed record RenderTargetPayload(
    [property: JsonPropertyName("kind")] string Kind,
    [property: JsonPropertyName("slot"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? Slot,
    [property: JsonPropertyName("blend"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? Blend = null)
{
    /// <summary>The scope's Sort Group index (Framebuffer only; sort-order.md §3).</summary>
    [JsonPropertyName("group"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public int? Group { get; init; }
    /// <summary>The rank inside the section (0..n-1): the Sort Group under the Framebuffer, the slot otherwise.</summary>
    [JsonPropertyName("order")]
    public int Order { get; init; }
    /// <summary>#146/#185 the scope's drawLevels entry this renderer follows (quality-lod.md §4.1); null = every tier and distance.</summary>
    [JsonPropertyName("levels"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public int? Levels { get; init; }
}
