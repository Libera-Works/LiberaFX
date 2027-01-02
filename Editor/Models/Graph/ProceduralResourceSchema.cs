using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Gpu;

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
    /// <summary>Solidify: side faces share their normal where the border turns by up to so many degrees.</summary>
    public uint SmoothBelow { get; init; }
    /// <summary>One bit for each value that is a pin of the Model node ("Expose as pin").</summary>
    [JsonIgnore] public uint Exposed { get; init; }
    public float[] Values { get; init; } = new float[16];
}

public sealed record ProceduralPixelOperation
{
    public Guid Id { get; init; } = Guid.NewGuid();
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Name { get; init; }
    public uint Kind { get; init; }
    /// <summary>What an input reads: a <see cref="PixelSource"/>.</summary>
    public uint InputA { get; init; }
    public uint InputB { get; init; }
    /// <summary>The third input of a kind whose values have no place for it (Displace's mask); Compose keeps its own in the values.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public uint InputC { get; init; }
    /// <summary>What the node does where it has a list to choose from: an index of <see cref="ProceduralResourceSchema.PixelMode"/>.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int Mode { get; init; }
    /// <summary>A Noise, Curl Noise or Tiles with a Scale of its own upwards. Off: the first Scale counts for both.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool Stretch { get; init; }
    /// <summary>A Fresnel or Surface Normal that looks at the surface itself, also where the material's Normal slot bends it (#490).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool OfSurface { get; init; }
    /// <summary>The curve of a Curve node, over an input from 0 to 1.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuCurveData? Curve { get; init; }
    /// <summary>The keys of a Color Ramp between its first and its last one; null for none (<see cref="PictureColorRamp"/>).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public PictureColorKey[]? Keys { get; init; }
    /// <summary>The lines of a Distance to Lines node.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public PictureLineStrip[]? Strips { get; init; }
    /// <summary>Where the lines come from when they are not drawn. PictureLineBinding makes strips of them before the picture is compiled.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public PictureLineSource? LinesFrom { get; init; }
    public uint Seed { get; init; } = 1;
    public string? ParameterName { get; init; }
    public int ParameterWidth { get; init; } = 1;
    /// <summary>
    /// What renderer links name a Particle Param by (<see cref="ParticleMaterialBinding.ParameterId"/>). A copied
    /// material keeps it while its nodes get new ids, so a particle wired to the copy keeps its links. Empty = the id.
    /// The recipe in a render configuration has it too: the renderers' links are put in there (#527).
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public Guid LinkId { get; init; }
    [JsonIgnore] public Guid Link => LinkId == Guid.Empty ? Id : LinkId;
    /// <summary>One bit for each value that is a pin of the Texture or Material node ("Expose as pin").</summary>
    [JsonIgnore] public uint Exposed { get; init; }
    public float[] Values { get; init; } = new float[12];
}

/// <summary>
/// One channel (R, G, B or A) of a Procedural Material's output (post-process.md §1.4): an operation's value channel
/// (Register, a <see cref="PixelSource"/>, and Channel 0..3) or, without a register, a constant. Values may be signed.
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
    /// <summary>
    /// The rows of a Procedural Model that is more than one line of modifiers (Merge, Copy to Points, #192); null for a
    /// line, which the shape above and <see cref="Modifiers"/> say whole. Read both as <see cref="ProceduralGeometryGraph.Rows"/>.
    /// </summary>
    [JsonIgnore]
    public IReadOnlyList<GeometryRow>? GeometryRows { get; init; }
    public int Resolution { get; init; } = 256;
    public ProceduralPixelOperation[] Operations { get; init; } = [];
    /// <summary>What the result shows: a <see cref="PixelSource"/>.</summary>
    public uint OutputRegister { get; init; }
    /// <summary>One of <see cref="ProceduralResourceSchema.Blends"/>.</summary>
    public string Blend { get; init; } = "alpha";
    /// <summary>A masked material draws a pixel where its opacity is this or more (#343).</summary>
    public float Cutoff { get; init; } = DefaultCutoff;
    public const float DefaultCutoff = .5f;
    public bool DoubleSided { get; init; } = true;
    /// <summary>A material receives the fog of the scene (#647).</summary>
    public bool ReceivesFog { get; init; } = true;
    public float Emission { get; init; } = 1;
    /// <summary>
    /// Procedural Material RGBA output mapping (post-process.md §1.4): R, G, B, A each from an operation's channel or
    /// a constant. Null is the colour of the Output operation (the Framebuffer behaviour). The compiler lowers it to
    /// one Output Channels operation (kind 46) at the end of the program.
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public ProceduralOutputChannel[]? OutputChannels { get; init; }
    /// <summary>What the Normal slot of a Procedural Material reads, a <see cref="PixelSource"/> (#490). 0: the surface's own normal.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public uint NormalRegister { get; init; }
    /// <summary>The slot reads a direction in the world, not a normal picture.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool NormalInWorld { get; init; }
    /// <summary>A Procedural Texture whose graph runs again and again over its own last picture before the result is made (#542). Null: it does not.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public ProceduralRepeat? Repeat { get; init; }
}

/// <summary>The steps of a repeated picture (#542): they run at export, and Last Picture nodes read what they made.</summary>
public sealed record ProceduralRepeat
{
    /// <summary>What the picture is before the first step, and what one step makes: <see cref="PixelSource"/>s. A Last Picture in Next is the step before.</summary>
    public uint Start { get; init; }
    public uint Next { get; init; }
    public int Steps { get; init; } = 100;
    /// <summary>Cells a side, or from the middle to a tip with the six-fold mirror.</summary>
    public int Cells { get; init; } = 128;
    /// <summary>Hexagons, of which a twelfth is calculated.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool SixFold { get; init; }
    /// <summary>A square picture sees its start around itself, not itself again. With the six-fold mirror it is always so.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool KeepsStart { get; init; }
    /// <summary>How many pictures the same steps make, each with its own Number.</summary>
    public int Pictures { get; init; } = 1;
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
        "Swirl", "FlameRing", "DoubleHelix", "Coil", "Knot", "EvenSphere", "EvenHemisphere"];
    public static readonly string[] ModifierNames = ["Twist", "Bend", "Taper", "Wave", "Swirl", "Noise", "Round",
        "Inflate", "Transform", "Mirror", "Array", "Subdivide", "Solidify"];
    /// <summary>What a node of a picture is called where a message names it: the name that its author gave it, or else that of its kind.</summary>
    public static string NodeName(uint kind, string? name) => !string.IsNullOrWhiteSpace(name) ? name.Trim() : GraphNodeDefinition.Find(new("Image" + PixelNames[kind]))?.Name ?? PixelNames[kind];

    public static readonly string[] PixelNames = ["UV", "Constant", "Time", "TransformUV", "Linear", "Radial", "Ring",
        "Stripes", "Checker",
        // 9-15: the noises from before the Noise card (#357). Their numbers stay free, and no saved recipe may have them.
        "", "", "", "", "", "", "",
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
        "LodFade",
        // 51-55: docs/design/procedural-textures-2.md. Only the row form of picture programs has them (PixelProgramCompiler).
        "Displace", "Noise", "CurlNoise", "Curve", "ScrollUV",
        // 56-58: tiles and shapes (#348), section 5 of the same design.
        "Tiles", "Shape", "PolarUV",
        // 59: light x lerp(1, 1 / the view's exposure, value) (#284). Unchanged where a view has no exposure (CPU preview, render targets).
        "ExposureCompensation",
        // 60-73: the maths nodes of every graph (#114): their node files name the shared node that gives them name and pins.
        "Divide", "Clamp", "Remap", "Abs", "Step", "Fraction", "Sin", "Cos", "Dot", "Cross", "Length", "Normalize", "Mask", "Break",
        // 74: the distance to a list of lines (#405), section 5 of the same design.
        "DistanceToLines",
        // 75: 0 to 1 from the angle between the surface and the camera (#410), section 5 of the same design.
        "Fresnel",
        // 76: the surface's normal in the axes of the world (#490).
        "SurfaceNormal",
        // 77: the picture of the step before, while a texture repeats, and then the finished one (#542).
        "LastPicture",
        // 78: how large a pixel is in the UV that the picture is drawn with (#542).
        "PixelSize"];
    public const uint SpriteFlipbookKind = 43;
    public const uint OutputChannelsKind = 46;
    public const uint DistortionRingKind = 47;
    public const uint DepthFadeKind = 48;
    public const uint CameraFadeKind = 49;
    public const uint LodFadeKind = 50;
    public const uint ColorRampKind = 27;
    public const uint DisplaceKind = 51;
    public const uint NoiseKind = 52;
    public const uint CurlNoiseKind = 53;
    public const uint CurveKind = 54;
    public const uint ScrollUvKind = 55;
    public const uint TilesKind = 56;
    public const uint ShapeKind = 57;
    public const uint PolarUvKind = 58;
    public const uint ExposureCompensationKind = 59;
    public const uint DivideKind = 60;
    public const uint ClampKind = 61;
    public const uint RemapKind = 62;
    public const uint StepKind = 64;
    public const uint DotKind = 68;
    public const uint CrossKind = 69;
    public const uint LengthKind = 70;
    public const uint NormalizeKind = 71;
    public const uint MaskKind = 72;
    public const uint LinesKind = 74;
    public const uint FresnelKind = 75;
    public const uint SurfaceNormalKind = 76;
    public const uint LastPictureKind = 77;
    public const uint PixelSizeKind = 78;

    /// <summary>The choices of a kind that has a list: the node's parameter and its values, in the order of <see cref="ProceduralPixelOperation.Mode"/>.</summary>
    public static (string Parameter, string[] Names)? PixelMode(uint kind) => kind switch
    {
        ColorRampKind => ("between", ["smooth", "linear", "step"]),
        CurveKind => ("outside", ["hold", "repeat"]),
        DisplaceKind => ("readMapAs", ["amount", "vector", "velocity"]),
        // The kinds of PixelNoise.lsl, by number, and two that the compiler makes from other steps (NoiseCard).
        NoiseKind => ("noise", ["white", "value", "perlin", "simplex", "worleyF1", "worleyF2", "worleyF2MinusF1", "voronoiBorders",
            "gabor", "fbm", "turbulence", "ridged", "voronoiCells", "blue"]),
        // As PixelTiles.lsl counts them.
        TilesKind => ("tiles", ["hexagons", "bricks", "triangles", "rhombuses", "sphere"]),
        ShapeKind => ("shape", ["polygon", "star"]),
        PolarUvKind => ("surface", ["flat", "sphere"]),
        DotKind or LengthKind or NormalizeKind => ("components", ["2", "3", "4"]),
        LinesKind => ("corners", ["sharp", "round"]),
        FresnelKind => ("glow", ["rim", "middle"]),
        SurfaceNormalKind => ("space", ["world", "camera"]),
        LastPictureKind => ("betweenCells", ["blend", "nearest"]),
        _ => null
    };
    /// <summary>The compiler's Output Channels operation: a fixed stage id, distinct from every authored one.</summary>
    public static readonly Guid OutputChannelsId = new("89e9b18d-9ea2-48c0-bb26-a890000000f0");
    /// <summary>Operations a user can add from the palette (the compiler's Output Channels is not one).</summary>
    public static bool IsAuthorable(uint kind) => kind != OutputChannelsKind && !IsRetired(kind);
    /// <summary>The numbers of the noises from before the Noise card.</summary>
    public static bool IsRetired(uint kind) => kind is >= 9 and <= 15;
    /// <summary>Pixel operations that read particle or sprite data: Procedural Material only.</summary>
    public static bool IsMaterialOnly(uint kind) => kind is 30 or >= 33 and <= 39 or >= 43 and <= 45 or DepthFadeKind or CameraFadeKind or LodFadeKind or ExposureCompensationKind or FresnelKind or SurfaceNormalKind;
    /// <summary>Pixel operations that look at the normal, and can choose which one.</summary>
    public static bool HasNormalChoice(uint kind) => kind is FresnelKind or SurfaceNormalKind;
    /// <summary>Whether an operation sees what the Normal slot of its material says.</summary>
    public static bool ReadsNormal(ProceduralPixelOperation op) => HasNormalChoice(op.Kind) && !op.OfSurface;
    /// <summary>Pixel operations that are too heavy to run at each pixel of a draw: Procedural Texture only.</summary>
    public const int MinimumRepeatCells = 4, MaximumRepeatCells = 256, MaximumRepeatSteps = 100000, MaximumRepeatPictures = 64, MaximumCellsBeside = 16;
    public static bool IsTextureOnly(uint kind) => kind is LinesKind or LastPictureKind;
    /// <summary>Pixel operations that sample one of the material's texture slots (values[0]).</summary>
    public static bool SamplesTexture(uint kind) => kind is 30 or SpriteFlipbookKind;
    /// <summary>The slots a material can name while it is edited. The export gives the textures it reads the first slots, and refuses more than <see cref="MaximumTextures"/>.</summary>
    public const int TextureSlots = 32;
    /// <summary>The slot of a material's texture pin, or null for another pin.</summary>
    public static int? TextureSlot(string? port) => port is not null && port.StartsWith("texture", StringComparison.Ordinal) &&
        int.TryParse(port.AsSpan(7), System.Globalization.NumberStyles.None, System.Globalization.CultureInfo.InvariantCulture, out var slot) ? slot : null;
    /// <summary>How many different textures a material can read in every engine (#356).</summary>
    public static int MaximumTextures => LimitRegistry.Count("material-textures");
    public static bool IsPixelSource(uint kind) => kind is 0 or 1 or 2 or >= 33 and <= 38 or 45 or OutputChannelsKind or LodFadeKind or FresnelKind or SurfaceNormalKind or PixelSizeKind;
    public static bool IsPixelBinary(uint kind) => kind is 16 or >= 17 and <= 22 or 29 or >= 39 and <= 42 or NoiseKind or CurlNoiseKind or TilesKind or PolarUvKind or DivideKind or StepKind or DotKind or CrossKind or LastPictureKind;
    public static int PixelInputCount(uint kind) => IsPixelSource(kind) ? 0 : kind == 42 ? 4 : kind is 41 or DisplaceKind or ClampKind ? 3 : IsPixelBinary(kind) ? 2 : 1;
    // Compose3/4 retain the 64-byte native ABI: values[0/1] hold Z/W source registers.
    /// <summary>The row that an input reads, counted from 1; 0: none.</summary>
    public static uint PixelInput(ProceduralPixelOperation op, int component) => PixelSource.Row(PixelWire(op, component));
    /// <summary>The row and its output that an input reads (<see cref="PixelSource"/>).</summary>
    public static uint PixelWire(ProceduralPixelOperation op, int component) => component switch
    {
        0 => op.InputA, 1 => op.InputB, 2 when op.Kind is DisplaceKind or ClampKind => op.InputC, 2 or 3 => (uint)op.Values[component - 2],
        _ => throw new ArgumentOutOfRangeException(nameof(component))
    };
    public static ProceduralPixelOperation WithPixelInput(ProceduralPixelOperation op, int component, uint source)
    {
        if (component == 0) return op with { InputA = source };
        if (component == 1) return op with { InputB = source };
        if (component == 2 && op.Kind is DisplaceKind or ClampKind) return op with { InputC = source };
        if (component is < 2 or > 3) throw new ArgumentOutOfRangeException(nameof(component));
        var values = (float[])op.Values.Clone(); values[component - 2] = source;
        return op with { Values = values };
    }
    /// <summary>What an Output Channels operation reads (values[0..3], each a <see cref="PixelSource"/>; -1 is a constant channel).</summary>
    public static IEnumerable<uint> OutputChannelRegisters(ProceduralPixelOperation op) =>
        op.Kind == OutputChannelsKind ? op.Values.Take(4).Where(value => value >= 0).Select(value => (uint)value) : [];
    /// <summary>The operation with other rows as its inputs. The outputs that it reads of them stay.</summary>
    public static ProceduralPixelOperation MapPixelInputs(ProceduralPixelOperation op, Func<uint, uint> map) =>
        MapPixelWires(op, source => PixelSource.Map(source, map));
    /// <summary>The operation with other <see cref="PixelSource"/>s as its inputs.</summary>
    public static ProceduralPixelOperation MapPixelWires(ProceduralPixelOperation op, Func<uint, uint> map)
    {
        if (op.Kind == OutputChannelsKind)
        {
            var mapped = (float[])op.Values.Clone();
            for (var c = 0; c < 4; ++c) if (mapped[c] >= 0) mapped[c] = map((uint)mapped[c]);
            return op with { InputA = 0, InputB = 0, Values = mapped };
        }
        var count = PixelInputCount(op.Kind);
        var result = op with { InputA = count > 0 ? map(op.InputA) : 0, InputB = count > 1 ? map(op.InputB) : 0 };
        for (var c = 2; c < count; ++c) result = WithPixelInput(result, c, map(PixelWire(op, c)));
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
            case 8: p[0] = p[1] = 8; break;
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
            case FresnelKind: p[0] = 3; break;
            case DisplaceKind: p[0] = .1f; p[2] = MapMiddle; break;
            case NoiseKind: p[0] = p[1] = p[4] = 4; p[5] = .5f; p[9] = 2; p[11] = 10; break;
            case CurlNoiseKind: p[0] = p[1] = p[4] = 4; p[5] = .5f; p[11] = 10; break;
            case ScrollUvKind: p[1] = 1; p[2] = 10; break;
            case TilesKind: p[0] = p[1] = 8; p[2] = .5f; p[4] = .08f; p[5] = .04f; break;
            case ShapeKind: p[0] = p[1] = .5f; p[2] = .4f; p[4] = 5; p[5] = .45f; p[9] = .08f; break;
            case PolarUvKind: p[0] = p[1] = .5f; p[2] = 2; break;
            case DivideKind: p[0] = 1; break;
            case ClampKind: p[1] = 1; break;
            case RemapKind: p[1] = p[3] = 1; break;
            case MaskKind: (p[1], p[2], p[3]) = (1, 2, 3); break;
            case LinesKind: p[0] = .12f; break;
        }
        var name = "Parameter";
        if (kind == 38 && existing is not null)
        {
            var names = existing.Where(op => op.Kind == 38).Select(op => op.ParameterName).ToHashSet(StringComparer.Ordinal);
            for (var suffix = 2; names.Contains(name); ++suffix) name = "Parameter" + suffix;
        }
        return new() { Kind = kind, InputA = input, Mode = kind == NoiseKind ? 2 : 0, Values = p, ParameterName = kind == 38 ? name : null,
            Curve = kind == CurveKind ? new GpuCurveData { Keys = [new(0, 0, Interpolation: 1), new(1, 1, Interpolation: 1)] } : null,
            Strips = kind == LinesKind ? [new([new(.3f, .05f, .06f), new(.56f, .42f, .045f), new(.42f, .5f, .04f), new(.66f, .95f, 0)])] : null };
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
    public static IReadOnlyList<string> MaterialPresets { get; } = [DistortionRingPreset, GlowingLinePreset, GlowingLineSpritePreset];
    public const string DistortionRingPreset = "builtin:distortion-ring", GlowingLinePreset = "builtin:glowing-line", GlowingLineSpritePreset = "builtin:glowing-line-sprite";
    /// <summary>The text key of a preset's name; its search words are under the same key with "Search".</summary>
    public static string MaterialPresetKey(string id) => "Procedural.Preset." + string.Concat(id["builtin:".Length..].Split('-').Select(word => char.ToUpperInvariant(word[0]) + word[1..]));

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
        GlowingLinePreset => GlowingLineMaterial.Create([.09f, .3f, 1]),
        GlowingLineSpritePreset => GlowingLineMaterial.Create([.09f, .3f, 1], sprite: true),
        _ => throw new ArgumentException($"Unknown Procedural Material preset '{id}'. Known: {string.Join(", ", MaterialPresets)}.")
    };

    /// <summary>The recipe of a producer, read from its graph (<paramref name="child"/>).</summary>
    public static ProceduralRecipe ReadEffective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters,
        GraphSnapshot? child)
    {
        var kind = Name(definition.Kind) ?? throw new InvalidDataException("Not a procedural producer.");
        var recipe = child is null ? Default(kind)
            : ProceduralGraph.IsModel(definition.Kind) ? ProceduralGeometryGraph.ToRecipe(child)
            : ProceduralPixelGraph.ToRecipe(definition.Kind, child, parameters);
        Validate(recipe, kind);
        return recipe;
    }

    public static ProceduralRecipe ReadEffective(GraphNodeSnapshot node) =>
        ReadEffective(GraphNodeDefinition.Find(node.Kind)!, node.Parameters, node.ChildGraph);

    /// <summary>How a material goes onto what is behind it, by its stored number (procedural_adapter::Blend).</summary>
    public static readonly string[] Blends = ["alpha", "additive", "opaque", "masked"];

    /// <summary>The value of a Displace map that does not move the picture.</summary>
    public const float MapMiddle = .5f;
    /// <summary>The choice "velocity" of a Displace: 0 is no movement, and the picture goes with the flow (#488).</summary>
    public const int DisplaceVelocity = 2;

    /// <summary>The sides a Procedural Texture can have, in pixels: powers of two.</summary>
    public const int MinimumResolution = 16, MaximumResolution = 8192;

    /// <summary>The graphics memory of a Procedural Texture: four channels of 16 bits a pixel, without mipmaps.</summary>
    public static long TextureBytes(int resolution) => 8L * resolution * resolution;

    /// <summary>A size in memory as people read it: "512 KiB", "2 MiB".</summary>
    public static string MemoryText(long bytes) => bytes < 1 << 20
        ? (bytes / 1024d).ToString("0.#", System.Globalization.CultureInfo.InvariantCulture) + " KiB"
        : (bytes / 1048576d).ToString("0.#", System.Globalization.CultureInfo.InvariantCulture) + " MiB";

    public static void Validate(ProceduralRecipe r, string kind)
    {
        static bool Finite(float[]? values, int count) => values is not null && values.Length == count &&
            values.All(x => float.IsFinite(x) && Math.Abs(x) <= 1000000);
        if (r.Resolution is < MinimumResolution or > MaximumResolution || (r.Resolution & (r.Resolution - 1)) != 0)
            throw new InvalidDataException($"The resolution of a Procedural Texture is a power of two from {MinimumResolution} to {MaximumResolution}; it is {r.Resolution}." +
                LimitRegistry.Cite("procedural-texture-size"));
        if (r.Version != 1 || r.Modifiers is null || r.Operations is null || !Finite(r.Size, 3) ||
            !Finite(r.Pivot, 3) || r.Modifiers.Length >= ProceduralGeometryGraph.MaximumNodes ||
            r.Shape < 0 || r.Shape >= ShapeNames.Length || r.SegmentsU is < 1 or > 256 || r.SegmentsV is < 1 or > 128 ||
            r.Size.Any(x => x < 0 || x > 10000) || !float.IsFinite(r.InnerRadius) || r.InnerRadius is < 0 or > 1 ||
            !float.IsFinite(r.SweepDegrees) || r.SweepDegrees is <= 0 or > 360 ||
            !float.IsFinite(r.Turns) || r.Turns is <= 0 or > 64 ||
            !float.IsFinite(r.TubeRadius) || r.TubeRadius is < 0 or > .5f || r.PivotMode > 7 ||
            !Blends.Contains(r.Blend) || !float.IsFinite(r.Cutoff) || r.Cutoff is < 0 or > 1 || !float.IsFinite(r.Emission) || r.Emission is < 0 or > 64)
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
                m.SmoothBelow > (m.Kind == 12 ? 180u : 0u) || m.Kind == 12 && (m.Values[0] < 0 || m.Values[1] is < -1 or > 1) ||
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
            if (op is { Kind: LinesKind })
            {
                var called = string.IsNullOrWhiteSpace(op.Name) ? "Distance to Lines" : op.Name.Trim();
                if (kind != "ProceduralTexture")
                    throw new InvalidDataException($"'{called}' measures every line at each pixel, so it runs only where a Procedural Texture is made. Put it in a Procedural Texture and read that in the material.");
                if (op.Strips is not { Length: > 0 }) throw new InvalidDataException($"'{called}' has no strips.");
                if (LineStripsParameter.Problem(op.Strips) is { } problem) throw new InvalidDataException($"'{called}': {problem}" + (LineStripsParameter.Pieces(op.Strips) > LineStripsParameter.MaximumPieces ? LimitRegistry.Cite("picture-line-pieces") : ""));
                if (op.Values is { Length: 12 } && !(op.Values[0] is > 0 and <= 2)) throw new InvalidDataException($"'{called}' has a reach of {op.Values[0]}; it is more than 0 and at most 2 pictures.");
            }
            if (op is { Kind: LastPictureKind })
            {
                var called = string.IsNullOrWhiteSpace(op.Name) ? "Last Picture" : op.Name.Trim();
                if (kind != "ProceduralTexture")
                    throw new InvalidDataException($"'{called}' reads the last picture of a Procedural Texture that repeats, and a material does not repeat. Put it in a Procedural Texture and read that in the material.");
                if (op.Values is { Length: 12 } && op.Values.Take(2).Any(cells => cells is not (>= -MaximumCellsBeside and <= MaximumCellsBeside) || cells != MathF.Floor(cells)))
                    throw new InvalidDataException($"'{called}' reads a cell {op.Values[0]} to the right and {op.Values[1]} up. Both are whole numbers from -{MaximumCellsBeside} to {MaximumCellsBeside}.");
            }
            if (op is null || op.Id == Guid.Empty || !ids.Add(op.Id) || op.Kind >= (uint)PixelNames.Length || IsRetired(op.Kind) ||
                !PixelSource.IsValid(op.InputA, r.Operations, i) || !PixelSource.IsValid(op.InputB, r.Operations, i) || !PixelSource.IsValid(op.InputC, r.Operations, i) ||
                op.Mode < 0 || op.Mode >= (PixelMode(op.Kind)?.Names.Length ?? 1) ||
                !Finite(op.Values, 12) || IsMaterialOnly(op.Kind) && kind != "ProceduralMaterial" ||
                op.Kind is 41 or 42 && op.Values.Take(op.Kind == 41 ? 1 : 2).Any(v => v < 0 || v != MathF.Floor(v) || !PixelSource.IsValid((uint)v, r.Operations, i)) ||
                op.Kind == 38 && (string.IsNullOrWhiteSpace(op.ParameterName) || op.ParameterName.Length > 64 ||
                    op.ParameterName != op.ParameterName.Trim() || op.ParameterWidth is < 1 or > 4 ||
                    op.Values[3] is not (0 or 1 or 2) || op.Values[3] == 1 &&
                    (op.Values.Skip(4).Take(op.ParameterWidth).Any(c => c < 0 || c >= 1000000 || c != MathF.Floor(c)) ||
                     op.Values.Skip(8).Take(op.ParameterWidth).Any(c => c < 0 || c > 3 || c != MathF.Floor(c)))) ||
                op.Kind == 39 && (op.Values[0] is < 1 or > 64 || op.Values[0] != MathF.Floor(op.Values[0]) ||
                    op.Values[1] is < 1 or > 64 || op.Values[1] != MathF.Floor(op.Values[1]) ||
                    op.Values[2] is not (0 or 1) || op.Values[3] < 0 || op.Values[3] >= op.Values[0] * op.Values[1] ||
                    op.Values[3] != MathF.Floor(op.Values[3])) ||
                (op.Kind == CurveKind) != (op.Curve is { Keys.Count: > 0 }) ||
                op.Strips is not null && op.Kind != LinesKind ||
                op.Keys is { } keys && (op.Kind != ColorRampKind || !Finite([.. keys.SelectMany(key => new[] { key.Position, key.Red, key.Green, key.Blue, key.Alpha })], keys.Length * 5)) ||
                op.Kind is NoiseKind or CurlNoiseKind && (op.Values[0] < 1 || op.Values[1] < 1 ||
                    op.Values[4] is < 1 or > 16 || op.Values[4] != MathF.Floor(op.Values[4]) || op.Values[6] is not (0 or 1 or 2)) ||
                op.Kind == TilesKind && (op.Values[0] < 1 || op.Values[1] < 1 || op.Values[2] is < 0 or > 1 || op.Values[3] is not (0 or 1) || op.Values[4] < 0 || op.Values[5] < 0) ||
                op.Kind == ShapeKind && (op.Values[2] <= 0 || op.Values[4] is < 3 or > 256 || op.Values[4] != MathF.Floor(op.Values[4]) ||
                    op.Values[5] is <= 0 or > 1 || op.Values[6] is < 0 or > 1 || op.Values[8] < 0 || op.Values[9] < 0) ||
                op.Kind == MaskKind && op.Values.Take(4).Any(lane => lane is not (0 or 1 or 2 or 3)) ||
                op.Kind == 28 && (op.Values[0] is < 0 or > 3 || op.Values[0] != MathF.Floor(op.Values[0])) ||
                SamplesTexture(op.Kind) && (op.Values[0] is < 0 or >= TextureSlots || op.Values[0] != MathF.Floor(op.Values[0])) ||
                op.Kind == 44 && op.Values[0] is not (0 or 1) ||
                op.Kind == 45 && (op.Values[0] is < 0 or > 3 || op.Values[0] != MathF.Floor(op.Values[0])) ||
                op.Kind == OutputChannelsKind && (op.InputA != 0 || op.InputB != 0 ||
                    op.Values.Take(4).Any(v => v != -1 && (v < 0 || v != MathF.Floor(v) || !PixelSource.IsValid((uint)v, r.Operations, i))) ||
                    op.Values.Skip(4).Take(4).Any(v => v is < 0 or > 3 || v != MathF.Floor(v))) ||
                op.Kind == DistortionRingKind && (op.Values[0] is < 0 or > 2 || op.Values[1] is <= 0 or > 2) ||
                op.Kind == ExposureCompensationKind && op.Values[0] is not (>= 0 and <= 1) ||
                op.Kind == DepthFadeKind && op.Values[0] is not (> 0 and <= 100) ||
                op.Kind == FresnelKind && op.Values[0] is not (>= .01f and <= 100) ||
                op.Kind == CameraFadeKind && (op.Values[0] is not (>= 0 and <= 10000) || op.Values[1] is not (> 0 and <= 10000)))
            {
                throw new InvalidDataException("Invalid procedural pixel operation or forward reference.");
            }
        }
        if (kind != "ProceduralModel" && (r.Operations.Length == 0 || r.OutputRegister < 1 || !PixelSource.IsValid(r.OutputRegister, r.Operations, r.Operations.Length)))
        {
            throw new InvalidDataException("Procedural pixel output register is invalid.");
        }
        if (r.OutputChannels is { } channels && (kind != "ProceduralMaterial" || channels.Length != 4 ||
                channels.Any(channel => channel is null ||
                channel.Register is { } register && (register < 1 || !PixelSource.IsValid(register, r.Operations, r.Operations.Length)) ||
                channel.Channel is < 0 or > 3 || !float.IsFinite(channel.Constant) || Math.Abs(channel.Constant) > 1000000)))
        {
            throw new InvalidDataException("Procedural Material RGBA output needs four channels, each an operation's value channel " +
                "(1..operations, X..W) or a finite constant.");
        }
        if (r.NormalRegister != 0 && kind != "ProceduralMaterial")
            throw new InvalidDataException("The Normal of the Result belongs to a Procedural Material: a texture has no surface. Take the wire away, and put the picture into the Normal of the material that uses it.");
        if (r.NormalRegister != 0 && (PixelSource.Row(r.NormalRegister) < 1 || !PixelSource.IsValid(r.NormalRegister, r.Operations, r.Operations.Length)))
            throw new InvalidDataException("The Normal of the Result reads an operation that is not there.");
        if (r.Repeat is { } repeat)
        {
            if (kind != "ProceduralTexture")
                throw new InvalidDataException("Repeat of the Result belongs to a Procedural Texture. Turn it off here, and read a texture that repeats.");
            foreach (var (source, slot) in new[] { (repeat.Start, "Start"), (repeat.Next, "Next") })
                if (PixelSource.Row(source) < 1 || !PixelSource.IsValid(source, r.Operations, r.Operations.Length))
                    throw new InvalidDataException($"Repeat is on, and nothing is wired to {slot} of the Result. " + (slot == "Start" ? "Start is the picture before the first step." : "Next is one step: what the next picture is, made of Last Picture."));
            if (repeat.Steps is < 1 or > MaximumRepeatSteps)
                throw new InvalidDataException($"Repeat of the Result has {repeat.Steps} steps; it can have 1 to {MaximumRepeatSteps}." + LimitRegistry.Cite("repeated-picture"));
            if (repeat.Cells is < MinimumRepeatCells or > MaximumRepeatCells)
                throw new InvalidDataException($"Repeat of the Result has {repeat.Cells} cells; it can have {MinimumRepeatCells} to {MaximumRepeatCells}." + LimitRegistry.Cite("repeated-picture"));
            if (repeat.Pictures is < 1 or > MaximumRepeatPictures)
                throw new InvalidDataException($"Repeat of the Result makes {repeat.Pictures} pictures; it can make 1 to {MaximumRepeatPictures}." + LimitRegistry.Cite("repeated-picture"));
        }
        if (kind == "ProceduralModel") GeometryBudget.Check(ProceduralGeometryGraph.Rows(r), _ => 0);
    }
    /// <summary>The pins of a Sweep node stand beside those of the modifiers, under the next number after theirs.</summary>
    public const int SweepStage = 13;
    /// <summary>Those of a Revolve node.</summary>
    public const int RevolveStage = 14;
    /// <summary>The pins of a Revolve with this profile (<see cref="GeometrySweep.Profiles"/>): its first value is another thing for each.</summary>
    public static int RevolvePins(int profile) => RevolveStage + 1 + profile;
    /// <summary>The names of the nodes of a model that can have pins, by <see cref="ProceduralModifier.Kind"/>.</summary>
    public static readonly string[] ModelStageNames = [.. ModifierNames, "Sweep", .. Enumerable.Repeat("Revolve", 1 + GeometrySweep.Profiles.Length)];
    public static string? ModelParameterName(int kind, int index)
    {
        if (kind < SweepStage && index is >= 12 and <= 14) return new[] { "CenterX", "CenterY", "CenterZ" }[index - 12];
        string[] names = kind switch
        {
            0 => ["Angle", "Speed"], 1 => ["Angle"], 2 => ["EndScale"], 3 => ["Amplitude", "Frequency", "Phase", "Speed"],
            4 => ["Angle", "Radius"], 5 => ["Amplitude", "Frequency", "Phase", "Speed", "Roughness"],
            6 => ["Blend", "Radius"], 7 => ["Distance"],
            8 => ["TranslateX", "TranslateY", "TranslateZ", "RotateX", "RotateY", "RotateZ", "ScaleX", "ScaleY", "ScaleZ"],
            10 => ["TranslateX", "TranslateY", "TranslateZ", "RotateX", "RotateY", "RotateZ", "ScaleX", "ScaleY", "ScaleZ", "Radius", "Sweep"],
            12 => ["Thickness", "Offset"], SweepStage => ["Radius", "Twist", "Start", "End"],
            RevolveStage => ["RadiusOrHeight", "Twist", "Start", "End"],
            RevolveStage + 1 => ["Radius", "Twist", "Start", "End"], RevolveStage + 2 => ["Height", "Twist", "Start", "End"],
            RevolveStage + 3 => ["RadiusScale", "Twist", "Start", "End"], _ => []
        };
        return index < names.Length ? names[index] : null;
    }

    /// <summary>The text key of a value of a modifier or an image operation. Solidify's Offset is another thing than an image's.</summary>
    public static string ParameterLabelKey(bool model, string name) => "Procedural.Parameter." + (!model && name == "Offset" ? "ImageOffset" : name);

    /// <summary>The label of an image node's value: that of its node file, which the canvas, the stack and the pins share.</summary>
    public static string PixelLabelKey(uint kind, string name) =>
        GraphNodeDefinition.Find(new("Image" + PixelNames[kind]))?.Parameters.FirstOrDefault(parameter => parameter.Id == ProceduralGraph.ParameterId(name))?.DisplayNameKey
        ?? ParameterLabelKey(false, name);

    /// <summary>The label where <see cref="PixelLabelKey"/> has no text: the name in the node file, as every graph shows it.</summary>
    public static string PixelLabelName(uint kind, string name) =>
        GraphNodeDefinition.Find(new("Image" + PixelNames[kind]))?.Parameters.FirstOrDefault(parameter => parameter.Id == ProceduralGraph.ParameterId(name))?.Name ?? name;

    public static string? PixelParameterName(int kind, int index)
    {
        string?[] names = kind switch
        {
            1 => ["Red", "Green", "Blue", "Alpha"],
            3 => ["ScaleU", "ScaleV", "OffsetU", "OffsetV", "Angle", "CenterU", "CenterV"],
            4 => ["DirectionU", "DirectionV", "Offset"], 5 => ["CenterU", "CenterV", "Scale"],
            6 => ["CenterU", "CenterV", "Radius", "Width", "Softness"],
            7 => ["FrequencyU", "FrequencyV", "Phase"], 8 => ["RepeatU", "RepeatV"],
            16 => ["Amplitude", "Center"], 22 => ["Blend"], 23 => ["Power"], 26 => ["Lower", "Upper"],
            27 => ["StartRed", "StartGreen", "StartBlue", "StartAlpha", "EndRed", "EndGreen", "EndBlue", "EndAlpha", "Lower", "Upper"],
            28 => ["Channel"], 30 or (int)SpriteFlipbookKind => ["TextureSlot"], 32 => ["Strength", "Step", "FlipY"],
            44 => ["SpriteCell"], 45 => ["SpriteValue"], (int)DistortionRingKind => ["Radius", "Width", "Strength"],
            (int)DepthFadeKind => ["FadeDistance"], (int)CameraFadeKind => ["FadeStart", "FadeLength"],
            39 => ["Columns", "Rows", "Loop", "StartFrame"],
            (int)DisplaceKind => ["Strength", "Direction"],
            (int)NoiseKind => ["ScaleU", "ScaleV", "TurnsU", "TurnsV", "Octaves", "Gain", "NoiseDistance", null, "Angle", "Frequency", "Spread", "Seconds"],
            (int)CurlNoiseKind => ["ScaleU", "ScaleV", "TurnsU", "TurnsV", "Octaves", "Gain", null, null, null, null, null, "Seconds"],
            (int)ScrollUvKind => ["TurnsU", "TurnsV", "Seconds"],
            (int)TilesKind => ["ScaleU", "ScaleV", "RowShift", "TileRows", "LineWidth", "Softness"],
            (int)ShapeKind => ["CenterU", "CenterV", "Size", "Angle", "Corners", "Dent", "Roundness", null, "Softness", "LineWidth"],
            (int)PolarUvKind => ["CenterU", "CenterV", "Scale", "Angle"], (int)ExposureCompensationKind => ["ExposureCompensation"],
            // Those of an input without a wire have its id, as in every graph.
            (int)DivideKind or (int)StepKind => ["B"], (int)ClampKind => ["B", "C"], (int)RemapKind => ["InLower", "InUpper", "OutLower", "OutUpper"],
            (int)LinesKind => ["Reach"], (int)FresnelKind => ["Exponent"], (int)LastPictureKind => ["CellsRight", "CellsUp"], _ => []
        };
        return index < names.Length ? names[index] : null;
    }

    /// <summary>Whether a value of an image node can be a pin of its Procedural Texture or Material: all but a texture slot, a choice from a list, the cell of a Last Picture and the reach that the compiler sorts lines by.</summary>
    public static bool CanExpose(uint kind, int index) => !SamplesTexture(kind) && kind is not (LinesKind or LastPictureKind) && !(kind == NoiseKind && index == 6) && !(kind == TilesKind && index == 3) && PixelParameterName((int)kind, index) is not null;

    /// <summary>Whether a value of an image node is a pin of its Procedural Texture or Material: only if the user exposed it.</summary>
    public static bool IsOuterPin(ProceduralPixelOperation op, int index) => CanExpose(op.Kind, index) && (op.Exposed >> index & 1) != 0 && PictureCards.Uses(op, index);

    /// <summary>Whether a value of a modifier is a pin of its Procedural Model: only if the user exposed it.</summary>
    public static bool IsOuterPin(ProceduralModifier modifier, int index) =>
        ModelParameterName(modifier.Kind, index) is not null && (modifier.Exposed >> index & 1) != 0;

    /// <summary>A producer with the pins of its stages. They come from its graph (<paramref name="child"/>).</summary>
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
        var recipe = child is null ? Default(Name(definition.Kind)!)
            : ProceduralGraph.IsModel(definition.Kind) ? new ProceduralRecipe { Modifiers = ProceduralGeometryGraph.PinModifiers(child).ToArray() }
            : new ProceduralRecipe { Operations = ProceduralPixelGraph.PinOperations(child).ToArray() };
        var ports = (definition.InputPorts ?? []).ToList();
        if (Name(definition.Kind) == "ProceduralMaterial")
        {
            var usedSlots = recipe.Operations
                .Where(op => SamplesTexture(op.Kind) && op.Values is { Length: > 0 })
                .Select(op => (int)Math.Round(op.Values[0]))
                .Where(slot => slot is >= 0 and < TextureSlots)
                .ToHashSet();
            ports.RemoveAll(port =>
                port.Id.StartsWith("texture", StringComparison.Ordinal) &&
                int.TryParse(port.Id.AsSpan(7), out var slot) &&
                !usedSlots.Contains(slot));
            // The definition names the first slots; the others look the same.
            ports.InsertRange(ports.Count(port => TextureSlot(port.Id) is not null), usedSlots.Order().Where(slot => ports.All(port => TextureSlot(port.Id) != slot))
                .Select(slot => new GraphInputPortDefinition("texture" + slot, "Texture " + slot, "ProceduralTexture", GraphPortCategory.Parameter) { DisplayNameKey = "Procedural.Port.Texture" + slot }));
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
                if (!scalarPins) values.Add(new NodeParameterDefinition(key, fullName, "vector4", JsonSerializer.SerializeToElement(data.Skip(block * 4).Take(4))) { Hidden = true });
                if (scalarPins)
                {
                    for (var c = 0; c < 4; ++c)
                    {
                        var j = block * 4 + c;
                        if (nameOf(j) is not { } slotName || isPin?.Invoke(j) == false) continue;
                        ports.Add(new(ScalarPort(id, j), slotName, "Float",
                            GroupHeader: firstScalar ? label : null)
                        {
                            Call = ProceduralGraph.ParameterId(slotName), // as the node inside calls it
                            ToolTip = $"{label} · {slotName}"
                        });
                        firstScalar = false;
                    }
                }
                else
                {
                    var portType = Enumerable.Range(1, 4).Last(width => nameOf(block * 4 + width - 1) is not null) switch { 1 => "Float", 2 => "FloatX2", 3 => "FloatX3", _ => "FloatX4" };
                    ports.Add(new(key, fullName, portType));
                }
            }
        }
        foreach (var (modifier, index) in recipe.Modifiers.Select((m, i) => (m, i)))
        {
            var label = string.IsNullOrWhiteSpace(modifier.Name) ? ModelStageNames[modifier.Kind] : modifier.Name.Trim();
            Add(modifier.Id, modifier.Values, $"{index + 1}. {label}",
                j => ModelParameterName(modifier.Kind, j), (modifier.Flags & 2) != 0 ? 4 : 3, j => IsOuterPin(modifier, j));
        }
        // Only the converter gives a model these.
        for (var block = 0; block < (LiberaFx.Converter.Cpu.GeometryRules.Of(parameters)?.OuterBlocks ?? 0); block++)
        {
            var port = LiberaFx.Converter.Cpu.GeometryRules.OuterPort(block);
            ports.Add(new(port, port, "FloatX4"));
            values.Add(new NodeParameterDefinition(port, port, "vector4", JsonSerializer.SerializeToElement(new float[4])) { Hidden = true });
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
