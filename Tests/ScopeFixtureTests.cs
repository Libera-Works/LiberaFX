using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

/// <summary>#369: the packages scope-draws.lfxp and scope-life.lfxp (--effect-node-fixtures) on the converter's and the preview's
/// side. The native tests liberafx_scope_draws_tests and liberafx_scope_life_tests and the Effect node test of each engine play
/// the same files.</summary>
internal static class ScopeFixtureTests
{
    public static void Run(string library)
    {
        Draws();
        // As Core's test plays it, and with the delta of an engine that keeps it as a float: no length may fall on a step.
        Life(library, 1 / 60.0);
        Life(library, 1 / 60f);
        Console.WriteLine("Scope fixtures passed: every renderer in a group, and how groups begin and end.");
    }

    private static void Draws()
    {
        var package = SpawnableGroupPackage.Compile(ScopeDrawsFixture.Graph());
        Require(package.Templates.Count == 4, "Cells, GPU cells, the Effect node and its group are four templates.");
        Require(SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package)).Templates.Count == 4, "They survive the package.");
    }

    private static void Life(string library, double delta)
    {
        var graph = ScopeLifeFixture.Graph();
        var package = SpawnableGroupPackage.Compile(graph);
        var script = ScopeLifeFixture.Text.ReplaceLineEndings("\n").Split('\n').Select(line => line.Split(' '))
            .Select(words => (Fire: words[0] == "fire", Step: int.Parse(words[1]), Name: words[2])).ToArray();
        Guid Input(string name) => package.GameIoPorts.Single(port => port.Kind == GameIoPortKind.InputSignal && port.Name == name).NodeId;
        using var session = new EditorNativeHostSession(package, library);
        var heard = 0;
        for (var step = 0; step <= 90; step++)
        {
            // A Signal of the game comes before the step that it belongs to.
            foreach (var item in script.Where(item => item.Fire && item.Step == step)) session.SendSignal(Input(item.Name));
            session.Advance(step * delta, step == 0 ? 0 : delta);
            var got = session.GameIoEvents.Skip(heard).Select(item => item.PortName).Order(StringComparer.Ordinal).ToArray();
            heard = session.GameIoEvents.Count;
            var expected = script.Where(item => !item.Fire && item.Step == step).Select(item => item.Name).Order(StringComparer.Ordinal).ToArray();
            Require(got.SequenceEqual(expected), $"Step {step} of {delta:R} s: heard '{string.Join(", ", got)}', expected '{string.Join(", ", expected)}'.");
            Require(session.RootVisible, "With End automatically when idle off the effect waits.");
        }
        Require(session.ActiveCount == 0, "Every group is over.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
