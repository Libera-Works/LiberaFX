using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>A number of a Field that a node can give (world_field::Number in LbWorldField.h).</summary>
public enum WorldFieldNumber : byte
{
    Radius = 1, Strength, Offset, Extent, Shell, Growth, Delay, Direction, Duration, Linger, Forget, Flow, Swirl, Hover, Frequency, Octaves,
    Speed, Seed, End, Falloff, Decay, Diffusion, FullDensity, Seconds, Blend, ShapeSmooth, ShapeCenter, ShapeRotation, ShapeSize
}

/// <summary>Node: the end of the wire in the graph that owns the Field. Card: what the author wired, for a note about its value.</summary>
public sealed record WorldFieldLiveNumber(WorldFieldNumber Number, Guid Node, Guid Card);

// The numbers of Fields that change during play (docs/design/field-inputs.md): LocalFieldLowering takes the nodes that give them out of
// the Field graph and leaves the names of the wired pins on the card; the row of the table lists them with the ids of their ends.
public sealed partial record WorldFieldTable
{
    private const string WiredParameter = "liberafxWiredNumbers"; // compile time only
    private static readonly (string, WorldFieldNumber) Radius = ("radius", WorldFieldNumber.Radius), Strength = ("strength", WorldFieldNumber.Strength),
        Offset = ("offset", WorldFieldNumber.Offset), Direction = ("direction", WorldFieldNumber.Direction);

    private static readonly Dictionary<string, Dictionary<string, WorldFieldNumber>> Numbers = new[]
    {
        ("WorldFieldPublishAttractor", new[] { Radius, Strength, Offset, Direction, ("extent", WorldFieldNumber.Extent), ("shell", WorldFieldNumber.Shell),
            ("growth", WorldFieldNumber.Growth), ("delay", WorldFieldNumber.Delay), ("duration", WorldFieldNumber.Duration), ("linger", WorldFieldNumber.Linger) }),
        ("WorldFieldCollectParticles", [Radius, Offset, ("forget", WorldFieldNumber.Forget)]),
        ("WorldFieldCollectExternal", [Radius, Strength]),
        ("WorldFieldCollectFluids", [Strength]),
        (CompositeKind, [("blend", WorldFieldNumber.Blend)]),
        (CarryKind, [("seconds", WorldFieldNumber.Seconds)]),
        (ProceduralKind, [Radius, Strength, Offset, ("frequency", WorldFieldNumber.Frequency), ("octaves", WorldFieldNumber.Octaves), ("speed", WorldFieldNumber.Speed),
            ("seed", WorldFieldNumber.Seed), ("end", WorldFieldNumber.End), ("falloff", WorldFieldNumber.Falloff)]),
        (DerivedKind, [Radius, Strength, ("flow", WorldFieldNumber.Flow), ("swirl", WorldFieldNumber.Swirl)]),
        (LineVelocityKind, [Radius, Strength]),
        (SimulationKind, [Strength, Offset, ("decay", WorldFieldNumber.Decay), ("diffusion", WorldFieldNumber.Diffusion)]),
        (SdfKind, [Radius, Strength, Offset, Direction, ("hover", WorldFieldNumber.Hover)]),
        (SdfShapeKind, [("smooth", WorldFieldNumber.ShapeSmooth), ("center", WorldFieldNumber.ShapeCenter), ("rotation", WorldFieldNumber.ShapeRotation), ("size", WorldFieldNumber.ShapeSize)]),
        (GatherKind, [Strength, ("fullDensity", WorldFieldNumber.FullDensity)]),
        ("Fluid2D", [(FluidStrengthParameter, WorldFieldNumber.Strength)]),
        ("Fluid3D", [(FluidStrengthParameter, WorldFieldNumber.Strength)]),
        (FluidRowKind, [(FluidStrengthParameter, WorldFieldNumber.Strength)])
    }.ToDictionary(item => item.Item1, item => item.Item2.ToDictionary(number => number.Item1, number => number.Item2, StringComparer.Ordinal), StringComparer.Ordinal);

    /// <summary>The pins of a card in a Field graph that take a number.</summary>
    public static IReadOnlyCollection<string> NumberPins(string kind) => Numbers.TryGetValue(kind, out var pins) ? pins.Keys : [];
    public static bool IsNumberPin(string kind, string? pin) => pin is not null && Numbers.TryGetValue(kind, out var pins) && pins.ContainsKey(pin);

    /// <summary>Why a number of a Field card has no pin; null when it has one, or is no number of such a card.</summary>
    public static string? FixedNumber(string kind, string? parameter) => Fixed(kind, parameter)?.Reason;
    /// <summary>The same for the Inspector: the end of a text key (Field.Fixed.*).</summary>
    public static string? FixedNumberKey(string kind, string? parameter) => Fixed(kind, parameter)?.Key;

    private static (string Key, string Reason)? Fixed(string kind, string? parameter) => (kind, parameter) switch
    {
        (SimulationKind or GatherKind, "extent" or "cell") => ("Memory", "it sets how much memory the grid takes, which is fixed when the effect starts."),
        (GatherKind, "offset") => ("Place", "the place of this grid is fixed when the effect starts."),
        ("WorldFieldCollectParticles" or "WorldFieldCollectFields" or "WorldFieldCollectExternal" or "WorldFieldCollectFluids", "maxSources") =>
            ("Memory", "it sets how much memory the Field takes, which is fixed when the effect starts."),
        ("WorldFieldSceneDepth", "thickness") => ("Program", "the programs on the GPU that read the depth are made with this number."),
        (SimulationKind, "bakeSeconds" or "bakeFps") or (SdfKind, "bakeResolution" or "bakeMeshUnit") or
            (SdfShapeKind, "cells" or "thickness") or ("FlowMapField", "bakeTime" or "bakeHeight" or "bakeResolution") => ("Bake", "it is a setting of the bake, which is done before the effect plays."),
        _ => null
    };

    /// <summary>The card without the numbers in the boxes of its wired pins, which say nothing any more.</summary>
    internal static GraphNodeSnapshot WithWired(GraphNodeSnapshot card, IReadOnlyCollection<string> pins) => card with
    {
        Parameters = [.. (card.Parameters ?? []).Where(parameter => !pins.Contains(parameter.Id)),
            new NodeParameterSnapshot(WiredParameter, "string", JsonSerializer.SerializeToElement(string.Join(' ', pins.Order(StringComparer.Ordinal))))]
    };

    internal static Guid NumberNode(Guid card, string pin) => CpuEmitterMatrixLowering.Id(card, "field-number-" + pin);

    private static bool IsWired(GraphNodeSnapshot card, string pin) => Text(card, WiredParameter).Split(' ').Contains(pin);

    private static IReadOnlyList<WorldFieldLiveNumber> Wired(GraphNodeSnapshot card) => Text(card, WiredParameter) is not { Length: > 0 } pins ? []
        : pins.Split(' ').Select(pin => new WorldFieldLiveNumber(Numbers[card.Kind.Value][pin], NumberNode(card.Id, pin), card.Id)).ToArray();

    private static WorldFieldDefinition WithLive(WorldFieldDefinition row, GraphNodeSnapshot card) => row with
    {
        // What the boxes of these say does nothing either.
        Live = Wired(card).Where(live => live.Number switch
        {
            WorldFieldNumber.Forget => row.Memory,
            WorldFieldNumber.Decay or WorldFieldNumber.Diffusion => row.Simulation?.Solver != WorldFieldSolver.Baked,
            WorldFieldNumber.Blend or WorldFieldNumber.Seconds => false, // on the step, which other rows take over
            _ => true
        }).ToArray()
    };

    // LbCpuParticlePackage.cpp readLiveNumbers.
    private static void WriteLive(BinaryWriter writer, WorldFieldDefinition field)
    {
        var all = field.LiveNumbers().ToArray();
        writer.Write(checked((byte)all.Length));
        Span<byte> id = stackalloc byte[16];
        foreach (var (live, index) in all)
        {
            writer.Write((byte)live.Number);
            writer.Write((byte)index);
            live.Node.TryWriteBytes(id, bigEndian: true, out _);
            writer.Write(id);
            live.Card.TryWriteBytes(id, bigEndian: true, out _);
            writer.Write(id);
        }
    }
}
