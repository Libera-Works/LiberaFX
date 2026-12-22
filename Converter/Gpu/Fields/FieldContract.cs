using System.Text.Json.Serialization;

namespace LiberaFx.Converter.Gpu.Fields;

// Field contract shared by the editor, compilers, packages and MCP. Mirrors the
// native liberafx::field enums (Core/include/liberafx/engine/Fields/LbField.h); numeric
// values are part of the package format. See docs/design/field-core.md.
public enum FieldSemantic { Custom = 0, Velocity = 1, Density = 2, Temperature = 3, Distance = 4, Direction = 5, Tangent = 6, Influence = 7 }
public enum FieldValueType { Scalar = 1, Vector2 = 2, Vector3 = 3, Vector4 = 4 }
public enum FieldUnit { None = 0, Normalized = 1, Metres = 2, MetresPerSecond = 3, Kelvin = 4 }
public enum FieldSampling { Linear = 0, Nearest = 1 }
public enum FieldOutOfBounds { Clamp = 0, Zero = 1, Default = 2 }
public enum FieldTime { CurrentFrame = 0, PreviousFrame = 1 }
/// <summary>Where the values live. GPU fields are never read back for CPU consumers.</summary>
public enum FieldBackend { Gpu = 0, Cpu = 1 }

/// <summary>A provider node and one of its field outputs, e.g. a Fluid 2D producer's "Velocity".</summary>
public sealed record FieldProviderReference(Guid ProducerNodeId, string OutputId);

public sealed record FieldDescriptor
{
    public Guid Id { get; init; }
    public string Name { get; init; } = "";
    public FieldSemantic Semantic { get; init; }
    public FieldValueType ValueType { get; init; } = FieldValueType.Scalar;
    public FieldUnit Unit { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public FieldSampling Sampling { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public FieldOutOfBounds OutOfBounds { get; init; }
    /// <summary>Used by <see cref="FieldOutOfBounds.Default"/>; only the declared components are kept.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public double[]? DefaultValue { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public FieldTime Time { get; init; }
    public FieldBackend Backend { get; init; }
    public FieldProviderReference? Provider { get; init; }
}

public static class FieldContract
{
    public static int Components(FieldValueType type) => type switch
    {
        FieldValueType.Scalar => 1, FieldValueType.Vector2 => 2, FieldValueType.Vector3 => 3, FieldValueType.Vector4 => 4, _ => 0
    };

    /// <summary>Whether semantic, value type and unit agree; matches liberafx::field::validDescriptor.</summary>
    public static bool Agrees(FieldSemantic semantic, FieldValueType type, FieldUnit unit)
    {
        var scalar = type == FieldValueType.Scalar;
        var vector = type is FieldValueType.Vector2 or FieldValueType.Vector3;
        return semantic switch
        {
            FieldSemantic.Custom => Enum.IsDefined(type) && Enum.IsDefined(unit),
            FieldSemantic.Velocity => vector && unit == FieldUnit.MetresPerSecond,
            FieldSemantic.Density => scalar && unit is FieldUnit.Normalized or FieldUnit.Metres or FieldUnit.None,
            FieldSemantic.Temperature => scalar && unit is FieldUnit.Kelvin or FieldUnit.Normalized,
            FieldSemantic.Distance => scalar && unit == FieldUnit.Metres,
            FieldSemantic.Direction or FieldSemantic.Tangent => type == FieldValueType.Vector3 && unit == FieldUnit.None,
            FieldSemantic.Influence => scalar && unit == FieldUnit.Normalized,
            _ => false
        };
    }

    public static IReadOnlyList<GpuDiagnostic> Validate(FieldDescriptor field)
    {
        var diagnostics = new List<GpuDiagnostic>();
        void Add(string code, string message) => diagnostics.Add(new(code, $"Field '{field.Name}': {message}"));
        if (field.Id == Guid.Empty) Add("FieldIdMissing", "a stable id is required.");
        if (string.IsNullOrWhiteSpace(field.Name)) Add("FieldNameMissing", "a name is required.");
        if (!Enum.IsDefined(field.Semantic) || !Enum.IsDefined(field.ValueType) || !Enum.IsDefined(field.Unit) ||
            !Enum.IsDefined(field.Sampling) || !Enum.IsDefined(field.OutOfBounds) || !Enum.IsDefined(field.Time) ||
            !Enum.IsDefined(field.Backend))
            Add("FieldEnumInvalid", "an enum value is not recognised.");
        else if (!Agrees(field.Semantic, field.ValueType, field.Unit))
            Add("FieldUnitMismatch", $"{field.Semantic} cannot be {field.ValueType} in {field.Unit}.");
        if (field.DefaultValue is { } value &&
            (value.Length != Components(field.ValueType) || value.Any(v => !double.IsFinite(v))))
            Add("FieldDefaultInvalid", "the default value needs one finite number per component.");
        if (field.OutOfBounds == FieldOutOfBounds.Default && field.DefaultValue is null)
            Add("FieldDefaultMissing", "out-of-bounds Default needs a default value.");
        if (field.Provider is null) Add("FieldProviderMissing", "a provider is required.");
        return diagnostics;
    }

    /// <summary>Checks a set of fields for duplicate ids and names (names are what DSL code refers to).</summary>
    public static IReadOnlyList<GpuDiagnostic> ValidateAll(IEnumerable<FieldDescriptor> fields)
    {
        var list = fields.ToList();
        var diagnostics = list.SelectMany(Validate).ToList();
        foreach (var id in list.GroupBy(f => f.Id).Where(g => g.Count() > 1 && g.Key != Guid.Empty))
            diagnostics.Add(new("FieldIdDuplicate", $"Field id {id.Key} is used more than once."));
        foreach (var name in list.GroupBy(f => f.Name, StringComparer.Ordinal).Where(g => g.Count() > 1 && g.Key.Length > 0))
            diagnostics.Add(new("FieldNameDuplicate", $"Field name '{name.Key}' is used more than once."));
        return diagnostics;
    }
}

/// <summary>A field output a provider kind can publish, with its fixed contract.</summary>
public sealed record FieldProviderOutput(string OutputId, FieldSemantic Semantic, FieldValueType ValueType, FieldUnit Unit, FieldBackend Backend);

public static class FieldProviders
{
    // Fluid 2D publishes its FieldOutput texture as three fields. Velocity is the
    // in-plane RG velocity; sampled as Vector3 it lies on the producer plane.
    public static readonly IReadOnlyList<FieldProviderOutput> Fluid2D =
    [
        new("Velocity", FieldSemantic.Velocity, FieldValueType.Vector3, FieldUnit.MetresPerSecond, FieldBackend.Gpu),
        new("Density", FieldSemantic.Density, FieldValueType.Scalar, FieldUnit.Normalized, FieldBackend.Gpu),
        new("Temperature", FieldSemantic.Temperature, FieldValueType.Scalar, FieldUnit.Normalized, FieldBackend.Gpu),
    ];

    // Fluid 3D publishes its Published buffer as three volume fields (docs/design/fluid-3d.md §6.1):
    // velocity in effect axes, density, and temperature, sampled trilinearly inside the domain box.
    public static readonly IReadOnlyList<FieldProviderOutput> Fluid3D =
    [
        new("VolumeVelocity", FieldSemantic.Velocity, FieldValueType.Vector3, FieldUnit.MetresPerSecond, FieldBackend.Gpu),
        new("VolumeDensity", FieldSemantic.Density, FieldValueType.Scalar, FieldUnit.Normalized, FieldBackend.Gpu),
        new("VolumeTemperature", FieldSemantic.Temperature, FieldValueType.Scalar, FieldUnit.Normalized, FieldBackend.Gpu),
    ];

    // Flow Map Field: a texture's signed-normalized RG as velocity on two effect axes (lowered to a FlowMap2D resource).
    public static readonly IReadOnlyList<FieldProviderOutput> FlowMap =
    [
        new("FlowVelocity", FieldSemantic.Velocity, FieldValueType.Vector3, FieldUnit.MetresPerSecond, FieldBackend.Gpu),
    ];

    // Ribbon proximity (Topology). Computed on the CPU from the ribbon centre line.
    public static readonly IReadOnlyList<FieldProviderOutput> RibbonProximity =
    [
        new("Influence", FieldSemantic.Influence, FieldValueType.Scalar, FieldUnit.Normalized, FieldBackend.Cpu),
        new("Distance", FieldSemantic.Distance, FieldValueType.Scalar, FieldUnit.Metres, FieldBackend.Cpu),
        new("Direction", FieldSemantic.Direction, FieldValueType.Vector3, FieldUnit.None, FieldBackend.Cpu),
        new("Tangent", FieldSemantic.Tangent, FieldValueType.Vector3, FieldUnit.None, FieldBackend.Cpu),
    ];

    /// <summary>A descriptor for a provider output, ready to name and bind.</summary>
    public static FieldDescriptor Describe(FieldProviderOutput output, Guid producer, string name, Guid? id = null) => new()
    {
        Id = id ?? Guid.NewGuid(), Name = name, Semantic = output.Semantic, ValueType = output.ValueType,
        Unit = output.Unit, Backend = output.Backend, Provider = new(producer, output.OutputId)
    };
}
