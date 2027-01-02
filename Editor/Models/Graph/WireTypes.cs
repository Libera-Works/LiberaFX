namespace LiberaFx.Models.Graph;

/// <summary>#644: the one rule for the types at the two ends of a wire. The editor asks it before it makes a wire, the compiler and the text form for every wire of a graph.</summary>
public static class WireTypes
{
    /// <param name="takes">The type of the input, once the wires of its node are known.</param>
    /// <param name="polymorphic">Whether the target takes its type from its wires; then a number goes to the pins that spread it.</param>
    public static bool Fits(string gives, string takes, GraphNodeKind target, bool polymorphic, string? port, bool picture) =>
        GraphMatrixTypes.Compatible(gives, takes) || GraphPolymorphism.CanBroadcast(target, polymorphic, port, gives, takes) || picture && PictureGroups.Takes(gives, takes);

    /// <summary>The types that an input can have: of a pin that takes its type from a wire those of its family, of every other pin its own.</summary>
    public static IEnumerable<string> OfInput(GraphNodeKind kind, bool polymorphic, string? port, string type) =>
        polymorphic && port is not null && GraphPolymorphism.TryFamily(kind, out var family) && family.DomainInputs.Contains(port) ? family.Variants.Keys
            : port is not null && GraphNodeDefinition.Find(kind)?.AnyPins.Contains(port) == true ? Converter.Language.ContentText.Widths : [type];

    /// <summary>Whether one of the types that the source can have fits one that the input can have.</summary>
    public static bool MayFit(IEnumerable<string> gives, GraphNodeKind target, bool polymorphic, string? port, string type, bool picture)
    {
        var takes = OfInput(target, polymorphic, port, type).ToArray();
        return gives.Any(given => takes.Any(taken => Fits(given, taken, target, polymorphic, port, picture)));
    }
}
