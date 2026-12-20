using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

public sealed record ProceduralModifier
{
    public Guid Id { get; init; } = Guid.NewGuid();
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Name { get; init; }
    public int Kind { get; init; }
    public int Axis { get; init; } = 1;
    public uint Flags { get; init; } = 1;
    public uint Count { get; init; } = 1;
    public uint Seed { get; init; } = 1;
    public float[] Values { get; init; } = new float[16];
}

public sealed record ProceduralPixelOperation
{
    public Guid Id { get; init; } = Guid.NewGuid();
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Name { get; init; }
    public uint Kind { get; init; }
    public uint InputA { get; init; }
    public uint InputB { get; init; }
    public uint Seed { get; init; } = 1;
    public string? ParameterName { get; init; }
    public int ParameterWidth { get; init; } = 1;
    /// <summary>
    /// What renderer links name a Particle Param by (<see cref="ParticleMaterialBinding.ParameterId"/>). A copied
    /// material keeps it while its nodes get new ids, so a particle wired to the copy keeps its links. Empty = the id.
    /// </summary>
    [JsonIgnore] public Guid LinkId { get; init; }
    [JsonIgnore] public Guid Link => LinkId == Guid.Empty ? Id : LinkId;
    /// <summary>One bit for each value that is a pin of the Texture or Material node ("Expose as pin").</summary>
    [JsonIgnore] public uint Exposed { get; init; }
    public float[] Values { get; init; } = new float[12];
}

/// <summary>
/// One channel (R, G, B or A) of a Procedural Material's output (post-process.md §1.4): an operation's value channel
/// (Register 1..n, Channel 0..3) or, without a register, a constant. Values may be signed.
/// </summary>
public sealed record ProceduralOutputChannel
{
    public uint? Register { get; init; }
    public int Channel { get; init; }
    public float Constant { get; init; }
}

/// <summary>Versioned authoring data. Resource identities live on graph edges, never numeric VM handles.</summary>
public sealed record ProceduralRecipe
{
    public int Version { get; init; } = 1;
    public int Shape { get; init; } = 16;
    public uint SegmentsU { get; init; } = 32;
    public uint SegmentsV { get; init; } = 8;
    public float[] Size { get; init; } = [1, 1, 1];
    public float InnerRadius { get; init; } = .6f;
    public float SweepDegrees { get; init; } = 360;
    public float Turns { get; init; } = 2;
    public float TubeRadius { get; init; } = .1f;
    public uint PivotMode { get; init; }
    public float[] Pivot { get; init; } = [0, 0, 0];
    public uint PivotVertex { get; init; }
    public bool Capped { get; init; } = true;
    public bool AnimatedBase { get; init; }
    public ProceduralModifier[] Modifiers { get; init; } = [];
    public int Resolution { get; init; } = 256;
    public ProceduralPixelOperation[] Operations { get; init; } = [];
    public uint OutputRegister { get; init; }
    public string Blend { get; init; } = "alpha";
    public bool DoubleSided { get; init; } = true;
    public float Emission { get; init; } = 1;
    /// <summary>
    /// Procedural Material RGBA output mapping (post-process.md §1.4): R, G, B, A each from an operation's channel or
    /// a constant. Null is the colour of the Output operation (the Framebuffer behaviour). The compiler lowers it to
    /// one Output Channels operation (kind 46) at the end of the program.
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public ProceduralOutputChannel[]? OutputChannels { get; init; }
}

public static class ProceduralResourceSchema
{
    public const string ModelId = "89e9b18d-9ea2-48c0-bb26-a89000000001";
    public const string TextureId = "89e9b18d-9ea2-48c0-bb26-a89000000002";
    public const string MaterialId = "89e9b18d-9ea2-48c0-bb26-a89000000003";
    public const int MaximumRecipeCharacters = 64 * 1024;
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web)
    {
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow
    };
    public static readonly string[] ShapeNames = ["Ribbon", "Slash", "Spiral", "Wave", "Ring", "Arc", "Disk", "Torus",
        "Cylinder", "Cone", "Flare", "Sphere", "Hemisphere", "Capsule", "Plane", "Box", "Cross", "Spike", "Leaf",
        "Swirl", "FlameRing", "DoubleHelix", "Coil", "Knot"];
    public static readonly string[] ModifierNames = ["Twist", "Bend", "Taper", "Wave", "Swirl", "Noise", "Round",
        "Inflate", "Transform", "Mirror", "Array", "Subdivide", "Solidify"];
    public static readonly string[] PixelNames = ["UV", "Constant", "Time", "TransformUV", "Linear", "Radial", "Ring",
        "Stripes", "Checker", "ValueNoise", "GradientNoise", "Cellular", "CellEdges", "Fractal", "Ridged", "Curl",
        "WarpUV", "Add", "Multiply", "Subtract", "Min", "Max", "Lerp", "Power", "Saturate", "Invert", "Smoothstep",
        "ColorRamp", "Channel", "AlphaMask", "TextureSample", "Output", "NormalMap",
        "ParticleNormalizedAge", "ParticleAge", "ParticleLife", "ParticleSeed", "ParticleColor", "ParticleParam", "FlipbookUV", "ComposeVector2", "ComposeVector3", "ComposeVector4",
        // 43-45: the sprite renderer's flipbook (sprite-materials.md): the texture at the current cell crossfaded with
        // the next, one cell's UV, and the flipbook values (phase, frame position, frame count, blend).
        "SpriteFlipbook", "SpriteFlipbookUV", "SpriteTime",
        // 46: the RGBA output mapping (compiler-generated, never authored); 47: the shock-wave ring offset of
        // builtin:distortion-ring (Shader SDK module Distortion).
        "OutputChannels", "DistortionRing",
        // 48-49: soft particles (soft-particles.md): fade where the scene's depth is near behind the pixel, and fade
        // near the camera. 1 where the engine cannot see the scene (CPU preview, texture bakes, render targets).
        "DepthFade", "CameraFade",
        // 50: the draw's LOD transition in the view it is drawn in (quality-lod.md 8.2.9): fade, progress, direction, 0.
        // 1, 1, 0 where nothing switches (CPU preview, texture bakes, render targets).
        "LodFade"];
    public const uint OutputChannelsKind = 46;
    public const uint DistortionRingKind = 47;
    public const uint DepthFadeKind = 48;
    public const uint CameraFadeKind = 49;
    public const uint LodFadeKind = 50;
    /// <summary>The compiler's Output Channels operation: a fixed stage id, distinct from every authored one.</summary>
    public static readonly Guid OutputChannelsId = new("89e9b18d-9ea2-48c0-bb26-a890000000f0");
    /// <summary>Operations a user can add from the palette (the compiler's Output Channels is not one).</summary>
    public static bool IsAuthorable(uint kind) => kind != OutputChannelsKind;
    /// <summary>Pixel operations that read particle or sprite data: Procedural Material only.</summary>
    public static bool IsMaterialOnly(uint kind) => kind is 30 or >= 33 and <= 39 or >= 43 and <= 45 or DepthFadeKind or CameraFadeKind or LodFadeKind;
    /// <summary>Pixel operations that sample one of the material's texture slots (values[0]).</summary>
    public static bool SamplesTexture(uint kind) => kind is 30 or 43;
    public static bool IsPixelSource(uint kind) => kind is 0 or 1 or 2 or >= 33 and <= 38 or 45 or OutputChannelsKind or LodFadeKind;
    public static bool IsPixelBinary(uint kind) => kind is 16 or >= 17 and <= 22 or 29 or >= 39 and <= 42;
    public static int PixelInputCount(uint kind) => IsPixelSource(kind) ? 0 : kind == 42 ? 4 : kind == 41 ? 3 : IsPixelBinary(kind) ? 2 : 1;
    // Compose3/4 retain the 64-byte native ABI: values[0/1] hold Z/W source registers.
    public static uint PixelInput(ProceduralPixelOperation op, int component) => component switch
    {
        0 => op.InputA, 1 => op.InputB, 2 or 3 => (uint)op.Values[component - 2],
        _ => throw new ArgumentOutOfRangeException(nameof(component))
    };
    public static ProceduralPixelOperation WithPixelInput(ProceduralPixelOperation op, int component, uint source)
    {
        if (component == 0) return op with { InputA = source };
        if (component == 1) return op with { InputB = source };
        if (component is < 2 or > 3) throw new ArgumentOutOfRangeException(nameof(component));
        var values = (float[])op.Values.Clone(); values[component - 2] = source;
        return op with { Values = values };
    }
    /// <summary>Registers an Output Channels operation reads (values[0..3]; -1 is a constant channel).</summary>
    public static IEnumerable<uint> OutputChannelRegisters(ProceduralPixelOperation op) =>
        op.Kind == OutputChannelsKind ? op.Values.Take(4).Where(value => value >= 0).Select(value => (uint)value) : [];
    public static ProceduralPixelOperation MapPixelInputs(ProceduralPixelOperation op, Func<uint, uint> map)
    {
        if (op.Kind == OutputChannelsKind)
        {
            var mapped = (float[])op.Values.Clone();
            for (var c = 0; c < 4; ++c) if (mapped[c] >= 0) mapped[c] = map((uint)mapped[c]);
            return op with { InputA = 0, InputB = 0, Values = mapped };
        }
        var count = PixelInputCount(op.Kind);
        var result = op with { InputA = count > 0 ? map(op.InputA) : 0, InputB = count > 1 ? map(op.InputB) : 0 };
        for (var c = 2; c < count; ++c) result = WithPixelInput(result, c, map(PixelInput(op, c)));
        return result;
    }
    public static string? Name(GraphNodeKind kind) => kind.Value switch
    {
        ModelId or "ProceduralModel" => "ProceduralModel",
        TextureId or "ProceduralTexture" => "ProceduralTexture",
        MaterialId or "ProceduralMaterial" => "ProceduralMaterial",
        _ => null
    };
    public static bool IsMetadata(GraphNodeKind kind) => Name(kind) is not null;
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node => IsMetadata(node.Kind) ||
        node.ChildGraph is { } child && Contains(child));
    public static string Port(Guid stage, int block) => $"stage_{stage:N}_{block}";
    public static string ScalarPort(Guid stage, int index) => $"stage_{stage:N}_p{index}";
    public static bool TryParseScalarPort(string? portId, out Guid stageId, out int index)
    {
        stageId = default;
        index = -1;
        if (portId is null || !portId.StartsWith("stage_", StringComparison.Ordinal)) return false;
        var sep = portId.IndexOf("_p", 6, StringComparison.Ordinal);
        return sep == 38 && Guid.TryParseExact(portId.AsSpan(6, 32), "N", out stageId) &&
            int.TryParse(portId.AsSpan(sep + 2), out index) && index is >= 0 and < 16;
    }
    public static string Encode(ProceduralRecipe recipe) => JsonSerializer.Serialize(recipe, JsonOptions);
    public static ProceduralPixelOperation CreatePixel(uint kind, uint input) => CreatePixel(kind, input, null);
    public static ProceduralPixelOperation CreatePixel(uint kind, uint input, IEnumerable<ProceduralPixelOperation>? existing)
    {
        var p = new float[12];
        switch (kind)
        {
            case 1: p[0] = p[1] = p[2] = p[3] = 1; break;
            case 3: p[0] = p[1] = 1; p[5] = p[6] = .5f; break;
            case 4: p[0] = 1; break;
            case 5: p[0] = p[1] = .5f; p[2] = 2; break;
            case 6: p[0] = p[1] = .5f; p[2] = .35f; p[3] = .05f; p[4] = .02f; break;
            case 7: p[0] = 8; break;
            case >= 8 and <= 15:
                p[0] = p[1] = 8;
                if (kind >= 9) { p[2] = .1f; p[3] = .05f; }
                if (kind is 13 or 14) { p[4] = 4; p[5] = .5f; }
                break;
            case 16: p[0] = .1f; p[1] = .5f; break;
            case 22: p[0] = .5f; break;
            case 23: p[0] = 2; break;
            case 26: p[1] = 1; break;
            case 27: p[4] = p[5] = p[6] = p[7] = p[9] = 1; break;
            case 32: p[0] = 2; p[1] = .005f; p[2] = 0; break;
            case 38: p[2] = 1; break;
            case 39: p[0] = p[1] = p[2] = 1; break;
            case DistortionRingKind: p[0] = .65f; p[1] = .25f; p[2] = .03f; break;
            case DepthFadeKind: p[0] = .5f; break;
            case CameraFadeKind: p[0] = .2f; p[1] = .5f; break;
        }
        var name = "Parameter";
        if (kind == 38 && existing is not null)
        {
            var names = existing.Where(op => op.Kind == 38).Select(op => op.ParameterName).ToHashSet(StringComparer.Ordinal);
            for (var suffix = 2; names.Contains(name); ++suffix) name = "Parameter" + suffix;
        }
        return new() { Kind = kind, InputA = input, Values = p, ParameterName = kind == 38 ? name : null };
    }
    public static ProceduralRecipe Default(string kind) => kind == "ProceduralModel" ? new() { Shape = 14 } :
        kind == "ProceduralMaterial" ? new()
        {
            Operations = [new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000014"), Kind = 30, Values = new float[12] }],
            OutputRegister = 1
        } : new()
    {
        // An untouched producer can be read repeatedly before any recipe is
        // persisted. Its local stage identities must already be stable.
        Operations = [
            new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000011"), Kind = 5, Values = [.5f, .5f, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0] },
            new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000012"), Kind = 25, InputA = 1, Values = new float[12] },
            new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000013"), Kind = 24, InputA = 2, Values = new float[12] }
        ],
        OutputRegister = 3
    };
    /// <summary>
    /// Lowers the RGBA output mapping to one Output Channels operation (kind 46) appended to the program and made its
    /// output: values[0..3] = source register per channel (-1 constant), [4..7] = component, [8..11] = constant.
    /// Engines and the native evaluator run it like any other operation.
    /// </summary>
    public static ProceduralRecipe WithOutputChannels(ProceduralRecipe recipe)
    {
        if (recipe.OutputChannels is not { } channels) return recipe;
        var values = new float[12];
        for (var c = 0; c < 4; ++c)
        {
            values[c] = channels[c].Register is { } register ? register : -1;
            values[4 + c] = channels[c].Register is null ? 0 : channels[c].Channel;
            values[8 + c] = channels[c].Register is null ? channels[c].Constant : 0;
        }
        return recipe with
        {
            Operations = [.. recipe.Operations, new ProceduralPixelOperation { Id = OutputChannelsId, Kind = OutputChannelsKind, Values = values }],
            OutputRegister = (uint)recipe.Operations.Length + 1,
            OutputChannels = null
        };
    }

    /// <summary>Built-in Procedural Material presets, by id (post-process.md §1.4).</summary>
    public static IReadOnlyList<string> MaterialPresets { get; } = [DistortionRingPreset];
    public const string DistortionRingPreset = "builtin:distortion-ring";

    /// <summary>
    /// builtin:distortion-ring: the shock-wave ring offset (outward from the quad centre, a smooth bump at Radius with
    /// Width, in the quad's UV directions) times Strength (UV units) and the particle colour's alpha, written to RG
    /// (B, A = 0). Radius, Width and Strength are the Distortion Ring operation's values, so its pins drive them.
    /// </summary>
    public static ProceduralRecipe MaterialPreset(string id) => id switch
    {
        DistortionRingPreset => new()
        {
            Operations =
            [
                new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000d01"), Kind = 0, Values = new float[12] },
                new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000d02"), Kind = DistortionRingKind, InputA = 1,
                    Values = [.65f, .25f, .03f, 0, 0, 0, 0, 0, 0, 0, 0, 0] },
                new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000d03"), Kind = 37, Values = new float[12] },
                new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000d04"), Kind = 28, InputA = 3, Values = [3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] },
                new() { Id = new("89e9b18d-9ea2-48c0-bb26-a89000000d05"), Kind = 18, InputA = 2, InputB = 4, Values = new float[12] }
            ],
            OutputRegister = 5,
            Blend = "additive",
            OutputChannels =
            [
                new() { Register = 5, Channel = 0 }, new() { Register = 5, Channel = 1 },
                new() { Constant = 0 }, new() { Constant = 0 }
            ]
        },
        _ => throw new ArgumentException($"Unknown Procedural Material preset '{id}'. Known: {string.Join(", ", MaterialPresets)}.")
    };

    /// <summary>The recipe of a producer node: a Model's saved one, a Texture's or Material's read from its graph.</summary>
    public static ProceduralRecipe ReadEffective(GraphNodeSnapshot node) =>
        ReadEffective(GraphNodeDefinition.Find(node.Kind)!, node.Parameters, node.ChildGraph);
    public static ProceduralRecipe Read(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters,
        GraphSnapshot? child)
    {
        if (ProceduralPixelGraph.IsOwner(definition.Kind))
        {
            var kind = Name(definition.Kind)!;
            ProceduralPixelGraph.RejectRecipe(definition.Name, parameters);
            var pixels = child is null ? Default(kind) : ProceduralPixelGraph.ToRecipe(definition.Kind, child, parameters);
            Validate(pixels, kind);
            return pixels;
        }
        var text = parameters?.FirstOrDefault(p => p.Id == "proceduralState")?.Value;
        if (text is null || text.Value.ValueKind == JsonValueKind.String && string.IsNullOrEmpty(text.Value.GetString()))
        {
            return Default(Name(definition.Kind) ?? throw new InvalidDataException("Not a procedural producer."));
        }
        if (text.Value.ValueKind != JsonValueKind.String || text.Value.GetString()!.Length > MaximumRecipeCharacters)
        {
            throw new InvalidDataException("Invalid procedural recipe size or type.");
        }
        try
        {
            var recipe = JsonSerializer.Deserialize<ProceduralRecipe>(text.Value.GetString()!, JsonOptions)
                ?? throw new InvalidDataException("Missing procedural recipe.");
            Validate(recipe, Name(definition.Kind)!);
            return recipe;
        }
        catch (JsonException error)
        {
            throw new InvalidDataException("Invalid procedural recipe JSON.", error);
        }
    }
    public static ProceduralRecipe ReadEffective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters,
        GraphSnapshot? child)
    {
        var recipe = Read(definition, parameters, child);
        if (ProceduralPixelGraph.IsOwner(definition.Kind)) return recipe;
        float[] Merge(Guid id, float[] defaults)
        {
            var result = (float[])defaults.Clone();
            for (var block = 0; block < result.Length / 4; ++block)
            {
                var saved = parameters?.SingleOrDefault(p => p.Id == Port(id, block));
                if (saved is null) continue;
                if (saved.Type != "vector4" || !NodeParameter.IsValidValue("vector4", saved.Value))
                    throw new InvalidDataException("Invalid procedural default block.");
                var components = saved.Value.EnumerateArray().ToArray();
                for (var c = 0; c < 4; ++c)
                {
                    if (!components[c].TryGetSingle(out var value) || !float.IsFinite(value))
                        throw new InvalidDataException("Procedural values must be finite Float32 numbers.");
                    result[block * 4 + c] = value;
                }
            }
            return result;
        }
        var effective = recipe with { Modifiers = recipe.Modifiers.Select(m => m with { Values = Merge(m.Id, m.Values) }).ToArray() };
        Validate(effective, Name(definition.Kind)!);
        return effective;
    }
    /// <summary>The most stages a Procedural Texture or Material can have.</summary>
    public const int MaximumOperations = 32;

    public static void Validate(ProceduralRecipe r, string kind)
    {
        static bool Finite(float[]? values, int count) => values is not null && values.Length == count &&
            values.All(x => float.IsFinite(x) && Math.Abs(x) <= 1000000);
        if (r.Version != 1 || r.Modifiers is null || r.Operations is null || !Finite(r.Size, 3) ||
            !Finite(r.Pivot, 3) || r.Modifiers.Length > 16 || r.Operations.Length > MaximumOperations ||
            r.Shape is < 0 or >= 24 || r.SegmentsU is < 1 or > 256 || r.SegmentsV is < 1 or > 128 ||
            r.Size.Any(x => x < 0 || x > 10000) || !float.IsFinite(r.InnerRadius) || r.InnerRadius is < 0 or > 1 ||
            !float.IsFinite(r.SweepDegrees) || r.SweepDegrees is <= 0 or > 360 ||
            !float.IsFinite(r.Turns) || r.Turns is <= 0 or > 64 ||
            !float.IsFinite(r.TubeRadius) || r.TubeRadius is < 0 or > .5f || r.PivotMode > 7 ||
            r.Resolution is < 16 or > 1024 || (r.Resolution & (r.Resolution - 1)) != 0 ||
            r.Blend is not ("alpha" or "additive") || !float.IsFinite(r.Emission) || r.Emission is < 0 or > 64)
        {
            throw new InvalidDataException("Procedural recipe exceeds its supported limits.");
        }
        var ids = new HashSet<Guid>();
        foreach (var m in r.Modifiers)
        {
            if (m is null || m.Id == Guid.Empty || !ids.Add(m.Id) || m.Kind is < 0 or >= 13 || m.Axis is < 0 or > 2 ||
                (m.Flags & ~31u) != 0 || !Finite(m.Values, 16) || m.Count is < 1 or > 64 ||
                m.Count > (m.Kind == 10 ? 64u : m.Kind == 11 ? 3u : m.Kind == 5 ? 8u : 1u) ||
                m.Values[15] != 0 || m.Kind == 6 && (m.Values[0] is < 0 or > 1 || m.Values[1] < 0) ||
                m.Kind == 12 && (m.Values[0] < 0 || m.Values[1] is < -1 or > 1) ||
                m.Kind == 5 && (m.Values[1] < 0 || m.Values[4] is < 0 or > 1))
            {
                throw new InvalidDataException("Invalid procedural model modifier.");
            }
        }
        ids.Clear();
        if (kind == "ProceduralModel" && r.Operations.Length != 0 || kind != "ProceduralModel" && r.Modifiers.Length != 0)
            throw new InvalidDataException("Procedural producer contains operations from another resource domain.");
        for (var i = 0; i < r.Operations.Length; ++i)
        {
            var op = r.Operations[i];
            if (op is null || op.Id == Guid.Empty || !ids.Add(op.Id) || op.Kind >= (uint)PixelNames.Length || op.InputA > i || op.InputB > i ||
                !Finite(op.Values, 12) || IsMaterialOnly(op.Kind) && kind != "ProceduralMaterial" ||
                op.Kind is 41 or 42 && op.Values.Take(op.Kind == 41 ? 1 : 2).Any(v => v < 0 || v > i || v != MathF.Floor(v)) ||
                op.Kind == 38 && (string.IsNullOrWhiteSpace(op.ParameterName) || op.ParameterName.Length > 64 ||
                    op.ParameterName != op.ParameterName.Trim() || op.ParameterWidth is < 1 or > 4 ||
                    op.Values[3] is not (0 or 1 or 2) || op.Values[3] == 1 &&
                    (op.Values.Skip(4).Take(op.ParameterWidth).Any(c => c < 0 || c >= 1000000 || c != MathF.Floor(c)) ||
                     op.Values.Skip(8).Take(op.ParameterWidth).Any(c => c < 0 || c > 3 || c != MathF.Floor(c)))) ||
                op.Kind == 39 && (op.Values[0] is < 1 or > 64 || op.Values[0] != MathF.Floor(op.Values[0]) ||
                    op.Values[1] is < 1 or > 64 || op.Values[1] != MathF.Floor(op.Values[1]) ||
                    op.Values[2] is not (0 or 1) || op.Values[3] < 0 || op.Values[3] >= op.Values[0] * op.Values[1] ||
                    op.Values[3] != MathF.Floor(op.Values[3])) ||
                op.Kind is 13 or 14 && (op.Values[4] is < 1 or > 8 || op.Values[4] != MathF.Floor(op.Values[4]) || op.Values[5] is < 0 or > 1) ||
                op.Kind == 28 && (op.Values[0] is < 0 or > 3 || op.Values[0] != MathF.Floor(op.Values[0])) ||
                SamplesTexture(op.Kind) && (op.Values[0] is < 0 or > 3 || op.Values[0] != MathF.Floor(op.Values[0])) ||
                op.Kind == 44 && op.Values[0] is not (0 or 1) ||
                op.Kind == 45 && (op.Values[0] is < 0 or > 3 || op.Values[0] != MathF.Floor(op.Values[0])) ||
                op.Kind == OutputChannelsKind && (op.InputA != 0 || op.InputB != 0 ||
                    op.Values.Take(4).Any(v => v != -1 && (v < 0 || v > i || v != MathF.Floor(v))) ||
                    op.Values.Skip(4).Take(4).Any(v => v is < 0 or > 3 || v != MathF.Floor(v))) ||
                op.Kind == DistortionRingKind && (op.Values[0] is < 0 or > 2 || op.Values[1] is <= 0 or > 2) ||
                op.Kind == DepthFadeKind && op.Values[0] is not (> 0 and <= 100) ||
                op.Kind == CameraFadeKind && (op.Values[0] is not (>= 0 and <= 10000) || op.Values[1] is not (> 0 and <= 10000)))
            {
                throw new InvalidDataException("Invalid procedural pixel operation or forward reference.");
            }
        }
        if (kind != "ProceduralModel" && (r.Operations.Length == 0 || r.OutputRegister < 1 || r.OutputRegister > r.Operations.Length))
        {
            throw new InvalidDataException("Procedural pixel output register is invalid.");
        }
        if (r.OutputChannels is { } channels && (kind != "ProceduralMaterial" || channels.Length != 4 ||
                r.Operations.Length >= MaximumOperations || channels.Any(channel => channel is null ||
                channel.Register is { } register && (register < 1 || register > r.Operations.Length) ||
                channel.Channel is < 0 or > 3 || !float.IsFinite(channel.Constant) || Math.Abs(channel.Constant) > 1000000)))
        {
            throw new InvalidDataException("Procedural Material RGBA output needs four channels, each an operation's value channel " +
                "(1..operations, X..W) or a finite constant, and room for one more operation (at most 31).");
        }
        if (kind == "ProceduralModel") ValidateModelBudget(r);
    }
    public static void ValidateModelBudget(ProceduralRecipe r, bool connected = false)
    {
        var u = (ulong)r.SegmentsU; var v = (ulong)(r.Shape == 15 ? r.SegmentsU : r.SegmentsV);
        var patches = r.Shape == 15 ? 6ul : r.Shape is 16 or 21 ? 2ul : 1ul;
        var vertices = (u + 1) * (v + 1) * patches;
        var triangles = 2 * u * v * patches; var edges = (3 * u * v + u + v) * patches;
        var boundary = 2 * (u + v) * patches;
        var tube = r.Shape is 21 or 22;
        var caps = r.Capped ? (r.Shape is 8 or 9 or 10 or 17 || tube ? 2 * patches : r.Shape == 12 ? 1ul : 0ul) : 0ul;
        var segments = tube ? v : u;
        vertices += caps * (segments + 2); triangles += caps * segments;
        edges += caps * (2 * segments + 1); boundary += caps * (segments + 2);
        if (r.PivotMode == 7 && r.PivotVertex >= vertices)
            throw new InvalidDataException("Pivot vertex is outside the undeformed source mesh.");
        var animated = connected || r.AnimatedBase || r.Modifiers.Any(m => (m.Flags & 16) != 0 ||
            (m.Flags & 1) != 0 && m.Kind is 3 or 5 && m.Values[3] != 0);
        var maxVertices = animated ? 16384ul : 65536ul; var maxTriangles = animated ? 32768ul : 131072ul;
        void Check()
        {
            if (vertices > maxVertices || triangles > maxTriangles)
                throw new InvalidDataException($"Procedural topology exceeds the {(animated ? "animated" : "static")} limit ({maxVertices} vertices, {maxTriangles} triangles).");
        }
        Check();
        foreach (var m in r.Modifiers.Where(m => (m.Flags & 1) != 0))
        {
            if (m.Kind == 9 && (m.Flags & 8) != 0 || m.Kind == 10)
            {
                var copies = m.Kind == 9 ? 2u : m.Count;
                vertices *= copies; triangles *= copies; edges *= copies; boundary *= copies;
            }
            if (m.Kind == 11)
            {
                for (var level = 0; level < m.Count; ++level)
                {
                    vertices += edges; edges = 2 * edges + 3 * triangles; triangles *= 4; boundary *= 2; Check();
                }
            }
            if (m.Kind == 12)
            {
                vertices = 2 * vertices + 4 * boundary; triangles = 2 * triangles + 2 * boundary;
                edges = 2 * edges + 5 * boundary; boundary *= 6;
            }
            Check();
        }
    }
    public static string? ModelParameterName(int kind, int index)
    {
        if (index is >= 12 and <= 14) return new[] { "CenterX", "CenterY", "CenterZ" }[index - 12];
        string[] names = kind switch
        {
            0 or 1 => ["Angle"], 2 => ["EndScale"], 3 => ["Amplitude", "Frequency", "Phase", "Speed"],
            4 => ["Angle", "Radius"], 5 => ["Amplitude", "Frequency", "Phase", "Speed", "Roughness"],
            6 => ["Blend", "Radius"], 7 => ["Distance"],
            8 => ["TranslateX", "TranslateY", "TranslateZ", "RotateX", "RotateY", "RotateZ", "ScaleX", "ScaleY", "ScaleZ"],
            10 => ["TranslateX", "TranslateY", "TranslateZ", "RotateX", "RotateY", "RotateZ", "ScaleX", "ScaleY", "ScaleZ", "Radius", "Sweep"],
            12 => ["Thickness", "Offset"], _ => []
        };
        return index < names.Length ? names[index] : null;
    }

    /// <summary>The text key of a value of a modifier or an image operation. Solidify's Offset is another thing than an image's.</summary>
    public static string ParameterLabelKey(bool model, string name) => "Procedural.Parameter." + (!model && name == "Offset" ? "ImageOffset" : name);

    public static string? PixelParameterName(int kind, int index)
    {
        string[] names = kind switch
        {
            1 => ["Red", "Green", "Blue", "Alpha"],
            3 => ["ScaleU", "ScaleV", "OffsetU", "OffsetV", "Angle", "CenterU", "CenterV"],
            4 => ["DirectionU", "DirectionV", "Offset"], 5 => ["CenterU", "CenterV", "Scale"],
            6 => ["CenterU", "CenterV", "Radius", "Width", "Softness"],
            7 => ["FrequencyU", "FrequencyV", "Phase"], 8 => ["RepeatU", "RepeatV"],
            13 or 14 => ["FrequencyU", "FrequencyV", "SpeedU", "SpeedV", "Octaves", "Roughness"],
            >= 9 and <= 15 => ["FrequencyU", "FrequencyV", "SpeedU", "SpeedV"],
            16 => ["Amplitude", "Center"], 22 => ["Blend"], 23 => ["Power"], 26 => ["Lower", "Upper"],
            27 => ["StartRed", "StartGreen", "StartBlue", "StartAlpha", "EndRed", "EndGreen", "EndBlue", "EndAlpha", "Lower", "Upper"],
            28 => ["Channel"], 30 or 43 => ["TextureSlot"], 32 => ["Strength", "Step", "FlipY"],
            44 => ["SpriteCell"], 45 => ["SpriteValue"], (int)DistortionRingKind => ["Radius", "Width", "Strength"],
            (int)DepthFadeKind => ["FadeDistance"], (int)CameraFadeKind => ["FadeStart", "FadeLength"],
            39 => ["Columns", "Rows", "Loop", "StartFrame"], _ => []
        };
        return index < names.Length ? names[index] : null;
    }

    /// <summary>Whether a value of an image node can be a pin of its Procedural Texture or Material: all but a texture slot.</summary>
    public static bool CanExpose(uint kind, int index) => !SamplesTexture(kind) && PixelParameterName((int)kind, index) is not null;

    /// <summary>Whether a value of an image node is a pin of its Procedural Texture or Material: only if the user exposed it.</summary>
    public static bool IsOuterPin(ProceduralPixelOperation op, int index) => CanExpose(op.Kind, index) && (op.Exposed >> index & 1) != 0;

    /// <summary>A producer with the pins of its stages. A Texture's and Material's come from their graph (<paramref name="child"/>).</summary>
    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters,
        GraphSnapshot? child) => EffectiveCore(definition, parameters, child, scalarPins: true);

    public static GraphNodeDefinition EffectiveBlocks(GraphNodeSnapshot node) =>
        EffectiveCore(GraphNodeDefinition.Find(node.Kind)!, node.Parameters, node.ChildGraph, scalarPins: false);

    private static GraphNodeDefinition EffectiveCore(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? parameters, GraphSnapshot? child, bool scalarPins)
    {
        if (!IsMetadata(definition.Kind))
        {
            return definition;
        }
        var recipe = child is not null && ProceduralPixelGraph.IsOwner(definition.Kind)
            ? new ProceduralRecipe { Operations = ProceduralPixelGraph.PinOperations(child).ToArray() }
            : Read(definition, parameters, child);
        // A Model keeps wired blocks' values in hidden parameters of its own; an image node keeps its values itself.
        var blockValues = !scalarPins || !ProceduralPixelGraph.IsOwner(definition.Kind);
        var ports = (definition.InputPorts ?? []).ToList();
        if (Name(definition.Kind) == "ProceduralMaterial")
        {
            var usedSlots = recipe.Operations
                .Where(op => SamplesTexture(op.Kind) && op.Values is { Length: > 0 })
                .Select(op => (int)Math.Round(op.Values[0]))
                .Where(slot => slot is >= 0 and <= 3)
                .ToHashSet();
            ports.RemoveAll(port =>
                port.Id.StartsWith("texture", StringComparison.Ordinal) &&
                int.TryParse(port.Id.AsSpan(7), out var slot) &&
                !usedSlots.Contains(slot));
        }
        var values = definition.Parameters.ToList();
        void Add(Guid id, float[] data, string label, Func<int, string?> nameOf, int maxBlocks, Func<int, bool>? isPin = null)
        {
            var firstScalar = true;
            for (var block = 0; block < Math.Min(data.Length / 4, maxBlocks); ++block)
            {
                var slotNames = Enumerable.Range(block * 4, 4)
                    .Select(nameOf)
                    .Where(n => n is not null)
                    .Cast<string>()
                    .ToArray();
                if (slotNames.Length == 0) continue;
                var key = Port(id, block);
                var fullName = $"{label} · {string.Join(" / ", slotNames)}";
                if (blockValues) values.Add(new NodeParameterDefinition(key, fullName, "vector4", JsonSerializer.SerializeToElement(data.Skip(block * 4).Take(4))) { Hidden = true });
                if (scalarPins)
                {
                    for (var c = 0; c < 4; ++c)
                    {
                        var j = block * 4 + c;
                        if (nameOf(j) is not { } slotName || isPin?.Invoke(j) == false) continue;
                        ports.Add(new(ScalarPort(id, j), slotName, "Float",
                            GroupHeader: firstScalar ? label : null)
                        {
                            ToolTip = $"{label} · {slotName}"
                        });
                        firstScalar = false;
                    }
                }
                else
                {
                    var portType = slotNames.Length switch { 1 => "Float", 2 => "FloatX2", 3 => "FloatX3", _ => "FloatX4" };
                    ports.Add(new(key, fullName, portType));
                }
            }
        }
        foreach (var (modifier, index) in recipe.Modifiers.Select((m, i) => (m, i)))
        {
            var label = string.IsNullOrWhiteSpace(modifier.Name) ? ModifierNames[modifier.Kind] : modifier.Name.Trim();
            Add(modifier.Id, modifier.Values, $"{index + 1}. {label}",
                j => ModelParameterName((int)modifier.Kind, j), (modifier.Flags & 2) != 0 ? 4 : 3);
        }
        foreach (var (op, index) in recipe.Operations.Select((op, i) => (op, i)))
        {
            var label = string.IsNullOrWhiteSpace(op.Name) ? PixelNames[op.Kind] : op.Name.Trim();
            Add(op.Id, op.Values, $"{index + 1}. {label}",
                j => CanExpose(op.Kind, j) ? PixelParameterName((int)op.Kind, j) : null, 3, j => IsOuterPin(op, j));
        }
        return definition with { InputPorts = ports, Parameters = values };
    }
}
