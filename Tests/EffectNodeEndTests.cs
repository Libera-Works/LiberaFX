using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

using LiberaFx.Tests;

// #369 R4 (docs/design/root-as-spawnable.md §4): an effect played through an Effect node ends in the same step as
// played alone. Every bundled effect, with End automatically when idle on.
internal static class EffectNodeEndTests
{
    private const int Frames = 600;

    // effect-node.md, Limits: the only reasons for which a bundled effect may be refused. Any other one is a fault.
    private static readonly string[] Limits =
    [
        ", whose GPU particles or fluid a Field reads; an Effect node cannot play such an effect yet.",
        "Post Process Screen must be at the top of the Effect Graph, not inside a group, particle system or spawned group."
    ];

    public static void Run(string library)
    {
        var different = new List<string>();
        var faults = new List<string>();
        var (ended, refused) = (0, 0);
        foreach (var path in Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal))
        {
            var effect = EffectNodeAssets.Load(path);
            effect = effect with { Root = effect.Root with { AutoDestroyWhenIdle = true, WarmupTime = 0, FixedSeed = 1 } };
            int? inside;
            try { inside = Inside(effect, library); }
            catch (Exception exception) when (exception is InvalidDataException or KeyNotFoundException)
            {
                refused++;
                if (exception is KeyNotFoundException || !Limits.Any(reason => exception.Message.Contains(reason, StringComparison.Ordinal)))
                    faults.Add($"{Path.GetFileNameWithoutExtension(path)}: {exception.Message}");
                if (Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_REFUSED") is not null) Console.WriteLine($"{Path.GetFileNameWithoutExtension(path)}: {exception.Message}");
                continue;
            }
            var alone = Alone(effect.Root, library);
            if (alone is not null) ended++;
            if (alone != inside) different.Add($"{Path.GetFileNameWithoutExtension(path)}: alone {Step(alone)}, in an Effect node {Step(inside)}");
        }
        if (different.Count != 0) throw new InvalidOperationException($"Ends differ ({ended} end, {refused} cannot be placed):\n" + string.Join("\n", different));
        if (faults.Count != 0) throw new InvalidOperationException("Refused for a reason that is no documented limit of an Effect node:\n" + string.Join("\n", faults));
        if (ended < 10) throw new InvalidOperationException($"Only {ended} effects ended: this checks nothing.");
        Console.WriteLine($"Effect node ends passed ({ended} effects end within {Frames} steps, {refused} cannot be placed).");
        static string Step(int? step) => step?.ToString() ?? "never";
    }

    /// <summary>The step in which the effect is over, null when it still plays.</summary>
    internal static int? Alone(GraphSnapshot graph, string library) =>
        Play("alone", graph, library, session => !session.RootVisible);

    /// <summary>The step of the Effect node's Destroy (natural).</summary>
    internal static int? Inside(EffectNodeAssets.LoadedEffect effect, string library, double after = 0)
    {
        var start = FinishFixtures.Node("OnStart");
        var node = EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
        var delay = FinishFixtures.Node("Delay", FinishFixtures.Parameter("seconds", "float", after));
        var graph = after > 0 ? new GraphSnapshot([start, delay, node], [new(start.Id, delay.Id, "signal", "then"), new(delay.Id, node.Id, "spawn", "then")])
            : new GraphSnapshot([start, node], [new(start.Id, node.Id, "spawn", "then")]);
        return Play(Path.GetFileNameWithoutExtension(effect.FullPath), graph with { AutoDestroyWhenIdle = false, FixedSeed = 1 }, library,
            session => session.Events.Any(item => item.ContainerId == node.Id && item.Kind == 3));
    }

    private static int? Play(string name, GraphSnapshot graph, string library, Func<EditorNativeHostSession, bool> over)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        if (Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_PACKAGES") is { } folder)
            File.WriteAllBytes(Path.Combine(folder, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        if (!SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package)).Templates.Select(item => item.GpuLifetime)
                .SequenceEqual(package.Templates.Select(item => item.GpuLifetime)))
            throw new InvalidOperationException($"{name}: the GPU lifetimes do not survive the package.");
        using var session = new EditorNativeHostSession(package, library);
        for (var step = 0; step <= Frames; step++)
        {
            session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            if (over(session)) return step;
        }
        return null;
    }
}
