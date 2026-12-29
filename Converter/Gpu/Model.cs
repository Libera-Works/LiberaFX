using System.Collections.ObjectModel;
using System.Runtime.InteropServices;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

// Matrix (#182): an authoring type for the emitter matrices and the nodes that take them (Decompose Transform,
// Transform Point / Direction). GpuMatrixLowering turns every Matrix into four Float4 rows before packets, so no
// packet, register or attribute ever holds one.
public enum GpuType { Float = 0, Int = 1, UInt = 2, Bool = 3, Float2 = 4, Float3 = 5, Float4 = 6, Quaternion = 7, Matrix = 8 }
public enum KernelStage { Spawn, Update, Render }
public enum FlowKind { Spawn, Update, RenderSprite, RenderStartTexture, ComputePass }
public enum ResourceKind { Texture2D, StorageTexture2D, Buffer, SceneDepth }
public enum GpuSpawnShapeKind { Point, Box, Sphere, Circle }

public sealed record GpuProgram
{
    public int Version { get; init; } = 1;
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool TransformEmitterShape { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public double? SpawnRate { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public uint? InitialBurst { get; init; }
    public string Id { get; init; } = "emitter";
    public uint Capacity { get; init; } = 4096;
    /// <summary>
    /// #213: the system Seed (null = 1, as a CPU Particle's default). With a particle's birth order it makes the particle's
    /// Seed, the same number a CPU particle of the same Seed and order gets (Core's particleSeed, libera_random_particle_seed).
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public uint? Seed { get; init; }
    public List<AttributeDeclaration> Attributes { get; init; } = ParticleAbi.Attributes.ToList();
    public List<ResourceDeclaration> Resources { get; init; } = [];
    /// <summary>Gone with #455; passed over when it is empty.</summary>
    public System.Text.Json.JsonElement? Fields { init => PastFluidForms.RequireEmpty(value); }
    /// <summary>
    /// The effect's Field table (#82 W6-1), set when the effect is compiled: World Field reads lower
    /// to an index in it. Null while authoring (reads then index the Fields they use, in order).
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public List<string>? WorldFields { get; init; }
    /// <summary>
    /// The scope's Point Set table (Attribute Graph order), set when the effect is compiled: Point Set
    /// reads lower to an index in it. Null while authoring.
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public List<string>? PointSets { get; init; }
    public List<KernelGraph> Kernels { get; init; } = [];
    public List<FlowStep> Flow { get; init; } = [];
    /// <summary>The Constraints after Update in the order they run (#108, #469, docs/design/constraints.md), set when the effect is
    /// compiled from the Constraint cards of the particle's stage Connect. Null while authoring.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuConstraintSettings>? Constraints { get; init; }
}
public sealed record AttributeDeclaration(string Id, GpuType Type)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public Guid Key { get; init; }
}
public sealed record ResourceDeclaration
{
    public string Id { get; init; } = "";
    public ResourceKind Kind { get; init; }
    public uint Width { get; init; }
    public uint Height { get; init; }
    /// <summary>Until #455 every resource was saved with this member, most of them empty.</summary>
    public System.Text.Json.JsonElement? FlowMap { init => PastFluidForms.RequireEmpty(value); }
}
public sealed record KernelGraph
{
    public string Id { get; init; } = "";
    public KernelStage Stage { get; init; }
    public List<GpuNode> Nodes { get; init; } = [];
    public List<AttributeWrite> Writes { get; init; } = [];
    /// <summary>#465: this Update stops the Age of particles that stay (GpuStayLowering), so only an Age at the whole Lifetime ends one.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool HoldsAge { get; init; }
    /// <summary>#395: every node and write as <see cref="GpuOwners.Declare(KernelGraph)"/> found them. Each must be accounted for. Not saved.</summary>
    [JsonIgnore]
    public IReadOnlyList<IrNode>? Declared { get; init; }
}
public sealed record GpuCurveKey(double Time, double Value, double InTangent = 0, double OutTangent = 0, int Interpolation = 0);

public sealed record GpuCurveData
{
    public List<GpuCurveKey> Keys { get; init; } = [new(0, 0), new(1, 1)];

    public static GpuCurveData DefaultLinear() => new() { Keys = [new(0, 0), new(1, 1)] };

    public double Evaluate(double time)
    {
        if (Keys.Count == 0) return 0;
        var sorted = Keys.OrderBy(k => k.Time).ToArray();
        if (time <= sorted[0].Time) return sorted[0].Value;
        if (time >= sorted[^1].Time) return sorted[^1].Value;
        for (var i = 0; i < sorted.Length - 1; i++)
        {
            var a = sorted[i];
            var b = sorted[i + 1];
            if (time > b.Time) continue;
            var dt = b.Time - a.Time;
            if (dt <= 1e-9) return b.Value;
            if (a.Interpolation == 2) return a.Value; // Constant/Step
            var u = (time - a.Time) / dt;
            if (a.Interpolation == 1) return a.Value + (b.Value - a.Value) * u; // Linear
            var u2 = u * u;
            var u3 = u2 * u;
            var h00 = 2 * u3 - 3 * u2 + 1;
            var h10 = u3 - 2 * u2 + u;
            var h01 = -2 * u3 + 3 * u2;
            var h11 = u3 - u2;
            return h00 * a.Value + h10 * (a.OutTangent * dt) + h01 * b.Value + h11 * (b.InTangent * dt);
        }
        return sorted[^1].Value;
    }

    /// <summary>#270: the curve baked as a table over its key range (an empty range spans one second).</summary>
    public GpuCurveTable Table(int samples = GpuCurveTable.DefaultSamples, int bits = GpuCurveTable.DefaultBits)
    {
        if (Keys.Count == 0) return GpuCurveTable.Bake(_ => 0, 0, 1, samples, bits);
        return TableOver(Keys.Min(key => key.Time), Keys.Max(key => key.Time), samples, bits);
    }

    /// <summary>The curve baked over a range of its own. Outside its keys the end values hold.</summary>
    public GpuCurveTable TableOver(double start, double end, int samples = GpuCurveTable.DefaultSamples, int bits = GpuCurveTable.DefaultBits)
    {
        var sorted = Keys.OrderBy(k => k.Time).ToArray();
        // Jumps: the end of each Constant segment, and two keys at one time.
        var steps = sorted.Zip(sorted.Skip(1)).Where(pair => pair.First.Interpolation == 2 || pair.Second.Time - pair.First.Time <= 1e-9)
            .Select(pair => pair.Second.Time);
        return GpuCurveTable.Bake(Evaluate, start, end, samples, bits, steps);
    }
}

public sealed record GpuNode
{
    public string Id { get; init; } = "";
    [JsonConverter(typeof(GpuOpJsonConverter))]
    public GpuOp Op { get; init; }
    public GpuType Type { get; init; }
    public List<string> Inputs { get; init; } = [];
    public List<double> Value { get; init; } = [];
    public string? Attribute { get; init; }
    public string? Uniform { get; init; }
    public int? ComponentIndex { get; init; }
    public string? Resource { get; init; }
    public TextSpan? SourceSpan { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuCurveData? Curve { get; init; }
    /// <summary>#270: an F-Curve node's table (a Render Graph F-Curve baked by the editor, FCurveLut); null bakes
    /// <see cref="Curve"/> at <see cref="GpuCurveTable.Resolution"/>.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuCurveTable? CurveTable { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public List<List<double>>? InputDefaults { get; init; }
    /// <summary>#208, Collide and Collide Shape: the radius is half the particle's smaller Size times this factor, instead
    /// of settings.x; null reads settings.x (<see cref="GpuCollideRadius"/>).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public double? RadiusFromSize { get; init; }
    /// <summary>#360, Graph Group: the pin of the group that each input is, as the editor names it (GroupBoundarySchema).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public List<string>? GroupPins { get; init; }
    /// <summary>#395: the node that this one was made from; an author's node is its own. Not saved (<see cref="GpuOwners"/>).</summary>
    [JsonIgnore]
    public IrNode? Owner { get; init; }
    /// <summary>Further nodes that asked for the same value and got this one.</summary>
    [JsonIgnore]
    public IReadOnlyList<IrNode>? AlsoFor { get; init; }
}
public sealed record AttributeWrite(string Id, string Attribute, string Value, TextSpan? SourceSpan = null)
{
    /// <summary>#395: as <see cref="GpuNode.Owner"/>.</summary>
    [JsonIgnore]
    public IrNode? Owner { get; init; }
}
public sealed record FlowStep
{
    public string Id { get; init; } = "";
    public FlowKind Kind { get; init; }
    public string? Kernel { get; init; }
    public string? Resource { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuSpawnShapeSettings? SpawnShape { get; init; }
}
public sealed record GpuSpawnShapeSettings
{
    public GpuSpawnShapeKind Kind { get; init; } = GpuSpawnShapeKind.Point;
    public List<double> HalfExtents { get; init; } = [1, 1, 1];
    public double Radius { get; init; } = 1;
    /// <summary>
    /// #192: the shape of the Attribute Graph the particles come from, by name, in place of <see cref="Kind"/>. The effect's
    /// compiler replaces it (EmitShapeLowering).
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? PointSet { get; init; }
    /// <summary>Where on <see cref="PointSet"/>: "points", "surface", "edge" or "inside".</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Picked { get; init; }
    [JsonIgnore]
    public string Pick => Picked ?? "surface";
}
public sealed record TextSpan(int Start, int Length);
public sealed record GpuDiagnostic(string Code, string Message, string? KernelId = null, string? NodeId = null, string? PinId = null, TextSpan? Span = null);
public sealed class GpuValidationException : Exception
{
    public IReadOnlyList<GpuDiagnostic> Diagnostics { get; }
    public GpuValidationException(IEnumerable<GpuDiagnostic> diagnostics) : this(diagnostics.ToArray()) { }
    private GpuValidationException(GpuDiagnostic[] diagnostics)
        : base("GPU program validation failed" + (diagnostics.Length == 0 ? "." : ": " + string.Join("; ", diagnostics.Take(3).Select(d => $"{d.Code}: {d.Message}"))))
        => Diagnostics = Array.AsReadOnly(diagnostics);
}
public sealed record GpuLimits
{
    public int MaxJsonBytes { get; init; } = 4 * 1024 * 1024;
    public int MaxJsonDepth { get; init; } = 32;
    public int MaxPropertiesPerObject { get; init; } = 32;
    public int MaxKernels { get; init; } = 64;
    public int MaxNodesPerKernel { get; init; } = 4096;
    /// <summary>
    /// Texture slots per program: authored textures and Scene Depth take one each
    /// (GpuSceneDepth.Resources). The kernel binds 4 (kGpuMaxFlowResources; limit gpu-texture-slots).
    /// </summary>
    public int MaxTextureSlots { get; init; } = 4;
    public int MaxFlowSteps { get; init; } = 128;
    public int MaxAttributes { get; init; } = 1024;
    public ulong MaxParticleBytes { get; init; } = 256UL * 1024 * 1024;
    public ulong MaxResourceTexels { get; init; } = 64UL * 1024 * 1024;
}

/// <summary>StructuredBuffer ABI: five 16-byte slots, stride 80, independent of engine.</summary>
[StructLayout(LayoutKind.Explicit, Size = 80)]
public struct LiberaGpuParticle
{
    [FieldOffset(0)] public System.Numerics.Vector4 PositionAge;
    [FieldOffset(16)] public System.Numerics.Vector4 VelocityLifetime;
    [FieldOffset(32)] public System.Numerics.Vector4 Color;
    [FieldOffset(48)] public System.Numerics.Vector4 SizeRotation;
    [FieldOffset(64)] public uint Seed;
    [FieldOffset(68)] public uint Alive;
    [FieldOffset(72)] public uint Spare0;
    [FieldOffset(76)] public uint Spare1;
}
/// <summary>Constant-buffer ABI, 48 bytes. Count bounds Update; Spawn uses start/count within capacity.
/// The host must initially clear particle storage, supply finite uniforms, and dispatch flow order with UAV barriers.</summary>
[StructLayout(LayoutKind.Explicit, Size = 48)]
public struct LiberaGpuUniforms
{
    [FieldOffset(0)] public uint Capacity;
    [FieldOffset(4)] public uint Count;
    [FieldOffset(8)] public uint SpawnStart;
    [FieldOffset(12)] public uint SpawnCount;
    [FieldOffset(16)] public float DeltaTime;
    [FieldOffset(20)] public float Time;
    [FieldOffset(24)] public uint EmitterSeed;
    /// <summary>#213: particles born before this step (mod 2^32); a newborn's id is SpawnTotal + its place in the spawn range + 1.</summary>
    [FieldOffset(28)] public uint SpawnTotal;
    [FieldOffset(32)] public System.Numerics.Vector3 EmitterPosition;
    [FieldOffset(44)] public uint Padding;
}
public static class ParticleAbi
{
    public const int Stride = 80;
    public static IReadOnlyList<AttributeDeclaration> Attributes { get; } = Array.AsReadOnly(new[]
    {
        new AttributeDeclaration("Position", GpuType.Float3), new("Velocity", GpuType.Float3),
        new("Color", GpuType.Float4), new("Size", GpuType.Float2), new("Rotation", GpuType.Float),
        new("Age", GpuType.Float), new("Lifetime", GpuType.Float), new("Alive", GpuType.Bool), new("Seed", GpuType.UInt)
    });
    /// <summary>
    /// The uniforms an authored kernel reads (DSL names, editor Emitter State Input). The emitter matrices are Matrix
    /// values (#182): Emitter Matrix (simulation space to effect world), Emitter Delta Matrix (this frame's emitter
    /// matrix times the previous one's inverse) and the Owner Discontinuity Delta Matrix.
    /// </summary>
    public static IReadOnlyDictionary<string, GpuType> Uniforms { get; } =
        new ReadOnlyDictionary<string, GpuType>(new Dictionary<string, GpuType>
        { ["deltaTime"] = GpuType.Float, ["time"] = GpuType.Float, ["emitterPosition"] = GpuType.Float3,
            // The slot of the particle in the buffer, from 0; a later particle gets it again.
            ["particleId"] = GpuType.Float,
            // #562: the Particle ID, as on the CPU: the number of the birth, from 1.
            [GpuBirthNumber.Uniform] = GpuType.Float,
            // #212: the particle's place among this step's spawns (Spawn; -1 in Update), as the CPU Spawn Index.
            ["spawnIndex"] = GpuType.Float,
            ["emitterMatrix"] = GpuType.Matrix, ["emitterDeltaMatrix"] = GpuType.Matrix,
            ["emitterDeltaPosition"] = GpuType.Float3,
            // #109: the live quality tier, 0 Low .. 4 Cinematic (High when the host provides none). Spawn and Update only.
            ["qualityTier"] = GpuType.Float,
            // #290 Finish State: 1 while the effect is finishing (else 0), effect seconds since Finish, progress 0..1.
            ["isFinishing"] = GpuType.Float, ["timeSinceFinish"] = GpuType.Float, ["finishProgress"] = GpuType.Float,
            // #128: Owner Discontinuity, per frame through the GPU Particle's discontinuity inputs (FieldMappings rows 16-21,
            // docs/design/camera-views.md "Owner discontinuity"): Happened (1 on the frame, else 0), Kind, Distance,
            // Offset (new - previous position) and the Delta Matrix (new x previous^-1), effect space. Spawn and Update only.
            ["discontinuity"] = GpuType.Float, ["discontinuityKind"] = GpuType.Float,
            ["discontinuityDistance"] = GpuType.Float, ["discontinuityOffset"] = GpuType.Float3,
            ["discontinuityDeltaMatrix"] = GpuType.Matrix });

    /// <summary>
    /// #182: the Float4 row uniforms a Matrix uniform lowers to (GpuMatrixLowering). Only lowered kernels read them; the
    /// authoring surface (DSL, editor, MCP) offers the Matrix uniforms instead.
    /// </summary>
    public static IReadOnlyDictionary<string, string[]> MatrixRows { get; } =
        new ReadOnlyDictionary<string, string[]>(new Dictionary<string, string[]>
        {
            ["emitterMatrix"] = ["emitterRow0", "emitterRow1", "emitterRow2", "emitterRow3"],
            ["emitterDeltaMatrix"] = ["emitterDeltaRow0", "emitterDeltaRow1", "emitterDeltaRow2", "emitterDeltaRow3"],
            ["discontinuityDeltaMatrix"] = ["discontinuityDeltaRow0", "discontinuityDeltaRow1", "discontinuityDeltaRow2", "discontinuityDeltaRow3"]
        });

    /// <summary>The type of a uniform an authored or lowered kernel reads: <see cref="Uniforms"/> or a Float4 matrix row.</summary>
    public static bool TryGetUniform(string? uniform, out GpuType type)
    {
        type = GpuType.Float;
        if (uniform is null) return false;
        if (Uniforms.TryGetValue(uniform, out type)) return true;
        if (uniform == GpuBirthNumber.WholeUniform)
        {
            type = GpuType.UInt;
            return true;
        }
        type = GpuType.Float4;
        return MatrixRows.Values.Any(rows => rows.Contains(uniform, StringComparer.Ordinal));
    }

    /// <summary>#128: the uniforms that read the GPU Particle's Owner Discontinuity inputs (FieldMappings rows 16-21).</summary>
    public static bool IsDiscontinuityUniform(string? uniform) =>
        uniform?.StartsWith("discontinuity", StringComparison.Ordinal) == true;

    public static bool IsBuiltinAttribute(string id) => Attributes.Any(a => a.Id == id);
    public static Guid AttributeKey(AttributeDeclaration attribute) => attribute.Key != Guid.Empty ? attribute.Key : new(
        System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes("LiberaGpu.Attribute.v1:" + attribute.Id)).AsSpan(0, 16), true);

    public static int FloatComponentCount(GpuType type) => type switch
    {
        GpuType.Float2 => 2,
        GpuType.Float3 => 3,
        GpuType.Float4 => 4,
        _ => 1
    };

    public static (int FloatStride, IReadOnlyDictionary<string, (int FloatOffset, GpuType Type)> Offsets) ComputeExtendedLayout(
        IEnumerable<AttributeDeclaration> attributes)
    {
        var offsets = new Dictionary<string, (int FloatOffset, GpuType Type)>(StringComparer.Ordinal);
        var cursor = 0;
        foreach (var attr in attributes.Where(a => !IsBuiltinAttribute(a.Id)).OrderBy(a => a.Id, StringComparer.Ordinal))
        {
            offsets[attr.Id] = (cursor, attr.Type);
            cursor += FloatComponentCount(attr.Type);
        }
        return (cursor, offsets);
    }
}
