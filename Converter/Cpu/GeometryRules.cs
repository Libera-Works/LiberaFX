using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The values of a Procedural Model's cards that come from attributes (docs/design/values-from-attributes.md): a rule for each card, and
/// how many blocks of four values they read from outside. <see cref="GeometryValueLowering"/> keeps them on the model as a hidden parameter.
/// </summary>
internal sealed record GeometryRules(int OuterBlocks, IReadOnlyList<GeometryRules.Rule> Rules)
{
    /// <summary>A card, a bit for each value of it that the rule gives, and the rule (LFPA).</summary>
    internal sealed record Rule(Guid Card, uint Values, byte[] Program);

    public const string Parameter = "attributeRules";
    public const uint Magic = 0x5647464c; // "LFGV" little-endian
    private const uint Version = 1;
    /// <summary>The most inputs of a model that Core takes, without those of its cards.</summary>
    public const int MaximumOuterBlocks = 64;

    public static string OuterPort(int block) => $"outside_{block}";

    public static GeometryRules? Of(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(value => value.Id == Parameter)?.Value is { ValueKind: JsonValueKind.String } text && text.GetString() is { Length: > 0 } data
            ? JsonSerializer.Deserialize<GeometryRules>(Convert.FromBase64String(data)) : null;

    public NodeParameterSnapshot Saved() =>
        new(Parameter, NodeParameter.BakedDataType, JsonSerializer.SerializeToElement(Convert.ToBase64String(JsonSerializer.SerializeToUtf8Bytes(this))));

    public uint ValuesOf(Guid card) => Rules.FirstOrDefault(rule => rule.Card == card)?.Values ?? 0;

    /// <summary>What follows the steps in the definition of the model (LbVertexRules.h); a row of the graph is a step.</summary>
    public byte[] Encode(IReadOnlyList<GeometryRow> rows)
    {
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
        var ordered = Rules.Select(rule => (Step: rows.ToList().FindIndex(row => row.Id == rule.Card), rule.Program)).OrderBy(rule => rule.Step).ToArray();
        writer.Write(Magic);
        writer.Write(Version);
        writer.Write((uint)OuterBlocks);
        writer.Write((uint)ordered.Length);
        foreach (var (step, program) in ordered)
        {
            writer.Write((uint)step);
            writer.Write((uint)program.Length);
            writer.Write(program);
        }
        return stream.ToArray();
    }
}
