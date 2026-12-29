using LiberaFx.Converter.Gpu;

/// <summary>#290: the longest lifetime the converter gives Finish (docs/design/game-api.md §6).</summary>
internal static partial class Program
{
    private static void VerifyLifetimeBounds()
    {
        const string Move = "@Position += @Velocity * dt;";
        List<AttributeDeclaration> attributes = [.. ParticleAbi.Attributes, new("Power", GpuType.Float)];
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        double Bound(string spawn, string update = Move) => GpuLifetimeBound.Of(GpuSamples.CreateEmitter() with
        {
            Attributes = attributes,
            Kernels = [GpuDsl.Compile(spawn, "spawn", KernelStage.Spawn, options: options), GpuDsl.Compile(update, "update", KernelStage.Update, options: options)]
        });
        void Seconds(double expected, double actual, string what) =>
            Check(actual >= expected && actual <= expected + Math.Max(expected, 1) * 1e-3, $"{what}: {actual} s, expected {expected} s.");
        void None(double actual, string what) => Check(double.IsPositiveInfinity(actual), $"{what} has no longest lifetime, got {actual} s.");

        Seconds(2.5, Bound("@Lifetime = 2.5;"), "A constant Lifetime");
        Seconds(GpuLifetimeBound.DefaultLifetime, Bound("@Velocity = float3(0, 1, 0);"), "No Lifetime write is the default 2 s");
        var sources = AppContext.BaseDirectory;
        while (sources is not null && !File.Exists(Path.Combine(sources, "Core/Shared/Shaders/GpuParticle/GpuParticle.lsl"))) sources = Path.GetDirectoryName(sources);
        if (sources is not null)
            Check(File.ReadAllText(Path.Combine(sources, "Core/Shared/Shaders/GpuParticle/GpuParticle.lsl")).Contains($"LiberaParticleSetLifetime(p, {GpuLifetimeBound.DefaultLifetime:0.0});") &&
                File.ReadAllText(Path.Combine(sources, "Core/Source/Particles/LbCpuParticlesInternal.h")).Contains($"visit(life, {GpuLifetimeBound.DefaultLifetime:0.0}f);"),
                "The shader and the CPU runtime have the same default Lifetime.");
        Seconds(3, Bound("@Lifetime = 1 + random(@Seed) * 2;"), "A random range");
        Seconds(4, Bound("@Lifetime = lerp(1, 4, random(@Seed));"), "lerp over random");
        Seconds(5, Bound("@Lifetime = clamp(time * 3, 1, 5);"), "clamp bounds a value that has none");
        Seconds(4, Bound("@Lifetime = scalability(0.25, 0.5, 1, 2, 4);"), "The longest tier of Scalability");
        Seconds(6, Bound("@Lifetime = select(greaterthan(random(@Seed), 0.5), 2, 6);"), "Both branches of select");
        Seconds(2, Bound("@Power = random(@Seed) * 2;\n@Lifetime = 2;", "@Lifetime = max(@Power, 0.5);\n" + Move), "Lifetime from a custom attribute");
        None(Bound("@Lifetime = time;"), "Lifetime from the effect time");
        None(Bound("@Lifetime = 1 / random(@Seed);"), "Division by a value that can be near 0");
        // Update changes Lifetime.
        Seconds(3, Bound("@Lifetime = 3;", "@Lifetime = select(greaterthan(@Age, 1), 0, @Lifetime);\n" + Move), "Update shortens Lifetime");
        Seconds(5, Bound("@Lifetime = 3;", "@Lifetime = min(@Lifetime + dt, 5);\n" + Move), "Update lengthens Lifetime to a limit");
        None(Bound("@Lifetime = 3;", "@Lifetime += dt * 0.5;\n" + Move), "Update lengthens Lifetime in every step");
        // Update writes Age.
        Seconds(3, Bound("@Lifetime = 3;", "@Age += dt;\n" + Move), "Age written as the default");
        Seconds(6, Bound("@Lifetime = 3;", "@Age += dt * 0.5;\n" + Move), "Age at half speed");
        Seconds(6, Bound("@Lifetime = 3;", "@Age += dt * (0.5 + random(@Seed));\n" + Move), "Age at a random speed takes the slowest");
        Seconds(3, Bound("@Lifetime = 3;", "@Age = select(lessthan(@Position.y, 0), @Age + dt * 10, @Age + dt);\n" + Move), "Age that can jump ahead");
        None(Bound("@Lifetime = 3;", "@Age = 0;\n" + Move), "Age held at 0");
        None(Bound("@Lifetime = 3;", "@Age = @Age;\n" + Move), "Age that does not move");
        None(Bound("@Lifetime = 3;", "@Age = select(greaterthan(@Position.y, 0), 0, @Age + dt);\n" + Move), "Age that can start over");
        Console.WriteLine("Longest GPU lifetime: constants, ranges, Lifetime and Age in Update passed.");
    }
}
