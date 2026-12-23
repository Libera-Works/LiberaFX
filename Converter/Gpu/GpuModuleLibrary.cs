using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;

namespace LiberaFx.Converter.Gpu;

/// <summary>One setting of a GPU module: its key in the template, display name, type (Float, Float2/3/4) and default.</summary>
public sealed record GpuModuleParameter(string Key, string Name, GpuType Type, double[] Default, string Description);

/// <summary>
/// A standard GPU particle module (#175 box 5, docs/design/gpu-standard-modules.md): a DSL snippet for one kernel stage
/// that does the same math as the CPU standard module <see cref="CpuModuleId"/> (#170). Settings become literals;
/// local names are prefixed per placement, so several modules (and the same module twice) join into one kernel text.
/// </summary>
public sealed record GpuModule(string Id, Guid CpuModuleId, string Name, KernelStage Stage,
    IReadOnlyList<GpuModuleParameter> Parameters, string Template, bool UsesRandom, string Description, string Differences = "")
{
    /// <summary>The attributes the snippet writes, from its template.</summary>
    public IReadOnlyList<string> Writes => Regex.Matches(Template, @"(?m)^\s*@([A-Za-z]+)(?:\.[xyzwrgba]+)?\s*[-+*/]?=")
        .Select(match => match.Groups[1].Value).Distinct(StringComparer.Ordinal).ToArray();
}

/// <summary>
/// The GPU counterparts of the CPU standard modules (#170) as DSL snippets. No runtime or format change: a snippet is
/// kernel text, compiled by <see cref="GpuDsl"/> like any other. Random modules draw <c>random(@Seed, n)</c> with the CPU
/// module's Sample Index as n: the same values as the CPU module for the same particle (#213, <see cref="GpuRandom"/>).
/// Curves of the CPU modules (Scale Curve, Alpha Curve) are not part of the snippets: add an FCurve in the kernel graph.
/// </summary>
public static class GpuModuleLibrary
{
    private static GpuModuleParameter F(string key, string name, double value, string description) => new(key, name, GpuType.Float, [value], description);
    private static GpuModuleParameter V2(string key, string name, double x, double y, string description) => new(key, name, GpuType.Float2, [x, y], description);
    private static GpuModuleParameter V3(string key, string name, double x, double y, double z, string description) => new(key, name, GpuType.Float3, [x, y, z], description);
    private static GpuModuleParameter C(string key, string name, double r, double g, double b, double a, string description) => new(key, name, GpuType.Float4, [r, g, b, a], description);
    private static Guid Cpu(int n) => Guid.Parse($"29000000-0000-4000-8000-0000000000{n:x2}");

    private const string LocationDifference = "Adds the place to Position; no Normal output.";
    private const string NormalizedAge = "let $age = saturate(@Age / max(@Lifetime, 0.000001));\n";
    // Fade in over the first {fadeIn} of life and out over the last {fadeOut} (fractions of life; 0 = off), as the CPU Envelope.
    private const string Envelope =
        "let $in = select(lessthan({fadeIn}, 0.000001), 1, saturate($age / max({fadeIn}, 0.000001)));\n" +
        "let $out = select(lessthan({fadeOut}, 0.000001), 1, saturate((1 - $age) / max({fadeOut}, 0.000001)));\n";

    /// <summary>The modules, in the CPU menu order.</summary>
    public static IReadOnlyList<GpuModule> Modules { get; } =
    [
        new("initializeParticle", Cpu(0x18), "Initialize Particle", KernelStage.Spawn,
            [F("lifeMin", "Life Min", 1, "Shortest life (s)."), F("lifeMax", "Life Max", 2, "Longest life (s)."),
             V2("size", "Size", .2, .2, "Size (m)."), F("sizeRandom", "Size Random", 0, "± fraction of the size, per particle."),
             C("color", "Color", 1, 1, 1, 1, "Start color."),
             F("rotationMin", "Rotation Min (deg)", 0, "Smallest start rotation."), F("rotationMax", "Rotation Max (deg)", 0, "Largest start rotation.")],
            """
            @Lifetime = lerp({lifeMin}, {lifeMax}, random(@Seed, 1000u));
            let $variation = lerp(1 - {sizeRandom}, 1 + {sizeRandom}, random(@Seed, 1001u));
            @Size = {size} * $variation;
            @Color = {color};
            @Rotation = lerp({rotationMin}, {rotationMax}, random(@Seed, 1002u)) * 0.017453292519943295;
            """, true, "Life, size, color and rotation of a new particle.", "No Mass: GPU particles have no inverse mass."),
        new("sphereLocation", Cpu(0x10), "Sphere Location", KernelStage.Spawn,
            [F("radius", "Radius", 1, "Sphere radius (m)."), F("innerRadiusRatio", "Inner Radius Ratio", 0, "0 = the whole inside, 1 = only the surface.")],
            """
            let $z = 2 * random(@Seed, 0u) - 1;
            let $angle = random(@Seed, 0u, 1u) * 6.283185307179586;
            let $side = sqrt(max(1 - $z * $z, 0));
            let $ratio = lerp(saturate({innerRadiusRatio}), 1, pow(random(@Seed, 1u), 0.3333333333333333));
            @Position += float3(cos($angle) * $side, sin($angle) * $side, $z) * ($ratio * {radius});
            """, true, "Moves a new particle to a random place in a sphere or on its surface. Place it after the position is set.", LocationDifference),
        new("boxLocation", Cpu(0x11), "Box Location", KernelStage.Spawn,
            [V3("size", "Size", 1, 1, 1, "Full size of the box (m).")],
            """
            @Position += float3(random(@Seed, 0u) - 0.5, random(@Seed, 1u) - 0.5, random(@Seed, 2u) - 0.5) * {size};
            """, true, "Moves a new particle to a random place in a box. Place it after the position is set.", LocationDifference),
        new("torusLocation", Cpu(0x12), "Torus Location", KernelStage.Spawn,
            [F("majorRadius", "Major Radius", 1, "Radius of the ring (m)."), F("minorRadius", "Minor Radius", .25, "Radius of the tube (m); 0 = a circle."),
             F("innerRatio", "Inner Ratio", 0, "0 = the whole tube, 1 = only its surface.")],
            """
            let $ring = random(@Seed, 0u) * 6.283185307179586;
            let $tube = random(@Seed, 1u) * 6.283185307179586;
            let $minor = lerp(saturate({innerRatio}), 1, sqrt(random(@Seed, 2u))) * {minorRadius};
            let $radius = {majorRadius} + $minor * cos($tube);
            @Position += float3($radius * cos($ring), $minor * sin($tube), $radius * sin($ring));
            """, true, "Moves a new particle to a random place in a ring on the ground, or on a circle (Minor Radius 0). Place it after the position is set.", LocationDifference),
        new("addVelocity", Cpu(0x19), "Add Velocity", KernelStage.Spawn,
            [V3("direction", "Direction", 0, 1, 0, "Axis of the cone."), F("coneAngle", "Cone Angle (deg)", 20, "Half angle of the cone."),
             F("speedMin", "Speed Min", 1, "Slowest speed (m/s)."), F("speedMax", "Speed Max", 2, "Fastest speed (m/s).")],
            """
            let $axis = normalize({direction});
            let $cosTheta = lerp(1, cos({coneAngle} * 0.017453292519943295), random(@Seed, 1010u));
            let $sinTheta = sqrt(max(1 - $cosTheta * $cosTheta, 0));
            let $phi = random(@Seed, 1011u) * 6.283185307179586;
            let $helper = select(lessthan(abs($axis.y), 0.999), float3(0, 1, 0), float3(1, 0, 0));
            let $side = normalize(cross($helper, $axis));
            let $other = cross($axis, $side);
            let $unit = $axis * $cosTheta + $side * ($sinTheta * cos($phi)) + $other * ($sinTheta * sin($phi));
            @Velocity += $unit * lerp({speedMin}, {speedMax}, random(@Seed, 1012u));
            """, true, "Adds a speed in a random direction inside a cone."),
        new("addVelocityFromPoint", Cpu(0x1a), "Add Velocity from Point", KernelStage.Spawn,
            [V3("point", "Point", 0, 0, 0, "Center the particles fly away from."),
             F("speedMin", "Speed Min", 1, "Slowest speed (m/s)."), F("speedMax", "Speed Max", 2, "Fastest speed (m/s).")],
            """
            @Velocity += normalize(@Position - {point}) * lerp({speedMin}, {speedMax}, random(@Seed, 1020u));
            """, true, "Adds a speed away from a point (a radial burst). Place it after the position is set."),
        new("sizeOverLife", Cpu(0x1b), "Size over Life", KernelStage.Update,
            [V2("size", "Size", .2, .2, "Size (m)."), F("sizeRandom", "Size Random", 0, "± fraction, the same draw as Initialize Particle."),
             F("startScale", "Start Scale", 1, "Scale at birth."), F("endScale", "End Scale", 1, "Scale at death.")],
            NormalizedAge + """
            let $variation = lerp(1 - {sizeRandom}, 1 + {sizeRandom}, random(@Seed, 1001u));
            @Size = {size} * (lerp({startScale}, {endScale}, $age) * $variation);
            """, true, "Scales the size from Start to End over the particle's life.", "No Scale Curve."),
        new("colorOverLife", Cpu(0x1c), "Color over Life", KernelStage.Update,
            [C("startColor", "Start Color", 1, 1, 1, 1, "Color at birth."), C("endColor", "End Color", 1, 1, 1, 1, "Color at death."),
             F("fadeIn", "Fade In", 0, "Fraction of life to fade in over (0 = off)."), F("fadeOut", "Fade Out", 0, "Fraction of life to fade out over (0 = off).")],
            NormalizedAge + Envelope + """
            let $color = lerp({startColor}, {endColor}, $age);
            @Color = float4($color.x, $color.y, $color.z, $color.w * ($in * $out));
            """, false, "Blends the color from Start to End over life, with an alpha fade in and out.", "No Alpha Curve."),
        new("alphaOverLife", Cpu(0x1d), "Alpha over Life", KernelStage.Update,
            [F("opacity", "Opacity", 1, "Alpha in the middle of life."),
             F("fadeIn", "Fade In", 0, "Fraction of life to fade in over (0 = off)."), F("fadeOut", "Fade Out", 1, "Fraction of life to fade out over (0 = off).")],
            NormalizedAge + Envelope + """
            @Color.w = $in * $out * {opacity};
            """, false, "Sets the alpha from a fade in, a fade out and an opacity; keeps the color.", "No Alpha Curve."),
        new("velocityOverLife", Cpu(0x1e), "Velocity over Life", KernelStage.Update,
            [V3("startVelocity", "Start Velocity", 0, 0, 0, "Extra velocity at birth (m/s)."), V3("endVelocity", "End Velocity", 0, 0, 0, "Extra velocity at death (m/s).")],
            NormalizedAge + """
            @Position += lerp({startVelocity}, {endVelocity}, $age) * dt;
            """, false, "Moves the particle by an extra velocity that changes over life (Velocity itself is kept)."),
        new("rotationOverLife", Cpu(0x1f), "Rotation over Life", KernelStage.Update,
            [F("start", "Start (deg)", 0, "Rotation at birth."), F("end", "End (deg)", 360, "Rotation at death.")],
            NormalizedAge + """
            @Rotation = lerp({start}, {end}, $age) * 0.017453292519943295;
            """, false, "Turns the particle from Start to End over life."),
        new("rotationRate", Cpu(0x20), "Rotation Rate", KernelStage.Update,
            [F("rate", "Rate (deg/s)", 90, "Turning speed."), F("rateRandom", "Rate Random (deg/s)", 0, "± random speed per particle.")],
            """
            @Rotation += ({rate} + lerp(-{rateRandom}, {rateRandom}, random(@Seed, 1030u))) * 0.017453292519943295 * dt;
            """, true, "Turns the particle at a steady rate."),
        new("sizeBySpeed", Cpu(0x21), "Size by Speed", KernelStage.Update,
            [V2("size", "Size", .2, .2, "Size (m)."), F("speedMin", "Speed Min", 0, "Speed of Scale at Min."), F("speedMax", "Speed Max", 5, "Speed of Scale at Max."),
             F("scaleMin", "Scale at Min", 1, "Scale when slow."), F("scaleMax", "Scale at Max", 2, "Scale when fast.")],
            """
            let $ratio = saturate((length(@Velocity) - {speedMin}) / max({speedMax} - {speedMin}, 0.000001));
            @Size = {size} * lerp({scaleMin}, {scaleMax}, $ratio);
            """, false, "Scales the size by the speed."),
        new("colorBySpeed", Cpu(0x22), "Color by Speed", KernelStage.Update,
            [C("slowColor", "Slow Color", 1, 1, 1, 1, "Color when slow."), C("fastColor", "Fast Color", 1, .4, .1, 1, "Color when fast."),
             F("speedMin", "Speed Min", 0, "Speed of the Slow Color."), F("speedMax", "Speed Max", 5, "Speed of the Fast Color.")],
            """
            let $ratio = saturate((length(@Velocity) - {speedMin}) / max({speedMax} - {speedMin}, 0.000001));
            @Color = lerp({slowColor}, {fastColor}, $ratio);
            """, false, "Blends the color by the speed."),
        new("limitVelocity", Cpu(0x23), "Limit Velocity", KernelStage.Update,
            [F("maxSpeed", "Max Speed", 5, "Highest speed (m/s)."), F("dampen", "Dampen", 1, "0 = no limit, 1 = clamp to Max Speed.")],
            """
            let $limit = min({maxSpeed} / max(length(@Velocity), 0.000001), 1);
            @Velocity *= lerp(1, $limit, saturate({dampen}));
            """, false, "Slows particles that are faster than Max Speed."),
        new("inheritVelocity", Cpu(0x24), "Inherit Velocity", KernelStage.Spawn,
            [F("amount", "Amount", 1, "Fraction of the emitter's velocity.")],
            """
            @Velocity += emitterDeltaPosition / max(dt, 0.0001) * {amount};
            """, false, "Adds the emitter's velocity (from its move this frame)."),
        new("pointAttractionForce", Cpu(0x26), "Point Attraction Force", KernelStage.Update,
            [V3("point", "Point", 0, 0, 0, "Attracting point."), F("strength", "Strength", 5, "Acceleration toward the point (m/s²)."),
             F("radius", "Radius", 0, "Falloff radius: full at the point, 0 at Radius (0 = no falloff).")],
            """
            let $toPoint = {point} - @Position;
            let $falloff = select(lessthan({radius}, 0.000001), 1, saturate(1 - length($toPoint) / max({radius}, 0.000001)));
            @Velocity += normalize($toPoint) * ({strength} * $falloff * dt);
            """, false, "Pulls particles toward a point."),
        new("killInSphere", Cpu(0x27), "Kill in Sphere", KernelStage.Update,
            [V3("center", "Center", 0, 0, 0, "Sphere center."), F("radius", "Radius", 1, "Sphere radius."),
             F("invert", "Invert", 0, "1 = kill outside the sphere instead.")],
            """
            let $inside = select(lessthan({radius}, length(@Position - {center})), 0, 1);
            @Lifetime = lerp(@Lifetime, 0, abs($inside - {invert}));
            """, false, "Removes particles inside (or outside) a sphere."),
        new("killInBox", Cpu(0x28), "Kill in Box", KernelStage.Update,
            [V3("center", "Center", 0, 0, 0, "Box center."), V3("halfSize", "Half Size", .5, .5, .5, "Half the box size."),
             F("invert", "Invert", 0, "1 = kill outside the box instead.")],
            """
            let $local = @Position - {center};
            let $half = {halfSize};
            let $inside = select(lessthan($half.x, abs($local.x)), 0, 1) * select(lessthan($half.y, abs($local.y)), 0, 1) * select(lessthan($half.z, abs($local.z)), 0, 1);
            @Lifetime = lerp(@Lifetime, 0, abs($inside - {invert}));
            """, false, "Removes particles inside (or outside) a box."),
    ];

    /// <summary>CPU standard modules that GPU particles already use as they are, and why no snippet exists.</summary>
    public static IReadOnlyList<(Guid CpuModuleId, string Name, string Use)> SharedWithCpu { get; } =
    [
        (Cpu(0x25), "Spawn per Unit Distance", "Emission graph: GPU particles are spawned by the same CPU Emission graph, so place the CPU module there."),
        (Cpu(0x29), "Camera Offset", "Render Graph: a renderer's Render Graph is the same graph for CPU and GPU particles, so place the CPU module there."),
    ];

    public static GpuModule Find(string idOrName) =>
        Modules.SingleOrDefault(module => string.Equals(module.Id, idOrName, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(module.Name, idOrName, StringComparison.OrdinalIgnoreCase))
        ?? throw new ArgumentException($"Unknown GPU module '{idOrName}'. Modules: {string.Join(", ", Modules.Select(module => module.Id))}.", nameof(idOrName));

    /// <summary>
    /// The snippet with its settings as literals (missing settings keep their defaults) and its local names prefixed
    /// with <paramref name="prefix"/> (default: the module id), so it joins other snippets in one kernel text.
    /// </summary>
    public static string Text(string idOrName, IReadOnlyDictionary<string, double[]>? settings = null, string? prefix = null)
    {
        var module = Find(idOrName);
        foreach (var key in settings?.Keys ?? Enumerable.Empty<string>())
            if (!module.Parameters.Any(parameter => parameter.Key == key || parameter.Name == key))
                throw new ArgumentException($"{module.Name} has no setting '{key}'. Settings: {string.Join(", ", module.Parameters.Select(p => p.Key))}.", nameof(settings));
        var text = module.Template;
        foreach (var parameter in module.Parameters)
        {
            var value = settings is null ? parameter.Default
                : settings.TryGetValue(parameter.Key, out var byKey) ? byKey
                : settings.TryGetValue(parameter.Name, out var byName) ? byName : parameter.Default;
            text = text.Replace("{" + parameter.Key + "}", Literal(parameter, value), StringComparison.Ordinal);
        }
        return text.Replace("$", (prefix ?? module.Id) + "_", StringComparison.Ordinal).TrimEnd() + "\n";
    }

    /// <summary>Several snippets of one stage joined into one kernel text, each with its own local-name prefix.</summary>
    public static string Compose(params (string Module, IReadOnlyDictionary<string, double[]>? Settings)[] modules)
    {
        var text = new StringBuilder();
        var stages = new HashSet<KernelStage>();
        for (var index = 0; index < modules.Length; index++)
        {
            var module = Find(modules[index].Module);
            stages.Add(module.Stage);
            text.Append("// ").Append(module.Name).Append('\n').Append(Text(module.Id, modules[index].Settings, $"m{index}_{module.Id}"));
        }
        if (stages.Count > 1) throw new ArgumentException("Modules of one kernel text must share a stage (Spawn or Update).", nameof(modules));
        return text.ToString();
    }

    private static string Literal(GpuModuleParameter parameter, double[] value)
    {
        var width = parameter.Type switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, _ => 1 };
        if (value.Length != width || value.Any(number => !double.IsFinite(number)))
            throw new ArgumentException($"Setting '{parameter.Key}' needs {width} finite number(s).");
        string Number(double number) => number.ToString("R", CultureInfo.InvariantCulture) is var text && text.StartsWith('-') ? $"({text})" : number.ToString("R", CultureInfo.InvariantCulture);
        return width == 1 ? Number(value[0]) : $"float{width}({string.Join(", ", value.Select(Number))})";
    }
}
