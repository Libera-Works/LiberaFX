using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#361: Set Material Param is one card; its Type says how many numbers the material parameter has.</summary>
public static class ParticleMaterialWriteSchema
{
    public const string Kind = "CpuParticleSetMaterial", Type = "type", Value = "value";

    public static bool Is(GraphNodeKind kind) => CpuParticleSchema.Name(kind) == Kind;

    public static string TypeOf(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (parameters?.FirstOrDefault(parameter => parameter.Id == Type)?.Value is not { } value) return "Float";
        return value.ValueKind == JsonValueKind.String && value.GetString() is "Float" or "FloatX2" or "FloatX3" or "FloatX4"
            ? value.GetString()! : throw new InvalidDataException("Set Material Param writes a Float, Vector2, Vector3 or Vector4.");
    }

    /// <summary>The parameters without a value of another type than the card's.</summary>
    public static NodeParameterSnapshot[] Fitting(IReadOnlyList<NodeParameterSnapshot> parameters) =>
        [.. parameters.Where(parameter => parameter.Id != Value || parameter.Type == VariableSchema.ParameterType(TypeOf(parameters)))];
}
