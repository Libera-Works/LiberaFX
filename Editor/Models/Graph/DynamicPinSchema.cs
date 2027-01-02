using System.Globalization;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

public sealed record DynamicPinGroupDefinition(
    string ParameterId,
    bool IsOutput,
    string IdPrefix,
    string NameTemplate,
    string? PortType,
    GraphPortCategory Category,
    int DefaultCount = 2,
    int MinCount = 1,
    int? MaxCount = 32);

public static class DynamicPinSchema
{
    public static string PinId(DynamicPinGroupDefinition group, int index) =>
        group.IdPrefix + index.ToString(CultureInfo.InvariantCulture);

    public static string PinName(DynamicPinGroupDefinition group, int index) =>
        group.NameTemplate
            .Replace("{0}", index.ToString(CultureInfo.InvariantCulture), StringComparison.Ordinal)
            .Replace("{A}", index < 26 ? ((char)('A' + index)).ToString() : (index + 1).ToString(CultureInfo.InvariantCulture), StringComparison.Ordinal)
            .Replace("{C}", ((char)('C' + index)).ToString(), StringComparison.Ordinal) // after fixed pins A and B
            .Replace("{1}", (index + 1).ToString(CultureInfo.InvariantCulture), StringComparison.Ordinal);

    public static int Count(DynamicPinGroupDefinition group, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var stored = parameters?.FirstOrDefault(parameter => parameter.Id == group.ParameterId);
        if (stored is null) return group.DefaultCount;
        if (stored.Type != "int" || stored.Value.ValueKind != JsonValueKind.Number ||
            !stored.Value.TryGetInt32(out var count) || count < group.MinCount ||
            (group.MaxCount is { } maxCount && count > maxCount))
            throw new InvalidDataException(group.MaxCount is { } max
                ? $"Dynamic pin '{group.ParameterId}' requires between {group.MinCount} and {max} pins."
                : $"Dynamic pin '{group.ParameterId}' requires at least {group.MinCount} pins.");
        return count;
    }

    public static string SchemaKey(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (TemporalValueSchema.IsPrevious(definition.Kind)) return TemporalValueSchema.Type(parameters);
        if (definition.Kind.Value == RenderGraphSchema.OutputKind) return RenderGraphSchema.SchemaKey(definition, parameters);
        if (PointAttributeReadSchema.IsNode(definition.Kind)) return PointAttributeReadSchema.SchemaKey(parameters);
        if (RenderParticleCustomSchema.Is(definition.Kind)) return RenderParticleCustomSchema.SchemaKey(parameters);
        if (EaseSchema.Is(definition.Kind)) return EaseSchema.HasSpeeds(parameters) ? "speeds" : "";
        if (VariableSchema.Is(definition.Kind)) return VariableSchema.SchemaKey(parameters);
        if (ParticleAttributeSchema.IsStageCard(definition.Kind) || ParticleAttributeSchema.IsUse(definition.Kind)) return ParticleAttributeSchema.SchemaKey(definition.Kind, parameters);
        if (ParticleMaterialWriteSchema.Is(definition.Kind)) return ParticleMaterialWriteSchema.TypeOf(parameters);
        if (definition.DynamicPins is not { Count: > 0 } groups) return string.Empty;
        return string.Join(",", groups.Select(group => Count(group, parameters).ToString(CultureInfo.InvariantCulture)));
    }

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        definition = RenderParticleCustomSchema.Effective(PointAttributeReadSchema.Effective(
            RenderGraphSchema.Effective(TemporalValueSchema.Effective(definition, parameters), parameters), parameters), parameters);
        definition = EaseSchema.Effective(ParticleAttributeSchema.Effective(VariableSchema.Effective(definition, parameters), parameters), parameters);
        if (ParticleMaterialWriteSchema.Is(definition.Kind)) return VariableSchema.WithType(definition, ParticleMaterialWriteSchema.TypeOf(parameters));
        if (definition.DynamicPins is not { Count: > 0 } groups) return definition;
        var inputs = definition.InputPorts?.ToList();
        var outputs = definition.OutputPorts?.ToList();
        foreach (var group in groups)
        {
            var count = Count(group, parameters);
            var portType = group.PortType ?? definition.PortType;
            if (group.IsOutput)
            {
                outputs ??= [];
                for (var index = 0; index < count; index++)
                    outputs.Add(new GraphOutputPortDefinition(PinId(group, index), PinName(group, index), portType, group.Category));
            }
            else
            {
                inputs ??= [];
                for (var index = 0; index < count; index++)
                    inputs.Add(new GraphInputPortDefinition(PinId(group, index), PinName(group, index), portType, group.Category));
            }
        }
        return definition with
        {
            InputPorts = inputs?.AsReadOnly(),
            OutputPorts = outputs?.AsReadOnly()
        };
    }
}
