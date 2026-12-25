using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #514: a bundled effect plays the same when its Effect node starts it late, six seconds after the effect around it, as when the game
// plays it alone: its CPU particles, and every number of its own graph, so also what drives a Direct Draw, a material or a model.
// Time and Instance Age start with the effect. Effect Age goes on counting from the start of the effect around it.
internal static class EffectNodeLateTests
{
    private const int LateSteps = 360;
    // Not the very first step: it has no length for the effect alone, and the length of a frame inside another effect.
    private static readonly int[] Steps = [1, 6, 20, 45, 90, 150, 240];

    public static void Run(string library, List<string> different)
    {
        var (effects, numbers) = (0, 0);
        foreach (var path in Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal))
        {
            var name = Path.GetFileNameWithoutExtension(path);
            if (Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_ONLY") is { Length: > 0 } only && !name.Contains(only, StringComparison.Ordinal)) continue;
            var effect = EffectNodeAssets.Load(path);
            effect = effect with { Root = EffectNodePlayTests.WithoutChance(effect.Root with { WarmupTime = 0 }).Alike() };
            var late = Delayed(effect, out var node);
            try { SpawnableGroupPackage.Compile(late); }
            catch (InvalidDataException) { continue; } // EffectNodeEndTests knows the reasons
            try
            {
                var own = Play(effect.Root, null, library);
                var inside = Play(late, node, library);
                var alone = EffectNodePlayTests.LateTopology.Contains(name) ? Play(EffectNodePlayTests.Parent(effect), null, library) : own;
                effects++;
                numbers += own.Values[0].Count(value => inside.Values[0].ContainsKey(GroupCompilationResolver.DeriveId(node, value.Key)));
                for (var step = 0; step < Steps.Length; step++)
                {
                    if (!alone.Clouds[step].Is(inside.Clouds[step]))
                    {
                        different.Add($"{name}: {Steps[step]} steps after a late start, alone {alone.Clouds[step]}, in the Effect node {inside.Clouds[step]}");
                        break;
                    }
                    var wrong = own.Values[step].Where(value => inside.Values[step].TryGetValue(GroupCompilationResolver.DeriveId(node, value.Key), out var other) &&
                        value.Value.Zip(other).Any(pair => Math.Abs(pair.First - pair.Second) > 2e-3 + 1e-4 * Math.Abs(pair.First))).Select(value => value.Key).ToHashSet();
                    if (wrong.Count == 0) continue;
                    different.Add($"{name}: {Steps[step]} steps after a late start, other numbers than alone in " +
                        string.Join(", ", effect.Root.Nodes.Where(item => wrong.Contains(item.Id)).Take(4).Select(item => $"'{item.Name}'")));
                    break;
                }
            }
            catch (NativeHostException exception) { different.Add($"{name}, started late: {exception.Message}"); }
        }
        Hints(different);
        Console.WriteLine($"Late Effect nodes: {effects} effects, {numbers} numbers of their graphs.");
    }

    // The Problems list names an Effect node whose effect reads the whole effect's time, unless it starts with the effect.
    private static void Hints(List<string> different)
    {
        EffectNodeAssets.LoadedEffect Reading(string kind, string port)
        {
            var (clock, wave) = (FinishFixtures.Node(kind), FinishFixtures.Node("Sin"));
            return new(Path.GetFullPath(kind + ".lfxproj"), new([clock, wave], [new(clock.Id, wave.Id, "a", port)]), "1", []);
        }
        void Check(string what, GraphSnapshot graph, bool hint, bool root = true)
        {
            var found = EffectAgeHints.Of(graph, root).ToArray();
            if (!found.SequenceEqual(hint ? graph.Nodes.Where(node => node.ChildGraph is not null).Select(node => node.Id) : [])) different.Add($"The Problems list, {what}: {found.Length} hint(s)");
        }
        var whole = Reading("EffectAge", "value");
        Check("Effect Age started late", Delayed(whole, out _), true);
        Check("Effect Age started with the effect", EffectNodePlayTests.Parent(whole), false);
        Check("Effect Age started with a Spawnable Group", EffectNodePlayTests.Parent(whole), true, root: false);
        Check("Effect Age in a placed effect", Delayed(new(Path.GetFullPath("nested.lfxproj"), EffectNodePlayTests.Parent(whole), "1", []), out _), true);
        Check("Instance Age started late", Delayed(Reading("InstanceAge", "value"), out _), false);
    }

    /// <summary>An effect that plays <paramref name="effect"/> after six seconds.</summary>
    private static GraphSnapshot Delayed(EffectNodeAssets.LoadedEffect effect, out Guid played)
    {
        var start = FinishFixtures.Node("OnStart");
        var delay = FinishFixtures.Node("Delay", FinishFixtures.Parameter("seconds", "float", LateSteps / 60d));
        var node = EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
        played = node.Id;
        return new GraphSnapshot([start, delay, node], [new(start.Id, delay.Id, "signal", "then"), new(delay.Id, node.Id, "spawn", "then")])
            { AutoDestroyWhenIdle = false }.Alike();
    }

    /// <summary>The particles, and what the nodes of the effect's own graph give, at each of <see cref="Steps"/>.</summary>
    /// <param name="node">The Effect node that starts late; null for an effect that plays from the first step.</param>
    private static (EffectNodePlayTests.Cloud[] Clouds, Dictionary<Guid, double[]>[] Values) Play(GraphSnapshot graph, Guid? node, string library)
    {
        var values = Steps.Select(_ => new Dictionary<Guid, double[]>()).ToArray();
        var read = (node is { } id ? graph.Nodes.Single(item => item.Id == id).ChildGraph! : graph).Nodes.Select(item => item.Id).ToList();
        var points = EffectNodePlayTests.Points(graph, EffectNodePlayTests.Translation([0, 0, 0]), library, steps: Steps, from: node is null ? 0 : LateSteps, seen: (session, step) =>
        {
            if (!session.RootVisible) return;
            var instance = 0ul;
            if (node is { } container)
            {
                if (session.ActiveInstances.FirstOrDefault(item => item.Container == container) is not { Instance: not 0 } active) return;
                instance = active.Instance;
            }
            // Only some nodes keep a number of their own.
            read.RemoveAll(item =>
            {
                try { values[step][item] = (node is { } at ? session.Read(at, instance, item) : session.ReadRoot(item)).Lanes; return false; }
                catch (NativeHostException) { return true; }
            });
        });
        return ([.. points.Select(EffectNodePlayTests.Cloud.Of)], values);
    }
}
