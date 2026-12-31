namespace LiberaFx.Models.Graph;

public sealed record GraphConversionDefinition(
    string? InputPortId = null, string? OutputPortId = null, string Mode = "explicit");

public sealed record GraphConversionRule(GraphNodeDefinition Node, string? InputPortId,
    string? OutputPortId, string SourceType, string TargetType)
{
    public string Identifier => $"{Node.QualifiedName}[{InputPortId ?? "(default)"} -> {OutputPortId ?? "(default)"}]";
}

public enum GraphConversionStatus { Missing, Unique, Ambiguous }

public sealed record GraphConversionResolution(IReadOnlyList<GraphConversionRule> Candidates)
{
    public GraphConversionStatus Status => Candidates.Count switch
    {
        0 => GraphConversionStatus.Missing,
        1 => GraphConversionStatus.Unique,
        _ => GraphConversionStatus.Ambiguous
    };

    public string Describe() => Status switch
    {
        GraphConversionStatus.Missing => "No explicit conversion is registered for these types.",
        GraphConversionStatus.Unique => $"Insert an explicit conversion node: {Candidates[0].Identifier}.",
        _ => "Ambiguous conversion; explicitly choose a node and its output: " +
             string.Join(", ", Candidates.Select(rule => rule.Identifier)) + "."
    };
}

public sealed class GraphConversionRegistry
{
    public IReadOnlyList<GraphConversionRule> Rules { get; }

    public GraphConversionRegistry(IEnumerable<GraphNodeDefinition> definitions)
    {
        var rules = new List<GraphConversionRule>();
        foreach (var node in definitions)
        {
            ValidateDefinition(node);
            foreach (var conversion in node.Conversions)
                rules.Add(new(node, conversion.InputPortId, conversion.OutputPortId,
                    node.GetInputPortType(conversion.InputPortId)!,
                    node.GetOutputPortType(conversion.OutputPortId)!));
        }
        Rules = Array.AsReadOnly(rules.OrderBy(rule => rule.Identifier, StringComparer.Ordinal).ToArray());
    }

    public GraphConversionResolution Resolve(string sourceType, string targetType) =>
        new(Array.AsReadOnly(Rules.Where(rule =>
            rule.SourceType == sourceType && rule.TargetType == targetType).ToArray()));

    /// <summary>
    /// #361: whether a wire inserts this node by itself: a built-in node whose every conversion is the only one between its two types.
    /// Lists for choosing a node leave it out; the search at the loose end of a wire has it. The matrix nodes stay in the lists: an author
    /// places To 3x3 to drop the translation, not only to make a wire fit.
    /// </summary>
    public bool IsAutomatic(GraphNodeDefinition node) => node.Namespace == "LiberaFx" && node.Conversions.Count > 0 &&
        Rules.Where(rule => rule.Node.Kind == node.Kind).All(rule =>
            !GraphMatrixTypes.IsMatrix(rule.TargetType) && Resolve(rule.SourceType, rule.TargetType).Status == GraphConversionStatus.Unique);

    /// <summary>
    /// Whether every list for choosing a node leaves this one out: a variant of a family of types, another type of an input or
    /// output card, a node for one attribute of a particle, which Particle Stage Input and Particle Stage Output have as a pin, or
    /// Quality Branch: Branch with a Compare of Quality Tier takes its place (#361).
    /// </summary>
    public static bool IsNeverListed(GraphNodeKind kind) => GraphPolymorphism.IsHiddenVariant(kind) || BoundaryTypes.IsVariant(kind) || kind.Value is "GpuParticle" or // #562: a Particle card has Runs on
        "QualityBranch" or
        "CpuParticlePosition" or "CpuParticleVelocity" or "CpuParticleColor" or "CpuParticleSize" or
        "CpuParticleLife" or "CpuParticleAge" or "CpuParticleId" or "CpuParticleSeed" or "CpuParticleStepDelta" or
        "CpuParticleSetPosition" or "CpuParticleSetVelocity" or "CpuParticleSetColor" or
        "CpuParticleSetSize" or "CpuParticleSetLife" or "CpuParticleSetAge";

    /// <summary>What a list for choosing a node offers: one entry for each family of types, and no automatic conversions.</summary>
    public static IEnumerable<GraphNodeDefinition> Offered(IReadOnlyList<GraphNodeDefinition> available)
    {
        var registry = new GraphConversionRegistry(available);
        return available.Where(definition => !IsNeverListed(definition.Kind) && !registry.IsAutomatic(definition));
    }

    public static void ValidateDefinition(GraphNodeDefinition node)
    {
        if (node.Conversions.Count > 32)
            throw new InvalidDataException($"Too many conversion declarations on '{node.QualifiedName}'.");
        var ports = new HashSet<(string?, string?)>();
        foreach (var conversion in node.Conversions)
        {
            if (conversion is null || conversion.Mode != "explicit" ||
                !ports.Add((conversion.InputPortId, conversion.OutputPortId)) ||
                node.GetInputPortCategory(conversion.InputPortId) != GraphPortCategory.Parameter ||
                node.GetOutputPortCategory(conversion.OutputPortId) != GraphPortCategory.Parameter ||
                node.GetInputPortType(conversion.InputPortId) is not { } source ||
                node.GetOutputPortType(conversion.OutputPortId) is not { } target ||
                source == target || source == "Signal" || target == "Signal")
                throw new InvalidDataException(
                    $"Invalid conversion declaration on '{node.QualifiedName}': " +
                    "use distinct parameter types, existing exact port IDs and mode 'explicit'.");
        }
    }
}
