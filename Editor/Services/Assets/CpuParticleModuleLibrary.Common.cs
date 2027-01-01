using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

// #170: the everyday modules of other engines (Initialize Particle, Add Velocity, Size / Color / Alpha / Velocity /
// Rotation over Life, by Speed, Limit / Inherit Velocity, Spawn per Unit Distance, Point Attraction, Kill in Volume,
// Camera Offset) as locked standard Graph Groups built from ordinary nodes. Modules that read the particle (its
// Seed, Age and Life) use Particle Stage Input inside, so they are placed in a CPU particle's Spawn or Update.
// Random values use Sample Indices from 1000 up so they never repeat the values of a user's own Random nodes, and
// Size over Life / Size by Speed draw the same size variation as Initialize Particle (Sample Index 1001).
public static partial class CpuParticleModuleLibrary
{
    public static readonly Guid InitializeParticleId = Guid.Parse("29000000-0000-4000-8000-000000000018");
    public static readonly Guid AddVelocityId = Guid.Parse("29000000-0000-4000-8000-000000000019");
    public static readonly Guid AddVelocityFromPointId = Guid.Parse("29000000-0000-4000-8000-00000000001a");
    public static readonly Guid SizeOverLifeId = Guid.Parse("29000000-0000-4000-8000-00000000001b");
    public static readonly Guid ColorOverLifeId = Guid.Parse("29000000-0000-4000-8000-00000000001c");
    public static readonly Guid AlphaOverLifeId = Guid.Parse("29000000-0000-4000-8000-00000000001d");
    public static readonly Guid VelocityOverLifeId = Guid.Parse("29000000-0000-4000-8000-00000000001e");
    public static readonly Guid RotationOverLifeId = Guid.Parse("29000000-0000-4000-8000-00000000001f");
    public static readonly Guid RotationRateId = Guid.Parse("29000000-0000-4000-8000-000000000020");
    public static readonly Guid SizeBySpeedId = Guid.Parse("29000000-0000-4000-8000-000000000021");
    public static readonly Guid ColorBySpeedId = Guid.Parse("29000000-0000-4000-8000-000000000022");
    public static readonly Guid LimitVelocityId = Guid.Parse("29000000-0000-4000-8000-000000000023");
    public static readonly Guid InheritVelocityId = Guid.Parse("29000000-0000-4000-8000-000000000024");
    public static readonly Guid SpawnPerUnitDistanceId = Guid.Parse("29000000-0000-4000-8000-000000000025");
    public static readonly Guid PointAttractionForceId = Guid.Parse("29000000-0000-4000-8000-000000000026");
    public static readonly Guid KillInSphereId = Guid.Parse("29000000-0000-4000-8000-000000000027");
    public static readonly Guid KillInBoxId = Guid.Parse("29000000-0000-4000-8000-000000000028");
    public static readonly Guid CameraOffsetId = Guid.Parse("29000000-0000-4000-8000-000000000029");
    public static readonly Guid OneByOneId = Guid.Parse("29000000-0000-4000-8000-00000000002b");
    public static readonly Guid EndInWaterId = Guid.Parse("29000000-0000-4000-8000-00000000002c");
    public static readonly Guid KeepHeightId = Guid.Parse("29000000-0000-4000-8000-00000000002d");
    public static readonly Guid FadeByDistanceId = Guid.Parse("29000000-0000-4000-8000-00000000002e");
    public static readonly Guid TwinkleId = Guid.Parse("29000000-0000-4000-8000-00000000002f");
    public static readonly Guid FlatOnGroundId = Guid.Parse("29000000-0000-4000-8000-000000000030");
    public static readonly Guid StretchBySpeedId = Guid.Parse("29000000-0000-4000-8000-000000000031");
    public static readonly Guid ModelLookAtId = Guid.Parse("29000000-0000-4000-8000-000000000032");

    /// <summary>Exposed curve items: Size over Life's scale curve and the alpha curves of Color / Alpha over Life.</summary>
    public static readonly Guid SizeCurveItemId = Guid.Parse("291bffff-0000-4000-8000-000000000001");
    public static readonly Guid ColorAlphaCurveItemId = Guid.Parse("291cffff-0000-4000-8000-000000000001");
    public static readonly Guid ColorKeysItemId = Guid.Parse("291cffff-0000-4000-8000-000000000002"), ColorBetweenItemId = Guid.Parse("291cffff-0000-4000-8000-000000000003");
    public static readonly Guid AlphaCurveItemId = Guid.Parse("291dffff-0000-4000-8000-000000000001");

    /// <summary>The Random Sample Index Initialize Particle uses for the size variation (Size over Life repeats it).</summary>
    public const double SizeVariationSampleIndex = 1001;

    private static readonly (Guid Id, string Name, Func<GraphSnapshot> Create)[] CommonModules =
    [
        (InitializeParticleId, "Initialize Particle", CreateInitializeParticle),
        (AddVelocityId, "Add Velocity", CreateAddVelocity),
        (AddVelocityFromPointId, "Add Velocity from Point", CreateAddVelocityFromPoint),
        (SizeOverLifeId, "Size over Life", CreateSizeOverLife),
        (ColorOverLifeId, "Color over Life", CreateColorOverLife),
        (AlphaOverLifeId, "Alpha over Life", CreateAlphaOverLife),
        (VelocityOverLifeId, "Velocity over Life", CreateVelocityOverLife),
        (RotationOverLifeId, "Rotation over Life", CreateRotationOverLife),
        (RotationRateId, "Rotation Rate", CreateRotationRate),
        (SizeBySpeedId, "Size by Speed", CreateSizeBySpeed),
        (ColorBySpeedId, "Color by Speed", CreateColorBySpeed),
        (LimitVelocityId, "Limit Velocity", CreateLimitVelocity),
        (InheritVelocityId, "Inherit Velocity", CreateInheritVelocity),
        (SpawnPerUnitDistanceId, "Spawn per Unit Distance", CreateSpawnPerUnitDistance),
        (PointAttractionForceId, "Point Attraction Force", CreatePointAttractionForce),
        (KillInSphereId, "Kill in Sphere", CreateKillInSphere),
        (KillInBoxId, "Kill in Box", CreateKillInBox),
        (CameraOffsetId, "Camera Offset", CreateCameraOffset),
        (OneByOneId, "One by One", CreateOneByOne),
        (EndInWaterId, "End in Water", CreateEndInWater),
        (FlatOnGroundId, "Flat on Ground", CreateFlatOnGround),
        (StretchBySpeedId, "Stretch by Speed", CreateStretchBySpeed),
        (ModelLookAtId, "Model Look At", CreateModelLookAt),
        (KeepHeightId, "Keep Height", CreateKeepHeight),
        (FadeByDistanceId, "Fade by Distance", CreateFadeByDistance),
        (TwinkleId, "Twinkle", CreateTwinkle)
    ];

    /// <summary>The #170 modules, in menu order.</summary>
    public static IReadOnlyList<Guid> CommonModuleIds => CommonModules.Select(module => module.Id).ToArray();

    private static bool TryCreateCommon(Guid id, out GroupAsset asset)
    {
        foreach (var module in CommonModules)
        {
            if (module.Id != id) continue;
            asset = new GroupAsset(GroupAssetLibrary.CurrentFormatVersion, id, module.Name, 1, true, module.Create()) { Origin = GroupAssetOrigin.Standard };
            return true;
        }
        asset = null!;
        return false;
    }

    private const double DegreesToRadians = Math.PI / 180.0;

    // Seeded by the particle; min and max come from module inputs.
    private static Guid RandomBetween(Builder b, Guid attrs, string name, double sampleIndex, Guid min, Guid max)
    {
        var random = b.Node("RandomFloat", name, ("sampleIndex", "float", sampleIndex));
        b.Connect(attrs, random, "seed", "seed");
        b.Connect(min, random, "min");
        b.Connect(max, random, "max");
        return random;
    }

    // 1 - spread and 1 + spread: the range of a ± fraction.
    private static (Guid Low, Guid High) Spread(Builder b, Guid spread, string name)
    {
        var low = b.Node("Subtract", name + " Low", ("a", "float", 1d));
        b.Connect(spread, low, "b");
        var high = b.Node("Add", name + " High", ("a", "float", 1d));
        b.Connect(spread, high, "b");
        return (low, high);
    }

    // Age / Life of the particle, 0 to 1.
    private static Guid NormalizedAge(Builder b, Guid attrs)
    {
        var safeLife = b.Node("Max", "Safe Life", ("b", "float", 1e-6));
        b.Connect(attrs, safeLife, "a", "life");
        var ratio = b.Node("Divide", "Age / Life");
        b.Connect(attrs, ratio, "a", "age");
        b.Connect(safeLife, ratio, "b");
        return b.Unary("Saturate", ratio, "Normalized Age");
    }

    // A value that is 1 when the input is at least the edge (Step), so a zero setting can switch a term off.
    private static Guid Enabled(Builder b, Guid value, string name)
    {
        var step = b.Node("Step", name, ("b", "float", 1e-6));
        b.Connect(value, step, "a");
        return step;
    }

    // Fade-in over the first Fade In of life and fade-out over the last Fade Out (fractions of life; 0 = off).
    private static Guid Envelope(Builder b, Guid normalizedAge, Guid fadeIn, Guid fadeOut)
    {
        var safeIn = b.Node("Max", "Safe Fade In", ("b", "float", 1e-6));
        b.Connect(fadeIn, safeIn, "a");
        var rising = b.Unary("Saturate", b.Binary("Divide", normalizedAge, safeIn, "Age / Fade In"), "Fade In Ramp");
        var inFactor = b.Node("Lerp", "Fade In Factor", ("a", "float", 1d));
        b.Connect(rising, inFactor, "b");
        b.Connect(Enabled(b, fadeIn, "Fade In On"), inFactor, "c");
        var remaining = b.Node("Subtract", "1 - Normalized Age", ("a", "float", 1d));
        b.Connect(normalizedAge, remaining, "b");
        var safeOut = b.Node("Max", "Safe Fade Out", ("b", "float", 1e-6));
        b.Connect(fadeOut, safeOut, "a");
        var falling = b.Unary("Saturate", b.Binary("Divide", remaining, safeOut, "Remaining / Fade Out"), "Fade Out Ramp");
        var outFactor = b.Node("Lerp", "Fade Out Factor", ("a", "float", 1d));
        b.Connect(falling, outFactor, "b");
        b.Connect(Enabled(b, fadeOut, "Fade Out On"), outFactor, "c");
        return b.Binary("Multiply", inFactor, outFactor, "Fade Envelope");
    }

    private static Guid Scale3(Builder b, Guid vector, Guid scalar, string name) =>
        b.Binary("MultiplyVector3", vector, b.Unary("ScalarToVector3", scalar, name + " ×3"), name);

    private static Guid Scale2(Builder b, Guid vector, Guid scalar, string name) =>
        b.Binary("MultiplyVector2", vector, b.Unary("ScalarToVector2", scalar, name + " ×2"), name);

    // Saturate((Speed - Min) / (Max - Min)).
    private static Guid SpeedRatio(Builder b, Guid velocity, Guid speedMin, Guid speedMax)
    {
        var speed = b.Unary("LengthVector3", velocity, "Speed");
        var above = b.Binary("Subtract", speed, speedMin, "Speed - Min");
        var range = b.Node("Max", "Safe Range", ("b", "float", 1e-6));
        b.Connect(b.Binary("Subtract", speedMax, speedMin, "Max - Min"), range, "a");
        return b.Unary("Saturate", b.Binary("Divide", above, range, "Speed Ratio Raw"), "Speed Ratio");
    }

    // #138: how far number n is on its way when each one starts Delay later than the one before it.
    private static GraphSnapshot CreateOneByOne()
    {
        var b = new Builder("OneByOne");
        var time = b.InputFloat("Time", 0d);
        var number = b.InputFloat("Number", 0d);
        var delay = b.InputFloat("Delay", .1, setting: true);
        var duration = b.InputFloat("Duration", .5, setting: true);
        var since = b.Binary("Subtract", time, b.Binary("Multiply", number, delay, "Waits for its turn"), "Seconds since its turn");
        var safe = b.Node("Max", "Safe Duration", ("b", "float", .001));
        b.Connect(duration, safe, "a");
        b.OutputFloat("Amount", b.Unary("Saturate", b.Binary("Divide", since, safe, "Part of the way"), "0 before, 1 after"));
        return b.Build();
    }

    private static GraphSnapshot CreateInitializeParticle()
    {
        var b = new Builder("InitializeParticle");
        var lifeMin = b.InputFloat("Life Min", 1d, setting: true);
        var lifeMax = b.InputFloat("Life Max", 2d, setting: true);
        var size = b.InputVec2("Size", [.2, .2], setting: true);
        var sizeRandom = b.InputFloat("Size Random", 0d, setting: true);
        var color = b.InputColor("Color", [1, 1, 1, 1], setting: true);
        var rotationMin = b.InputFloat("Rotation Min (deg)", 0d, setting: true);
        var rotationMax = b.InputFloat("Rotation Max (deg)", 0d, setting: true);
        var mass = b.InputFloat("Mass", 1d, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        var life = RandomBetween(b, attrs, "Random Life", 1000, lifeMin, lifeMax);
        var (low, high) = Spread(b, sizeRandom, "Size Variation");
        var variation = RandomBetween(b, attrs, "Random Size Scale", SizeVariationSampleIndex, low, high);
        var startSize = Scale2(b, size, variation, "Start Size");
        var degrees = RandomBetween(b, attrs, "Random Rotation", 1002, rotationMin, rotationMax);
        var rotation = b.Node("Multiply", "Rotation (rad)", ("b", "float", DegreesToRadians));
        b.Connect(degrees, rotation, "a");
        var safeMass = b.Node("Max", "Safe Mass", ("b", "float", 1e-6));
        b.Connect(mass, safeMass, "a");
        var inverseMass = b.Node("Divide", "1 / Mass", ("a", "float", 1d));
        b.Connect(safeMass, inverseMass, "b");
        b.OutputFloat("Life", life);
        b.OutputVec2("Size", startSize);
        b.OutputColor("Color", color);
        b.OutputFloat("Rotation", rotation);
        b.OutputFloat("Inverse Mass", inverseMass);
        return b.Build();
    }

    private static GraphSnapshot CreateAddVelocity()
    {
        var b = new Builder("AddVelocity");
        const string Cap = "A random place in the cone", Frame = "Axes of the cone", Cone = "Direction in the cone", Speed = "With a random speed";
        b.Block(Cap, "How far from the axis, and where around it. Spread evenly over the cone.\n軸からの離れ方と、軸のまわりの位置です。円すいの中に均等に散らばります。");
        b.Block(Frame, "Two directions at right angles to Direction.\nDirection に直角な 2 つの向きです。");
        b.Block(Cone, "So far along the axis and so far to its sides.\n軸の向きと、横の 2 つの向きを足します。");
        b.Block(Speed, "Between Speed Min and Speed Max, added to the Velocity from before.\nSpeed Min から Speed Max の間の速さで、元の Velocity に足します。");
        var velocity = b.InputVec3("Velocity", [0, 0, 0]);
        b.Block(Frame);
        var direction = b.InputVec3("Direction", [0, 1, 0], setting: true);
        b.Block(Cap);
        var angle = b.InputFloat("Cone Angle (deg)", 20d, setting: true);
        b.Block(Speed);
        var speedMin = b.InputFloat("Speed Min", 1d, setting: true);
        var speedMax = b.InputFloat("Speed Max", 2d, setting: true);
        b.Block(Cap);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        b.Block(Frame);
        var axis = b.Unary("NormalizeVector3", direction, "Axis");
        b.Block(Cap);
        // A direction inside the cone: cos(theta) uniform in [cos(angle), 1] gives an even spread over the cap.
        var radians = b.Node("Multiply", "Cone Angle (rad)", ("b", "float", DegreesToRadians));
        b.Connect(angle, radians, "a");
        var cosAngle = b.Unary("Cos", radians, "Cos Angle");
        var u = b.Node("RandomFloat", "Random Cap", ("sampleIndex", "float", 1010d), ("min", "float", 0d), ("max", "float", 1d));
        b.Connect(attrs, u, "seed", "seed");
        var cosTheta = b.Node("Lerp", "Cos Theta", ("a", "float", 1d));
        b.Connect(cosAngle, cosTheta, "b");
        b.Connect(u, cosTheta, "c");
        var sinSquared = b.Node("Subtract", "1 - Cos²", ("a", "float", 1d));
        b.Connect(b.Binary("Multiply", cosTheta, cosTheta, "Cos²"), sinSquared, "b");
        var safeSin = b.Node("Max", "Safe Sin²", ("b", "float", 0d));
        b.Connect(sinSquared, safeSin, "a");
        var sinTheta = b.Unary("Sqrt", safeSin, "Sin Theta");
        var phi = b.Node("RandomFloat", "Random Around", ("sampleIndex", "float", 1011d), ("min", "float", 0d), ("max", "float", Math.PI * 2));
        b.Connect(attrs, phi, "seed", "seed");
        var x = b.Binary("Multiply", sinTheta, b.Unary("Cos", phi, "Cos Phi"), "Across X");
        var z = b.Binary("Multiply", sinTheta, b.Unary("Sin", phi, "Sin Phi"), "Across Z");
        b.Block(Frame);
        // A frame around the axis; the helper is X when the axis is (nearly) Y.
        var axisLanes = b.Unary("BreakVector3", axis, "Axis Lanes");
        var axisY = b.Node("Abs", "|Axis Y|");
        b.Connect(axisLanes, axisY, "a", "y");
        var nearY = b.Node("Step", "Axis Near Y", ("b", "float", .999));
        b.Connect(axisY, nearY, "a");
        var helper = b.Node("LerpVector3", "Helper", ("a", "vector3", new double[] { 0, 1, 0 }), ("b", "vector3", new double[] { 1, 0, 0 }));
        b.Connect(nearY, helper, "c");
        var side = b.Unary("NormalizeVector3", b.Binary("CrossVector3", helper, axis, "Helper × Axis"), "Side");
        var other = b.Binary("CrossVector3", axis, side, "Other Side");
        b.Block(Cone);
        var along = Scale3(b, axis, cosTheta, "Along Axis");
        var acrossX = Scale3(b, side, x, "Across Side");
        var acrossZ = Scale3(b, other, z, "Across Other");
        var unit = b.Binary("AddVector3", b.Binary("AddVector3", along, acrossX, "Along + Side"), acrossZ, "Cone Direction");
        b.Block(Speed);
        var speed = RandomBetween(b, attrs, "Random Speed", 1012, speedMin, speedMax);
        var added = Scale3(b, unit, speed, "Cone Velocity");
        b.OutputVec3("Velocity", b.Binary("AddVector3", velocity, added, "Velocity + Cone"));
        return b.Build();
    }

    private static GraphSnapshot CreateAddVelocityFromPoint()
    {
        var b = new Builder("AddVelocityFromPoint");
        var position = b.InputVec3("Position", [0, 0, 0]);
        var velocity = b.InputVec3("Velocity", [0, 0, 0]);
        var point = b.InputVec3("Point", [0, 0, 0], setting: true);
        var speedMin = b.InputFloat("Speed Min", 1d, setting: true);
        var speedMax = b.InputFloat("Speed Max", 2d, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        var outward = b.Unary("NormalizeVector3", b.Binary("SubtractVector3", position, point, "Position - Point"), "Outward");
        var speed = RandomBetween(b, attrs, "Random Speed", 1020, speedMin, speedMax);
        b.OutputVec3("Velocity", b.Binary("AddVector3", velocity, Scale3(b, outward, speed, "Outward Velocity"), "Velocity + Outward"));
        return b.Build();
    }

    private static GraphSnapshot CreateSizeOverLife()
    {
        var b = new Builder("SizeOverLife");
        var size = b.InputVec2("Size", [.2, .2], setting: true);
        var sizeRandom = b.InputFloat("Size Random", 0d, setting: true);
        var start = b.InputFloat("Start Scale", 1d, setting: true);
        var end = b.InputFloat("End Scale", 1d, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Attributes");
        var age = NormalizedAge(b, attrs);
        var (low, high) = Spread(b, sizeRandom, "Size Variation");
        var variation = RandomBetween(b, attrs, "Random Size Scale", SizeVariationSampleIndex, low, high);
        var lerp = b.Node("Lerp", "Start → End");
        b.Connect(start, lerp, "a");
        b.Connect(end, lerp, "b");
        b.Connect(age, lerp, "c");
        var curve = b.ExposedCurve(SizeCurveItemId, "Scale Curve", "Multiplies the size over normalized age (0 = birth, 1 = death).", (0, 1), (1, 1));
        b.Connect(age, curve, "time");
        var scale = b.Binary("Multiply", b.Binary("Multiply", lerp, curve, "Lerp × Curve"), variation, "Size Scale");
        b.OutputVec2("Size", Scale2(b, size, scale, "Size over Life"));
        return b.Build();
    }

    private static GraphSnapshot CreateColorOverLife()
    {
        var b = new Builder("ColorOverLife");
        const string Age = "How old the particle is", Colour = "Colour from start to end", Fade = "Fade in, fade out";
        b.Block(Age, "Age divided by Life: 0 at birth, 1 at death.\n年齢 ÷ 寿命。生まれたとき 0、消えるとき 1 です。");
        b.Block(Colour, "From Start Color over the Color Keys to End Color with the age.\n年齢に合わせて Start Color から Color Keys を通って End Color へ変わります。");
        var start = b.InputColor("Start Color", [1, 1, 1, 1], setting: true);
        var end = b.InputColor("End Color", [1, 1, 1, 1], setting: true);
        b.Block(Fade, "A part of the life for each; 0 turns it off. The Alpha Curve multiplies the result.\n寿命に対する割合です。0 なら使いません。結果に Alpha Curve を掛けます。");
        var fadeIn = b.InputFloat("Fade In", 0d, setting: true);
        var fadeOut = b.InputFloat("Fade Out", 0d, setting: true);
        b.Block(Age);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Attributes");
        var age = NormalizedAge(b, attrs);
        b.Block(Colour);
        var ramp = b.Node("ColorRamp", "Start → End");
        b.Connect(start, ramp, "start");
        b.Connect(end, ramp, "end");
        b.Connect(age, ramp, "position");
        b.Exposed(ColorKeysItemId, ramp, "keys", "Color Keys", "The colors between Start Color and End Color, with their places from 0 (birth) to 1 (death).");
        b.Exposed(ColorBetweenItemId, ramp, "between", "Between Keys", "How the color changes between two keys: evenly (Linear), slowly near each key (Smooth), or not until the next key (Step).");
        var colour = b.Unary("ColorToVector4", ramp, "RGBA");
        b.Block(Fade);
        var curve = b.ExposedCurve(ColorAlphaCurveItemId, "Alpha Curve", "Multiplies the alpha over normalized age (0 = birth, 1 = death).", (0, 1), (1, 1));
        b.Connect(age, curve, "time");
        var alpha = b.Binary("Multiply", Envelope(b, age, fadeIn, fadeOut), curve, "Alpha Factor");
        b.Block("Colour with its alpha", "Only the alpha is multiplied; red, green and blue stay.\nアルファだけに掛けます。赤、緑、青はそのままです。");
        b.OutputColor("Color", WithAlpha(b, colour, alpha, true));
        return b.Build();
    }

    private static GraphSnapshot CreateAlphaOverLife()
    {
        var b = new Builder("AlphaOverLife");
        var color = b.InputColor("Color", [1, 1, 1, 1]);
        var opacity = b.InputFloat("Opacity", 1d, setting: true);
        var fadeIn = b.InputFloat("Fade In", 0d, setting: true);
        var fadeOut = b.InputFloat("Fade Out", 1d, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Attributes");
        var age = NormalizedAge(b, attrs);
        var curve = b.ExposedCurve(AlphaCurveItemId, "Alpha Curve", "Multiplies the alpha over normalized age (0 = birth, 1 = death).", (0, 1), (1, 1));
        b.Connect(age, curve, "time");
        var alpha = b.Binary("Multiply", b.Binary("Multiply", Envelope(b, age, fadeIn, fadeOut), curve, "Envelope × Curve"), opacity, "Alpha");
        b.OutputColor("Color", WithAlpha(b, b.Unary("ColorToVector4", color, "RGBA"), alpha, false));
        return b.Build();
    }

    // RGB of rgba with A = rgba.a × factor (multiply) or A = factor (replace).
    private static Guid WithAlpha(Builder b, Guid rgba, Guid factor, bool multiply)
    {
        var lanes = b.Unary("BreakVector4", rgba, "Lanes");
        var compose = b.Node("ComposeVector4", "With Alpha");
        b.Connect(lanes, compose, "r", "x");
        b.Connect(lanes, compose, "g", "y");
        b.Connect(lanes, compose, "b", "z");
        if (multiply)
        {
            var alpha = b.Node("Multiply", "A × Factor");
            b.Connect(lanes, alpha, "a", "w");
            b.Connect(factor, alpha, "b");
            b.Connect(alpha, compose, "a");
        }
        else b.Connect(factor, compose, "a");
        return b.Unary("Vector4ToColor", compose, "Particle Color");
    }

    private static GraphSnapshot CreateVelocityOverLife()
    {
        var b = new Builder("VelocityOverLife");
        var position = b.InputVec3("Position", [0, 0, 0]);
        var start = b.InputVec3("Start Velocity", [0, 0, 0], setting: true);
        var end = b.InputVec3("End Velocity", [0, 0, 0], setting: true);
        var delta = b.InputFloat("Delta", 0d);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Attributes");
        var age = NormalizedAge(b, attrs);
        var extra = b.Node("LerpVector3", "Start → End");
        b.Connect(start, extra, "a");
        b.Connect(end, extra, "b");
        b.Connect(age, extra, "c");
        b.OutputVec3("Position", b.Binary("AddVector3", position, Scale3(b, extra, delta, "Extra Step"), "Position + Extra"));
        return b.Build();
    }

    private static GraphSnapshot CreateRotationOverLife()
    {
        var b = new Builder("RotationOverLife");
        var start = b.InputFloat("Start (deg)", 0d, setting: true);
        var end = b.InputFloat("End (deg)", 360d, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Attributes");
        var age = NormalizedAge(b, attrs);
        var lerp = b.Node("Lerp", "Start → End");
        b.Connect(start, lerp, "a");
        b.Connect(end, lerp, "b");
        b.Connect(age, lerp, "c");
        var radians = b.Node("Multiply", "Rotation (rad)", ("b", "float", DegreesToRadians));
        b.Connect(lerp, radians, "a");
        b.OutputFloat("Rotation", radians);
        return b.Build();
    }

    private static GraphSnapshot CreateRotationRate()
    {
        var b = new Builder("RotationRate");
        var rotation = b.InputFloat("Rotation", 0d);
        var rate = b.InputFloat("Rate (deg/s)", 90d, setting: true);
        var random = b.InputFloat("Rate Random (deg/s)", 0d, setting: true);
        var delta = b.InputFloat("Delta", 0d);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Seed");
        var negative = b.Node("Multiply", "-Random", ("b", "float", -1d));
        b.Connect(random, negative, "a");
        var offset = RandomBetween(b, attrs, "Random Rate", 1030, negative, random);
        var perSecond = b.Node("Multiply", "Rate (rad/s)", ("b", "float", DegreesToRadians));
        b.Connect(b.Binary("Add", rate, offset, "Rate + Random"), perSecond, "a");
        var step = b.Binary("Multiply", perSecond, delta, "Rate × Delta");
        b.OutputFloat("Rotation", b.Binary("Add", rotation, step, "Rotation + Step"));
        return b.Build();
    }

    private static GraphSnapshot CreateSizeBySpeed()
    {
        var b = new Builder("SizeBySpeed");
        var velocity = b.InputVec3("Velocity", [0, 0, 0]);
        var size = b.InputVec2("Size", [.2, .2], setting: true);
        var speedMin = b.InputFloat("Speed Min", 0d, setting: true);
        var speedMax = b.InputFloat("Speed Max", 5d, setting: true);
        var scaleMin = b.InputFloat("Scale at Min", 1d, setting: true);
        var scaleMax = b.InputFloat("Scale at Max", 2d, setting: true);
        var ratio = SpeedRatio(b, velocity, speedMin, speedMax);
        var scale = b.Node("Lerp", "Speed Scale");
        b.Connect(scaleMin, scale, "a");
        b.Connect(scaleMax, scale, "b");
        b.Connect(ratio, scale, "c");
        b.OutputVec2("Size", Scale2(b, size, scale, "Size by Speed"));
        return b.Build();
    }

    private static GraphSnapshot CreateColorBySpeed()
    {
        var b = new Builder("ColorBySpeed");
        var velocity = b.InputVec3("Velocity", [0, 0, 0]);
        var slow = b.InputColor("Slow Color", [1, 1, 1, 1], setting: true);
        var fast = b.InputColor("Fast Color", [1, .4, .1, 1], setting: true);
        var speedMin = b.InputFloat("Speed Min", 0d, setting: true);
        var speedMax = b.InputFloat("Speed Max", 5d, setting: true);
        var ratio = SpeedRatio(b, velocity, speedMin, speedMax);
        var colour = b.Node("LerpVector4", "Slow → Fast");
        b.Connect(b.Unary("ColorToVector4", slow, "Slow RGBA"), colour, "a");
        b.Connect(b.Unary("ColorToVector4", fast, "Fast RGBA"), colour, "b");
        b.Connect(ratio, colour, "c");
        b.OutputColor("Color", b.Unary("Vector4ToColor", colour, "Color by Speed"));
        return b.Build();
    }

    private static GraphSnapshot CreateLimitVelocity()
    {
        var b = new Builder("LimitVelocity");
        var velocity = b.InputVec3("Velocity", [0, 0, 0]);
        var maxSpeed = b.InputFloat("Max Speed", 5d, setting: true);
        var dampen = b.InputFloat("Dampen", 1d, setting: true);
        var speed = b.Node("Max", "Safe Speed", ("b", "float", 1e-6));
        b.Connect(b.Unary("LengthVector3", velocity, "Speed"), speed, "a");
        var limit = b.Node("Min", "Limit Factor", ("b", "float", 1d));
        b.Connect(b.Binary("Divide", maxSpeed, speed, "Max / Speed"), limit, "a");
        var factor = b.Node("Lerp", "Dampened Factor", ("a", "float", 1d));
        b.Connect(limit, factor, "b");
        b.Connect(b.Unary("Saturate", dampen, "Dampen 0-1"), factor, "c");
        b.OutputVec3("Velocity", Scale3(b, velocity, factor, "Limited Velocity"));
        return b.Build();
    }

    private static GraphSnapshot CreateInheritVelocity()
    {
        var b = new Builder("InheritVelocity");
        var velocity = b.InputVec3("Velocity", [0, 0, 0]);
        var amount = b.InputFloat("Amount", 1d, setting: true);
        var emitter = b.Node("CpuParticleEmitterInput", "Emitter Input");
        var axes = b.Node("MatrixAxes", "Emitter Axes");
        b.Connect(emitter, axes, "matrix", "matrix");
        var moved = b.Node("TransformPoint", "Moved by Delta Matrix");
        b.Connect(emitter, moved, "matrix", "deltaMatrix");
        b.Connect(axes, moved, "point", "translation");
        var step = b.Node("SubtractVector3", "Emitter Step");
        b.Connect(moved, step, "a", "value");
        b.Connect(axes, step, "b", "translation");
        var delta = b.Node("Max", "Safe Delta", ("b", "float", 1e-4));
        b.Connect(b.Node("DeltaTime", "Delta Time"), delta, "a");
        var inverse = b.Node("Divide", "1 / Delta", ("a", "float", 1d));
        b.Connect(delta, inverse, "b");
        var emitterVelocity = Scale3(b, step, inverse, "Emitter Velocity");
        b.OutputVec3("Velocity", b.Binary("AddVector3", velocity, Scale3(b, emitterVelocity, amount, "Inherited"), "Velocity + Inherited"));
        return b.Build();
    }

    private static GraphSnapshot CreateSpawnPerUnitDistance()
    {
        var b = new Builder("SpawnPerUnitDistance");
        var perMetre = b.InputFloat("Per Metre", 10d, setting: true);
        var maxRate = b.InputFloat("Max Rate", 1000d, setting: true);
        var context = b.Node("EmitterContext", "Emitter Context");
        var current = b.Node("MatrixAxes", "Current Axes");
        b.Connect(context, current, "matrix", "matrix");
        var previous = b.Node("MatrixAxes", "Previous Axes");
        b.Connect(context, previous, "matrix", "previousMatrix");
        var moved = b.Node("SubtractVector3", "Moved");
        b.Connect(current, moved, "a", "translation");
        b.Connect(previous, moved, "b", "translation");
        var distance = b.Unary("LengthVector3", moved, "Distance");
        var safeDelta = b.Node("Max", "Safe Delta", ("b", "float", 1e-6));
        b.Connect(context, safeDelta, "a", "deltaTime");
        var speed = b.Binary("Divide", distance, safeDelta, "Emitter Speed");
        var rate = b.Node("Min", "Capped Rate");
        b.Connect(b.Binary("Multiply", speed, perMetre, "Speed × Per Metre"), rate, "a");
        b.Connect(maxRate, rate, "b");
        var emitterRate = b.Node("EmitterRate", "Distance Rate");
        b.Connect(rate, emitterRate, "rate");
        b.OutputFloat("Emitted Total", emitterRate);
        return b.Build();
    }

    private static GraphSnapshot CreatePointAttractionForce()
    {
        var b = new Builder("PointAttractionForce");
        var position = b.InputVec3("Position", [0, 0, 0]);
        var velocity = b.InputVec3("Velocity", [0, 0, 0]);
        var point = b.InputVec3("Point", [0, 0, 0], setting: true);
        var strength = b.InputFloat("Strength", 5d, setting: true);
        var radius = b.InputFloat("Radius", 0d, setting: true);
        var delta = b.InputFloat("Delta", 0d);
        var toPoint = b.Binary("SubtractVector3", point, position, "Point - Position");
        var direction = b.Unary("NormalizeVector3", toPoint, "Toward Point");
        var distance = b.Unary("LengthVector3", toPoint, "Distance");
        var safeRadius = b.Node("Max", "Safe Radius", ("b", "float", 1e-6));
        b.Connect(radius, safeRadius, "a");
        var inside = b.Node("Subtract", "1 - Distance / Radius", ("a", "float", 1d));
        b.Connect(b.Binary("Divide", distance, safeRadius, "Distance / Radius"), inside, "b");
        var falloff = b.Node("Lerp", "Falloff", ("a", "float", 1d));
        b.Connect(b.Unary("Saturate", inside, "Falloff Ramp"), falloff, "b");
        b.Connect(Enabled(b, radius, "Radius On"), falloff, "c");
        var amount = b.Binary("Multiply", b.Binary("Multiply", strength, falloff, "Strength × Falloff"), delta, "Amount");
        b.OutputVec3("Velocity", b.Binary("AddVector3", velocity, Scale3(b, direction, amount, "Attraction"), "Velocity + Attraction"));
        return b.Build();
    }

    // Life becomes 0 (the particle is removed) when Inside differs from Invert.
    private static void KillOutput(Builder b, Guid life, Guid inside, Guid invert)
    {
        var kill = b.Unary("Abs", b.Binary("Subtract", inside, invert, "Inside - Invert"), "Kill");
        var newLife = b.Node("Lerp", "Life or 0", ("b", "float", 0d));
        b.Connect(life, newLife, "a");
        b.Connect(kill, newLife, "c");
        b.OutputFloat("Life", newLife);
    }

    private static GraphSnapshot CreateKillInSphere()
    {
        var b = new Builder("KillInSphere");
        var position = b.InputVec3("Position", [0, 0, 0]);
        var life = b.InputFloat("Life", 1d);
        var center = b.InputVec3("Center", [0, 0, 0], setting: true);
        var radius = b.InputFloat("Radius", 1d, setting: true);
        var invert = b.InputFloat("Invert", 0d, setting: true);
        var distance = b.Unary("LengthVector3", b.Binary("SubtractVector3", position, center, "Position - Center"), "Distance");
        var inside = b.Binary("Step", radius, distance, "Inside");
        KillOutput(b, life, inside, invert);
        return b.Build();
    }

    private static GraphSnapshot CreateKillInBox()
    {
        var b = new Builder("KillInBox");
        var position = b.InputVec3("Position", [0, 0, 0]);
        var life = b.InputFloat("Life", 1d);
        var center = b.InputVec3("Center", [0, 0, 0], setting: true);
        var extent = b.InputVec3("Half Size", [.5, .5, .5], setting: true);
        var invert = b.InputFloat("Invert", 0d, setting: true);
        var local = b.Unary("AbsVector3", b.Binary("SubtractVector3", position, center, "Position - Center"), "|Local|");
        var localLanes = b.Unary("BreakVector3", local, "Local Lanes");
        var extentLanes = b.Unary("BreakVector3", extent, "Half Size Lanes");
        Guid Axis(string lane)
        {
            var step = b.Node("Step", "Inside " + lane.ToUpperInvariant());
            b.Connect(extentLanes, step, "a", lane);
            b.Connect(localLanes, step, "b", lane);
            return step;
        }
        var inside = b.Binary("Multiply", b.Binary("Multiply", Axis("x"), Axis("y"), "Inside XY"), Axis("z"), "Inside");
        KillOutput(b, life, inside, invert);
        return b.Build();
    }

    // #399 (docs/design/fluid-spray.md): a drop ends when it is back in the water. Density is what a World Field reads of the Fluid 3D
    // at the drop: for water, how much of the cell is water. A drop starts on the surface, so its first moments do not count.
    private static GraphSnapshot CreateEndInWater()
    {
        var b = new Builder("EndInWater");
        var density = b.InputFloat("Density", 0d);
        var life = b.InputFloat("Life", 1d);
        var level = b.InputFloat("Water From", .5, setting: true);
        var after = b.InputFloat("Not Before", .05, setting: true);
        var attrs = b.Node("CpuParticleAttributesInput", "Particle Attributes");
        var old = b.Node("Step", "Old enough");
        b.Connect(attrs, old, "a", "age");
        b.Connect(after, old, "b");
        var ended = b.Binary("Multiply", b.Binary("Step", density, level, "In the water"), old, "Ends");
        var newLife = b.Node("Lerp", "Life or 0", ("b", "float", 0d));
        b.Connect(life, newLife, "a");
        b.Connect(ended, newLife, "c");
        b.OutputFloat("Life", newLife);
        return b.Build();
    }

    // #346, #347: orientations of a Render Graph. A pin without a wire has the particle's own value, so a placed card needs only its output wires.
    private static Guid FromParticle(Builder b, Guid particle, Guid input, string attribute)
    {
        b.Connect(particle, input, "value", attribute);
        return input;
    }

    // Two fixed directions along the ground: from above the picture is the right way round, and Rotation turns it there.
    private static GraphSnapshot CreateFlatOnGround()
    {
        var b = new Builder("FlatOnGround");
        var rotation = FromParticle(b, b.Node("RenderParticle", "Render Particle"), b.InputFloat("Rotation", 0d), "rotation");
        var roll = b.Node("RenderRollAxes", "Roll Axes", ("right", "vector3", new double[] { 1, 0, 0 }), ("up", "vector3", new double[] { 0, 0, 1 }));
        b.Connect(rotation, roll, "angle");
        foreach (var (name, port) in new[] { ("Right", "right"), ("Up", "up") }) b.OutputVec3(name, roll, port);
        return b.Build();
    }

    // Up along the velocity, and Size × (1, 1 + Speed × Length per m/s). Front End 1 draws it half its length back, so that its end is at the particle.
    private static GraphSnapshot CreateStretchBySpeed()
    {
        var b = new Builder("StretchBySpeed");
        var particle = b.Node("RenderParticle", "Render Particle");
        var size = FromParticle(b, particle, b.InputVec2("Size", [1, 1]), "size");
        var position = FromParticle(b, particle, b.InputVec3("Position", [0, 0, 0]), "position");
        var rotation = FromParticle(b, particle, b.InputFloat("Rotation", 0d), "rotation");
        var perSpeed = b.InputFloat("Length per m/s", .05, setting: true);
        var front = b.InputFloat("Front End", 0d, setting: true);
        var facing = b.Node("RenderFacing", "Along the velocity", ("mode", "enum:4e7d6a10-5c1f-4b7e-9a10-000000000e01", 1));
        b.Connect(position, facing, "position");
        b.Connect(particle, facing, "velocity", "velocity");
        var roll = b.Node("RenderRollAxes", "Roll Axes");
        b.Connect(facing, roll, "right", "right");
        b.Connect(facing, roll, "up", "up");
        b.Connect(rotation, roll, "angle");
        var speed = b.Node("LengthVector3", "Speed");
        b.Connect(particle, speed, "a", "velocity");
        var factor = b.Node("Add", "1 + Speed × Length", ("b", "float", 1d));
        b.Connect(b.Binary("Multiply", speed, perSpeed, "Speed × Length"), factor, "a");
        var lanes = b.Unary("BreakVector2", size, "Width and Height");
        var length = b.Node("Multiply", "Length");
        b.Connect(lanes, length, "a", "y");
        b.Connect(factor, length, "b");
        var longer = b.Node("ComposeVector2", "Width and Length");
        b.Connect(lanes, longer, "x", "x");
        b.Connect(length, longer, "y");
        var half = b.Node("Multiply", "Half of it", ("b", "float", .5));
        b.Connect(length, half, "a");
        var back = b.Node("MultiplyVector3", "Back along Up");
        b.Connect(roll, back, "a", "up");
        b.Connect(b.Unary("ScalarToVector3", b.Binary("Multiply", half, front, "× Front End"), "×3"), back, "b");
        b.OutputVec3("Right", roll, "right");
        b.OutputVec3("Up", roll, "up");
        b.OutputVec2("Size", longer);
        b.OutputVec3("Position", b.Binary("SubtractVector3", position, back, "Position - back"));
        return b.Build();
    }

    // Facing gives the axes of a view from the target, so X = -Right, Y = Up, Z = X × Y: Z points at the target and Y stays up.
    private static GraphSnapshot CreateModelLookAt()
    {
        var b = new Builder("ModelLookAt");
        var position = FromParticle(b, b.Node("RenderParticle", "Render Particle"), b.InputVec3("Position", [0, 0, 0]), "position");
        var target = b.InputVec3("Target", [0, 1, 0], setting: true);
        var facing = b.Node("RenderFacing", "From the target", ("mode", "enum:4e7d6a10-5c1f-4b7e-9a10-000000000e01", 3));
        b.Connect(position, facing, "position");
        b.Connect(target, facing, "target");
        var x = b.Node("MultiplyVector3", "-Right", ("b", "vector3", new double[] { -1, -1, -1 }));
        b.Connect(facing, x, "a", "right");
        var z = b.Node("CrossVector3", "X × Y");
        b.Connect(x, z, "a");
        b.Connect(facing, z, "b", "up");
        b.OutputVec3("X Axis", x);
        b.OutputVec3("Y Axis", facing, "up");
        b.OutputVec3("Z Axis", z);
        return b.Build();
    }

    // The particle stays at its height: less of the vertical speed, none of it at Strength 1.
    private static GraphSnapshot CreateKeepHeight()
    {
        var b = new Builder("KeepHeight");
        var velocity = b.InputVec3("Velocity", [0, 0, 0]);
        var strength = b.Unary("Saturate", b.InputFloat("Strength", 1d, setting: true), "Strength 0 to 1");
        var rest = b.Node("Subtract", "1 - Strength", ("a", "float", 1d));
        b.Connect(strength, rest, "b");
        var lanes = b.Unary("BreakVector3", velocity, "Lanes");
        var height = b.Node("Multiply", "Vertical speed");
        b.Connect(lanes, height, "a", "y");
        b.Connect(rest, height, "b");
        var result = b.Node("ComposeVector3", "With less height");
        b.Connect(lanes, result, "x", "x");
        b.Connect(height, result, "y");
        b.Connect(lanes, result, "z", "z");
        b.OutputVec3("Velocity", result);
        return b.Build();
    }

    // Full up to one distance from a point and gone at the other, whichever is larger. With the same number for both it does nothing.
    private static GraphSnapshot CreateFadeByDistance()
    {
        var b = new Builder("FadeByDistance");
        var position = b.InputVec3("Position", [0, 0, 0]);
        var color = b.InputColor("Color", [1, 1, 1, 1]);
        var size = b.InputVec2("Size", [1, 1]);
        var point = b.InputVec3("Point", [0, 0, 0], setting: true);
        var full = b.InputFloat("Full At", 1d, setting: true);
        var gone = b.InputFloat("Gone At", 2d, setting: true);
        var distance = b.Unary("LengthVector3", b.Binary("SubtractVector3", position, point, "Position - Point"), "Distance");
        var share = b.Node("Remap", "1 at Full At, 0 at Gone At", ("outLower", "float", 1d), ("outUpper", "float", 0d));
        b.Connect(distance, share, "a");
        b.Connect(full, share, "inLower");
        b.Connect(gone, share, "inUpper");
        var amount = b.Unary("Saturate", share, "Amount 0 to 1");
        b.OutputFloat("Amount", amount);
        b.OutputColor("Color", WithAlpha(b, b.Unary("ColorToVector4", color, "RGBA"), amount, true));
        b.OutputVec2("Size", Scale2(b, size, amount, "Smaller"));
        return b.Build();
    }

    // Render Graph: the alpha goes down and up again, each particle at its own moment and a little faster or slower than the others.
    private static GraphSnapshot CreateTwinkle()
    {
        var b = new Builder("Twinkle");
        var particle = b.Node("RenderParticle", "Render Particle");
        var color = FromParticle(b, particle, b.InputColor("Color", [1, 1, 1, 1]), "color");
        var rate = b.InputFloat("Times per Second", 4d, setting: true);
        var strength = b.Unary("Saturate", b.InputFloat("Strength", .8, setting: true), "Strength 0 to 1");
        var variation = b.Unary("Saturate", b.InputFloat("Variation", 1d, setting: true), "Variation 0 to 1");
        Guid Random(string name, double index, double min, double max)
        {
            var random = b.Node("RandomFloat", name, ("sampleIndex", "float", index), ("min", "float", min), ("max", "float", max));
            b.Connect(particle, random, "seed", "seed");
            return b.Binary("Multiply", random, variation, name + " × Variation");
        }
        var speed = b.Node("Add", "1 or a little else", ("b", "float", 1d));
        b.Connect(Random("Faster or slower", 1040, -.3, .3), speed, "a");
        var turns = b.Node("Multiply", "Turns");
        b.Connect(particle, turns, "a", "age");
        b.Connect(b.Binary("Multiply", rate, speed, "Times per second of this one"), turns, "b");
        var turn = b.Unary("Fraction", b.Binary("Add", turns, Random("Own moment", 1041, 0, 1), "With its own moment"), "Part of a turn");
        var angle = b.Node("Multiply", "Angle", ("b", "float", Math.Tau));
        b.Connect(turn, angle, "a");
        var wave = b.Node("Mad", "0 to 1", ("b", "float", -.5), ("c", "float", .5)); // (1 - Cos) / 2
        b.Connect(b.Unary("Cos", angle, "Cosine"), wave, "a");
        var amount = b.Node("Subtract", "1 - Strength × wave", ("a", "float", 1d));
        b.Connect(b.Binary("Multiply", strength, wave, "Strength × wave"), amount, "b");
        b.OutputFloat("Amount", amount);
        b.OutputColor("Color", WithAlpha(b, b.Unary("ColorToVector4", color, "RGBA"), amount, true));
        return b.Build();
    }

    // Render Graph: moves the drawn position toward the camera (soft sorting against walls, glows in front of a mesh).
    private static GraphSnapshot CreateCameraOffset()
    {
        var b = new Builder("CameraOffset");
        var position = b.InputVec3("Position", [0, 0, 0]);
        var offset = b.InputFloat("Offset", .5, setting: true);
        var view = b.Node("RenderView", "Render View");
        var axes = b.Node("MatrixAxes", "View Axes");
        b.Connect(view, axes, "matrix", "matrix");
        var toCamera = b.Node("SubtractVector3", "Camera - Position");
        b.Connect(axes, toCamera, "a", "translation");
        b.Connect(position, toCamera, "b");
        var direction = b.Unary("NormalizeVector3", toCamera, "Toward Camera");
        b.OutputVec3("Position", b.Binary("AddVector3", position, Scale3(b, direction, offset, "Offset Toward Camera"), "Offset Position"));
        return b.Build();
    }
}

/// <summary>
/// A placed standard module (#170): the group node to add to a stage graph, with its settings as Group instance
/// values, and the pin ids of its inputs and outputs by name.
/// </summary>
public sealed record StandardModuleInstance(GraphNodeSnapshot Node, GroupAsset Asset)
{
    public string In(string name) => GroupBoundarySchema.InputPortId(Node.ChildGraph!.Nodes.Single(node =>
        GroupBoundarySchema.IsInput(node.Kind) && node.Name == name).Id);

    public string Out(string name) => GroupBoundarySchema.OutputPortId(Node.ChildGraph!.Nodes.Single(node =>
        GroupBoundarySchema.IsOutput(node.Kind) && node.Name == name).Id);

    /// <summary>
    /// Places a standard module. Settings name exposed items (a module's setting inputs and curves); a curve takes
    /// (time, value) keys. Inner node ids derive from the instance id, so the same module can be placed many times.
    /// </summary>
    public static StandardModuleInstance Create(Guid moduleId, Guid instanceId, string? name, double x, double y,
        params (string Setting, object Value)[] settings)
    {
        if (!CpuParticleModuleLibrary.TryCreate(moduleId, out var asset))
            throw new ArgumentException($"{moduleId} is not a standard CPU particle module.", nameof(moduleId));
        return Create(asset, instanceId, name, x, y, settings);
    }

    /// <summary>The same for any asset.</summary>
    public static StandardModuleInstance Create(GroupAsset asset, Guid instanceId, string? name, double x, double y, params (string Setting, object Value)[] settings)
    {
        var ids = asset.Graph.Nodes.ToDictionary(node => node.Id, node => new Guid(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes($"{instanceId:N}.{node.Id:N}")).AsSpan(0, 16), true));
        var child = asset.Graph with
        {
            Nodes = asset.Graph.Nodes.Select(node => node with { Id = ids[node.Id] }).ToArray(),
            Connections = asset.Graph.Connections.Select(edge => edge with
            {
                SourceNodeId = ids[edge.SourceNodeId], TargetNodeId = ids[edge.TargetNodeId]
            }).ToArray(),
            ExposedItems = GroupExposedItems.Remap(asset.Graph.ExposedItems, ids)
        };
        var values = settings.Select(setting =>
        {
            var item = child.ExposedItems?.SingleOrDefault(candidate => candidate.Name == setting.Setting)
                ?? throw new ArgumentException($"Module '{asset.Name}' has no setting '{setting.Setting}'.", nameof(settings));
            var component = setting.Value is (double Time, double Value)[] keys
                ? new GroupInstanceComponent(Curve: new FCurveSnapshot(keys.Select((key, index) => new FCurveKey(
                    new Guid(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(
                        $"{instanceId:N}.{item.Id:N}.{index}")).AsSpan(0, 16), true),
                    key.Time, key.Value, 0, 0, CurveInterpolation.Linear)).ToArray()))
                : new GroupInstanceComponent(System.Text.Json.JsonSerializer.SerializeToElement(setting.Value));
            return new GroupInstanceValue(item.Id, [component]);
        }).ToArray();
        var definition = GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!;
        var node = new GraphNodeSnapshot(instanceId, definition.Kind, name ?? asset.Name, x, y, definition.PortType, definition.PortCategory,
            ChildGraph: child, GroupAsset: new GroupAssetReference(asset.Id, asset.Revision, asset.Locked),
            GroupOverrides: values.Length == 0 ? null : values);
        return new(node, asset);
    }
}
