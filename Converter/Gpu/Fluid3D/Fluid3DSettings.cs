using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Converter.Gpu;

// Fluid 3D (docs/design/fluid-3d.md): smoke / ink, fuel-temperature combustion and grid
// water fraction on a collocated 3D grid. Canonical space: metres, Y up.
public enum Fluid3DModel { Smoke, Combustion, Water }

public sealed record Fluid3DForceNode
{
    public Guid Id { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? InputA { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? InputB { get; init; }
    // Same node kinds as Fluid 2D, evaluated with three components.
    public Fluid2DForceKind Kind { get; init; }
    public float X { get; init; }
    public float Y { get; init; }
    public float Z { get; init; }
    public float Strength { get; init; } = 1;
    public float Frequency { get; init; } = 1;
    public uint Seed { get; init; }
    public uint Octaves { get; init; } = 3;
    public float Roughness { get; init; } = .5f;
    public float AnimationSpeed { get; init; }
    /// <summary>A noise: <see cref="Seed"/> is added to the seed of the play, so each play has its own pattern.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool EachPlay { get; init; }
}

public enum Fluid3DLightSource { None, Scene, Own }
public enum Fluid3DLightDetail { Fine, Coarse }

/// <summary>
/// The light on smoke and fire (docs/design/fluid-3d-light.md). Colours are linear, 0 to 1. Source None keeps the values and
/// draws exactly like a fluid without this record.
/// </summary>
public sealed record Fluid3DLight
{
    public Fluid3DLightSource Source { get; init; }
    /// <summary>The cells of the light grid: Coarse has half as many per axis.</summary>
    public Fluid3DLightDetail Detail { get; init; }
    // Its own light, also used when a renderer gives no values: towards it, along the axes of the box.
    public float DirectionX { get; init; } = .5f;
    public float DirectionY { get; init; } = 1;
    public float DirectionZ { get; init; } = -.3f;
    public float ColorR { get; init; } = 1;
    public float ColorG { get; init; } = 1;
    public float ColorB { get; init; } = 1;
    public float Strength { get; init; } = 1;
    public float AmbientR { get; init; } = .2f;
    public float AmbientG { get; init; } = .24f;
    public float AmbientB { get; init; } = .3f;
    public float ShadowStrength { get; init; } = 1;
    // The part of the light that every shadow keeps.
    public float ShadowR { get; init; }
    public float ShadowG { get; init; }
    public float ShadowB { get; init; }
    /// <summary>How much brighter smoke gets with the light behind it.</summary>
    public float Through { get; init; } = .3f;
    // The smoke of a fire (smoke has its own colour).
    public float SmokeR { get; init; } = .18f;
    public float SmokeG { get; init; } = .17f;
    public float SmokeB { get; init; } = .16f;
    /// <summary>The light of a fire on its smoke; 1 is as much as the fire shows.</summary>
    public float FireStrength { get; init; } = 3;
    /// <summary>How far it reaches: part of the shortest side of the box.</summary>
    public float FireReach { get; init; } = .4f;
    /// <summary>The lights of Light Renderers near it light it too, at most 4 and without shadow.</summary>
    public bool EffectLights { get; init; } = true;
}

public sealed record Fluid3DSettings
{
    public int Version { get; init; } = 1;
    public Fluid3DModel Model { get; init; }
    public uint Width { get; init; } = 64;
    public uint Height { get; init; } = 64;
    public uint Depth { get; init; } = 64;
    public float DomainWidth { get; init; } = 1;
    public float DomainHeight { get; init; } = 1;
    public float DomainDepth { get; init; } = 1;
    public uint PressureIterations { get; init; } = 30;
    public float MaximumStep { get; init; } = 1f / 60;
    public uint MaximumSubsteps { get; init; } = 4;
    public float VelocityDissipation { get; init; } = .1f;
    public float DensityDissipation { get; init; } = .2f;
    public float Buoyancy { get; init; } = 1;
    public float Vorticity { get; init; }
    public bool SourceEnabled { get; init; } = true;
    /// <summary>As that of Fluid 2D.</summary>
    public bool SourceSetsSpeed { get; init; } = true;
    /// <summary>The source stops after this time of the simulation; 0: never.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public float SourceSeconds { get; init; }
    // Normalized position in the domain; radius in metres.
    public float SourceX { get; init; } = .5f;
    public float SourceY { get; init; } = .12f;
    public float SourceZ { get; init; } = .5f;
    public float SourceRadius { get; init; } = .08f;
    public float SourceAmount { get; init; } = 10;
    public float SourceVelocityX { get; init; }
    public float SourceVelocityY { get; init; } = 2;
    public float SourceVelocityZ { get; init; }
    // Combustion.
    public float FuelBurnRate { get; init; } = 4;
    public float IgnitionTemperature { get; init; } = .5f;
    public float HeatYield { get; init; } = 2;
    public float CoolingRate { get; init; } = 1;
    public float SourceTemperature { get; init; } = 1;
    // Water.
    public float Gravity { get; init; } = 9.81f;
    // Fraction of the domain height filled with water at the start.
    public float InitialWaterLevel { get; init; } = .3f;
    public float MaximumWaterSpeed { get; init; } = 4;
    public float ColorR { get; init; } = 1;
    public float ColorG { get; init; } = 1;
    public float ColorB { get; init; } = 1;
    public float ColorA { get; init; } = 1;
    // Rendering (Fluid3DVolume): density to absorption per metre, march steps, fire emission, water foam.
    public float Absorption { get; init; } = 20;
    public uint MarchSteps { get; init; } = 128;
    public float Emission { get; init; } = 1;
    public float Foam { get; init; } = 1;
    /// <summary>
    /// How much of the camera's exposure is taken out again: 0 follows it, 1 looks the same at every exposure
    /// (docs/design/fluid-3d.md §5.3).
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public float ExposureCompensation { get; init; }
    // World Field publication: cells denser than this become source points (§6.3).
    public float PublishThreshold { get; init; } = .1f;
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<Fluid3DForceNode>? Forces { get; init; }
    /// <summary>The light on smoke and fire; none: not lit.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Fluid3DLight? Light { get; init; }
    // Smoke with the shape of a Field (#528, docs/design/fluid-fill.md), which the pin Filled by names.
    /// <summary>The density where the Field that fills it is 1; none: 1.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public float? FillAmount { get; init; }
    /// <summary>How much noise eats from the edge of the shape, 0 to 1.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public float FillErosion { get; init; }
    /// <summary>The size of that noise in metres; none: 0.2.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public float? FillErosionSize { get; init; }
    /// <summary>Only that shape: nothing moves, and it is made again only when the shape changes.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool Still { get; init; }
}

public enum Fluid3DField
{
    // Published: two float4 per cell, the field (xyz effect-axes velocity, w density) at the cell index
    // and the heat (x temperature, y smoke, z water fraction) at cells + index. Read by particles,
    // the volume renderer and the World Field collector.
    Velocity, VelocityScratch, State, StateScratch, Divergence, Pressure, PressureScratch, Published
}

public enum Fluid3DPass
{
    Clear, InitializeWater, AdvectVelocity, ApplyForces, Divergence, Jacobi, ProjectVelocity, AdvectState, Publish, Output,
    // The numbers of the kernels (liberafx::gpu::Fluid3DPass); the engines dispatch 10 to 12 themselves.
    WaterSides = 13, MoveWater, WaterNormal, SharpenWater, Fill
}

public sealed record Fluid3DDispatch(Fluid3DPass Pass, Fluid3DField? Read0 = null,
    Fluid3DField? Read1 = null, Fluid3DField? Write0 = null, Fluid3DField? Write1 = null)
{
    // Kernel names of the SDK module Core/Shared/Shaders/Fluid3D.
    public string Kernel => Pass.ToString();
}

public sealed record Fluid3DFrame(uint Substeps, float StepDelta, double DiscardedDelta);
public sealed record Fluid3DResource(string Id, string Format, uint Width, uint Height, uint Depth, ulong Bytes);

public static class Fluid3DCompiler
{
    // The 256 MiB owned-buffer budget at 144 bytes per cell (nine Float4 fields, Published doubled).
    public const uint MaximumCells = 256u * 1024 * 1024 / 144; // 1,864,135
    public const int MaximumForceNodes = 8;
    // Nodes buffer: four float4 per force node.
    public const int NodeVectors = MaximumForceNodes * 4;
    public const int ConstantFloats = 10 * 4 + 2 * 16;

    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web)
    {
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        NumberHandling = JsonNumberHandling.Strict,
        WriteIndented = true,
        MaxDepth = 8,
        Converters = { new JsonStringEnumConverter(allowIntegerValues: false) }
    };

    public static ulong CellCount(Fluid3DSettings s) => (ulong)s.Width * s.Height * s.Depth;

    public static void Validate(Fluid3DSettings settings)
    {
        ArgumentNullException.ThrowIfNull(settings);
        ValidateForces(settings.Forces);
        if (settings.Version != 1 || !Enum.IsDefined(settings.Model) ||
            settings.Width is < 8 or > 256 || settings.Height is < 8 or > 256 || settings.Depth is < 8 or > 256 ||
            CellCount(settings) > MaximumCells ||
            settings.PressureIterations is < 1 or > 128 || settings.MaximumSubsteps is < 1 or > 64 ||
            !Range(settings.MaximumStep, .0001f, .05f) ||
            !Range(settings.DomainWidth, .001f, 10000) || !Range(settings.DomainHeight, .001f, 10000) ||
            !Range(settings.DomainDepth, .001f, 10000) ||
            !Range(settings.VelocityDissipation, 0, 100) || !Range(settings.DensityDissipation, 0, 100) ||
            !Range(settings.Buoyancy, -100, 100) || !Range(settings.Vorticity, 0, 100) ||
            !Range(settings.SourceX, 0, 1) || !Range(settings.SourceY, 0, 1) || !Range(settings.SourceZ, 0, 1) ||
            !Range(settings.SourceRadius, .0001f, 10000) || !Range(settings.SourceAmount, 0, 1000) ||
            !Range(settings.SourceVelocityX, -1000, 1000) || !Range(settings.SourceVelocityY, -1000, 1000) ||
            !Range(settings.SourceVelocityZ, -1000, 1000) ||
            !Range(settings.FuelBurnRate, 0, 100) || !Range(settings.IgnitionTemperature, .001f, 100) ||
            !Range(settings.HeatYield, 0, 100) || !Range(settings.CoolingRate, 0, 100) ||
            !Range(settings.SourceTemperature, 0, 100) ||
            !Range(settings.Gravity, .001f, 100) || !Range(settings.InitialWaterLevel, 0, 1) ||
            !Range(settings.MaximumWaterSpeed, .001f, 1000) ||
            !Range(settings.ColorR, 0, 1) || !Range(settings.ColorG, 0, 1) ||
            !Range(settings.ColorB, 0, 1) || !Range(settings.ColorA, 0, 1) ||
            !Range(settings.Absorption, 0, 10000) || settings.MarchSteps is < 8 or > 512 ||
            !Range(settings.Emission, 0, 100) || !Range(settings.Foam, 0, 10) || !Range(settings.PublishThreshold, 0, 1000) ||
            !Range(settings.ExposureCompensation, 0, 1) || settings.Light is { } light && !Valid(light) ||
            !Range(settings.SourceSeconds, 0, 10000) || settings.Still && settings.Model != Fluid3DModel.Smoke ||
            !Range(settings.FillAmount ?? 1, 0, 1000) || !Range(settings.FillErosion, 0, 1) || !Range(settings.FillErosionSize ?? .2f, .001f, 10000))
            throw new ArgumentException("Invalid or unsupported 3D fluid settings.", nameof(settings));
    }

    // validFluid3DLight (liberafx/engine/Fields/LbFluid3D.h).
    private static bool Valid(Fluid3DLight l) =>
        Enum.IsDefined(l.Source) && Enum.IsDefined(l.Detail) &&
        new[] { l.ColorR, l.ColorG, l.ColorB, l.AmbientR, l.AmbientG, l.AmbientB, l.ShadowR, l.ShadowG, l.ShadowB, l.Through,
            l.SmokeR, l.SmokeG, l.SmokeB, l.FireReach }.All(value => Range(value, 0, 1)) &&
        Range(l.DirectionX, -1000, 1000) && Range(l.DirectionY, -1000, 1000) && Range(l.DirectionZ, -1000, 1000) &&
        MathF.Abs(l.DirectionX) + MathF.Abs(l.DirectionY) + MathF.Abs(l.DirectionZ) >= .001f &&
        Range(l.Strength, 0, 100) && Range(l.ShadowStrength, 0, 4) && Range(l.FireStrength, 0, 100);

    /// <summary>Whether the light grid runs: water keeps its own look.</summary>
    public static bool Lit(Fluid3DSettings settings) =>
        settings.Light is { Source: not Fluid3DLightSource.None } && settings.Model != Fluid3DModel.Water;

    /// <summary>The cells of the light grid (fluid3DLightCells, LbFluid3DLight.h): at most 64 an axis and 32,768 in all.</summary>
    public static (uint X, uint Y, uint Z) LightCells(Fluid3DSettings settings)
    {
        (uint X, uint Y, uint Z) Cells(uint f) => ((settings.Width + f - 1) / f, (settings.Height + f - 1) / f, (settings.Depth + f - 1) / f);
        var divisor = 2u;
        while (Cells(divisor) is var c && (Math.Max(c.X, Math.Max(c.Y, c.Z)) > 64 || c.X * c.Y * c.Z > 32768)) divisor++;
        return Cells(settings.Light?.Detail == Fluid3DLightDetail.Coarse ? divisor * 2 : divisor);
    }

    /// <summary>The textures of a lit fluid: the light grid, and the embers when a fire lights its smoke.</summary>
    public static IReadOnlyList<Fluid3DResource> LightResources(Fluid3DSettings settings)
    {
        Validate(settings);
        if (!Lit(settings)) return [];
        var (x, y, z) = LightCells(settings);
        var grid = new Fluid3DResource("LightGrid", "Half4", x, y, z, 8ul * x * y * z);
        return settings.Model == Fluid3DModel.Combustion && settings.Light!.FireStrength > 0 ? [grid, grid with { Id = "Embers" }] : [grid];
    }

    public static void ValidateForces(IReadOnlyList<Fluid3DForceNode>? nodes)
    {
        if (nodes is null) return;
        if (nodes.Count > MaximumForceNodes) throw new ArgumentException("At most eight cell-force nodes are supported.");
        var ids = new HashSet<Guid>();
        foreach (var node in nodes)
        {
            if (node is null || node.Id == Guid.Empty || !Enum.IsDefined(node.Kind) ||
                node.InputA is { } a && !ids.Contains(a) || node.InputB is { } b && !ids.Contains(b) || !ids.Add(node.Id) ||
                !Range(node.X, -1000, 1000) || !Range(node.Y, -1000, 1000) || !Range(node.Z, -1000, 1000) ||
                !Range(node.Strength, 0, 100) || !Range(node.Frequency, .001f, 1000) || node.Seed > 16777215 ||
                node.Octaves is < 1 or > 8 || !Range(node.Roughness, 0, 1) || !Range(node.AnimationSpeed, -100, 100))
                throw new ArgumentException("Invalid cell-force node identity or parameters.");
        }
    }

    private static bool Range(float value, float minimum, float maximum) =>
        float.IsFinite(value) && value >= minimum && value <= maximum;

    public static string Serialize(Fluid3DSettings settings)
    {
        Validate(settings);
        return JsonSerializer.Serialize(settings, Json);
    }

    public static Fluid3DSettings Parse(string json)
    {
        if (json is null || json.Length > 32768) throw new ArgumentException("3D fluid settings exceed the input limit.", nameof(json));
        using (var document = JsonDocument.Parse(json, new JsonDocumentOptions { MaxDepth = 8 }))
        {
            if (document.RootElement.ValueKind != JsonValueKind.Object) throw new JsonException("3D fluid settings must be an object.");
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var property in document.RootElement.EnumerateObject())
                if (!names.Add(property.Name)) throw new JsonException("Duplicate 3D fluid settings property.");
        }
        var settings = JsonSerializer.Deserialize<Fluid3DSettings>(json, Json) ?? throw new JsonException("3D fluid settings are missing.");
        Validate(settings);
        return settings;
    }

    public static IReadOnlyList<Fluid3DResource> Resources(Fluid3DSettings settings)
    {
        Validate(settings);
        var bytes = CellCount(settings) * 16;
        return Enum.GetValues<Fluid3DField>().Select(field => new Fluid3DResource(field.ToString(), "Float4",
            settings.Width, settings.Height, settings.Depth, field == Fluid3DField.Published ? bytes * 2 : bytes)).ToList();
    }

    public static ulong OwnedBytes(Fluid3DSettings settings) => Resources(settings).Aggregate(0ul, (sum, r) => sum + r.Bytes);

    /// <summary>The passes of one substep (InitializeWater runs once, before the first step).</summary>
    public static IReadOnlyList<Fluid3DDispatch> Step(Fluid3DSettings settings)
    {
        Validate(settings);
        var passes = new List<Fluid3DDispatch>
        {
            new(Fluid3DPass.AdvectVelocity, Fluid3DField.Velocity, Write0: Fluid3DField.VelocityScratch),
            new(Fluid3DPass.ApplyForces, Fluid3DField.VelocityScratch, Fluid3DField.State, Fluid3DField.Velocity),
            new(Fluid3DPass.Divergence, Fluid3DField.Velocity, Fluid3DField.State, Fluid3DField.Divergence)
        };
        // Water warm-starts its pressure; air cells are pinned to zero by the Jacobi kernel.
        if (settings.Model != Fluid3DModel.Water) passes.Add(new(Fluid3DPass.Clear, Write0: Fluid3DField.Pressure));
        var pressure = Fluid3DField.Pressure;
        var scratch = Fluid3DField.PressureScratch;
        for (var index = 0u; index < JacobiIterations(settings); index++)
        {
            passes.Add(new(Fluid3DPass.Jacobi, pressure, Fluid3DField.Divergence, scratch));
            (pressure, scratch) = (scratch, pressure);
        }
        passes.Add(new(Fluid3DPass.ProjectVelocity, Fluid3DField.Velocity, pressure, Fluid3DField.VelocityScratch));
        if (settings.Model == Fluid3DModel.Water)
        {
            passes.Add(new(Fluid3DPass.WaterSides, Fluid3DField.Velocity, pressure, Fluid3DField.Divergence));
            passes.Add(new(Fluid3DPass.MoveWater, Fluid3DField.State, Fluid3DField.Divergence, Fluid3DField.StateScratch));
            passes.Add(new(Fluid3DPass.WaterNormal, Fluid3DField.StateScratch, Write0: Fluid3DField.State));
            passes.Add(new(Fluid3DPass.SharpenWater, Fluid3DField.State, Fluid3DField.Divergence, Fluid3DField.StateScratch));
        }
        else passes.Add(new(Fluid3DPass.AdvectState, Fluid3DField.State, Fluid3DField.VelocityScratch, Fluid3DField.StateScratch));
        passes.Add(new(Fluid3DPass.Publish, Fluid3DField.VelocityScratch, Fluid3DField.StateScratch,
            Fluid3DField.Velocity, Fluid3DField.State));
        passes.Add(new(Fluid3DPass.Output, Fluid3DField.Velocity, Fluid3DField.State, Fluid3DField.Published));
        return passes.AsReadOnly();
    }

    /// <summary>Water warm-starts from Pressure, so its count is rounded up to end there.</summary>
    public static uint JacobiIterations(Fluid3DSettings settings) =>
        settings.Model == Fluid3DModel.Water ? (settings.PressureIterations + 1) & ~1u : settings.PressureIterations;

    public static double MaximumStableStep(Fluid3DSettings settings)
    {
        var step = (double)settings.MaximumStep;
        if (settings.Model != Fluid3DModel.Water) return step;
        // Three-dimensional CFL bound; water kernels clamp their speed to MaximumWaterSpeed.
        return Math.Min(step, .4 / (settings.MaximumWaterSpeed * (settings.Width / (double)settings.DomainWidth +
            settings.Height / (double)settings.DomainHeight + settings.Depth / (double)settings.DomainDepth)));
    }

    // As longestFluid3DStep (LbFluid3D.h, #477): a frame over the budget takes longer steps, up to one cell of the fastest water.
    private static double LongestStep(Fluid3DSettings settings)
    {
        var step = MaximumStableStep(settings);
        if (settings.Model != Fluid3DModel.Water) return step;
        var cells = Math.Max(settings.Width / (double)settings.DomainWidth, Math.Max(settings.Height / (double)settings.DomainHeight,
            settings.Depth / (double)settings.DomainDepth));
        return Math.Min(settings.MaximumStep, Math.Max(step, 1 / (settings.MaximumWaterSpeed * cells)));
    }

    // Matches kLbFluid2DStepTolerance / kLbFluid3DStepTolerance (liberafx/engine/Fields/LbFluid2D.h, LbFluid3D.h).
    private const double StepTolerance = 1e-6;

    public static Fluid3DFrame Frame(Fluid3DSettings settings, double delta)
    {
        Validate(settings);
        if (!double.IsFinite(delta) || delta < 0) throw new ArgumentOutOfRangeException(nameof(delta));
        if (delta == 0) return new(0, 0, 0);
        var maximumStep = MaximumStableStep(settings);
        var duration = Math.Min(delta, LongestStep(settings) * settings.MaximumSubsteps);
        // #144 stage 5: a delta a tick above the maximum step (tick-grid frame times) does not add a substep.
        var substeps = (uint)Math.Clamp(Math.Ceiling(duration / maximumStep - StepTolerance), 1, settings.MaximumSubsteps);
        return new(substeps, (float)(duration / substeps), delta - duration);
    }

    /// <summary>
    /// The module constants in declaration order: Grid, Domain, Motion, Source, SourceVelocity, Model,
    /// Reaction, Color, Time, Fill (float4 each), then DomainToEffect and EffectToDomain (column-major float4x4).
    /// </summary>
    public static float[] Constants(Fluid3DSettings settings, float delta, double time = 0,
        float[]? domainToEffect = null, float[]? effectToDomain = null, int pushedBy = -1, int filledBy = -1)
    {
        Validate(settings);
        if (!Range(delta, 0, settings.MaximumStep)) throw new ArgumentOutOfRangeException(nameof(delta));
        if (!double.IsFinite(time) || time < 0) throw new ArgumentOutOfRangeException(nameof(time));
        float[] identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
        float[] values =
        [
            settings.Width, settings.Height, settings.Depth, delta,
            settings.DomainWidth, settings.DomainHeight, settings.DomainDepth, settings.Vorticity,
            settings.VelocityDissipation, settings.DensityDissipation, settings.Buoyancy, settings.SourceEnabled && (settings.SourceSeconds <= 0 || time < settings.SourceSeconds - 1e-5) ? settings.SourceSetsSpeed ? 1 : 2 : 0,
            settings.SourceX, settings.SourceY, settings.SourceZ, settings.SourceRadius,
            settings.SourceVelocityX, settings.SourceVelocityY, settings.SourceVelocityZ, settings.SourceAmount,
            (float)settings.Model, settings.Gravity, settings.InitialWaterLevel, settings.SourceTemperature,
            settings.FuelBurnRate, settings.IgnitionTemperature, settings.HeatYield, settings.CoolingRate,
            settings.ColorR, settings.ColorG, settings.ColorB, settings.ColorA,
            (float)(time % 4096), settings.Forces?.Count ?? 0, pushedBy + 1, settings.MaximumWaterSpeed,
            filledBy + 1, settings.FillAmount ?? 1, settings.FillErosion, settings.FillErosionSize ?? .2f
        ];
        return [.. values, .. domainToEffect ?? identity, .. effectToDomain ?? identity];
    }

    /// <summary>
    /// The Nodes buffer: per force node (kind, x, y, z), (frequency, seed, octaves, roughness),
    /// (animation speed, input A + 1, input B + 1, output), (strength, 0, 0, 0).
    /// </summary>
    public static float[] Nodes(Fluid3DSettings settings)
    {
        Validate(settings);
        var data = new float[NodeVectors * 4];
        var nodes = settings.Forces ?? [];
        for (var i = 0; i < nodes.Count; i++)
        {
            var node = nodes[i];
            var o = i * 16;
            data[o] = (float)node.Kind; data[o + 1] = node.X; data[o + 2] = node.Y; data[o + 3] = node.Z;
            data[o + 4] = node.Frequency; data[o + 5] = node.Seed; data[o + 6] = node.Octaves; data[o + 7] = node.Roughness;
            data[o + 8] = node.AnimationSpeed;
            data[o + 9] = node.InputA is { } a ? 1 + IndexOf(nodes, a) : 0;
            data[o + 10] = node.InputB is { } b ? 1 + IndexOf(nodes, b) : 0;
            data[o + 11] = node.Kind is not (Fluid2DForceKind.CellPosition or Fluid2DForceKind.Time or
                Fluid2DForceKind.Density or Fluid2DForceKind.Temperature) &&
                !nodes.Any(value => value.InputA == node.Id || value.InputB == node.Id) ? 1 : 0;
            data[o + 12] = node.Strength;
        }
        return data;
    }

    private static int IndexOf(IReadOnlyList<Fluid3DForceNode> nodes, Guid id)
    {
        for (var i = 0; i < nodes.Count; i++) if (nodes[i].Id == id) return i;
        return -1;
    }
}

public static class Fluid3DPresets
{
    public static string RendererMaterial(Fluid3DModel model) => model switch
    {
        Fluid3DModel.Water => "builtin:fluid3d-water",
        Fluid3DModel.Combustion => "builtin:fluid3d-fire",
        _ => "builtin:fluid3d-smoke"
    };

    public static Fluid3DSettings Create(Fluid3DModel model, uint size = 64)
    {
        var settings = new Fluid3DSettings { Model = model, Width = size, Height = size, Depth = size };
        return model switch
        {
            Fluid3DModel.Combustion => settings with
            {
                SourceTemperature = 2, FuelBurnRate = 4, IgnitionTemperature = .5f, HeatYield = 2,
                CoolingRate = .5f, SourceRadius = .1f, SourceVelocityY = .5f, Buoyancy = .5f,
                DensityDissipation = .2f, Vorticity = 2, ColorR = 1, ColorG = .35f, ColorB = .08f
            },
            Fluid3DModel.Water => settings with
            {
                InitialWaterLevel = .3f, Gravity = 9.81f, MaximumWaterSpeed = 4, PressureIterations = 60,
                MaximumSubsteps = 16, SourceEnabled = true, SourceY = .8f, SourceRadius = .08f, SourceAmount = 1,
                SourceVelocityY = -1, Buoyancy = 0, VelocityDissipation = 0, DensityDissipation = 0,
                ColorR = .1f, ColorG = .4f, ColorB = 1
            },
            _ => settings with { Vorticity = 1.5f }
        };
    }
}
