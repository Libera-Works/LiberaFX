using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#448: the shape Speeds of the Ease node. It has two inputs that the other shapes do not have: how fast the curve goes at its
/// start and at its end. Core has it as a node of its own (Core/Shared/Vm/Formulas.lsl, EaseSpeeds).</summary>
public static class EaseSchema
{
    public const string PortType = "enum:74305ac1-91b2-4c33-8d44-00000000013a", TypeParameter = "type", StartSpeed = "startSpeed", EndSpeed = "endSpeed";
    /// <summary>Its number in the EasingType enum.</summary>
    public const int Speeds = 31;
    private static readonly Guid SpeedsNode = Guid.Parse("74305ac1-91b2-4c33-8d44-000000000042");

    public static bool Is(GraphNodeKind kind) => kind.Value == "Ease";

    public static bool HasSpeeds(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == TypeParameter) is { Value.ValueKind: JsonValueKind.Number } type && type.Value.GetDouble() == Speeds;

    /// <summary>The node as its card shows it: the two speeds only for the shape that has them.</summary>
    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        !Is(definition.Kind) || HasSpeeds(parameters) ? definition : definition with
        {
            InputPorts = [.. definition.InputPorts!.Where(port => port.Id is not (StartSpeed or EndSpeed))],
            Parameters = [.. definition.Parameters.Where(parameter => parameter.Id is not (StartSpeed or EndSpeed))]
        };

    /// <summary>The node as the CPU runs it.</summary>
    public static GraphNodeDefinition Runtime(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        Is(definition.Kind) && HasSpeeds(parameters) ? definition with { TypeId = SpeedsNode } : Effective(definition, parameters);
}
