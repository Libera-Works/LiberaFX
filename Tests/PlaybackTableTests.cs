using System.Text.RegularExpressions;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

// #574 (docs/design/shared-plugin-code.md §2.4): one table of calls and what an effect does then, played by every engine (Unreal
// Libera.Runtime.PlaybackTable, Unity LiberaPlaybackTableVerification, Godot playback_table_smoke). --fixed-step-fixtures writes it with
// its packages. Here Core plays it through the C interface of liberafx/Player.h (PlaybackStage.cs), as a small engine would.
internal static class PlaybackTableTests
{
    private const string Table = "playback-table.txt";
    internal const double Frame = 1 / 60.0;
    private const double Short = 5.5 / 60; // the particles of "short" are dead in frame 6
    private static readonly string[] Engines = ["core", "unreal", "unity", "godot"];
    private static readonly string[] Packages = ["loop", "short", "brief", "pair", "forced", "none"];
    private static readonly string[] States = ["idle", "loading", "playing", "ending", "finished", "failed", "deleted"];
    private static readonly string[] Fields = ["state", "time", "cpu", "call", "events"];

    // <event>#<play>@<frame>(<state>): the play, the frame of the case and the state of the effect when the event comes.
    private static readonly Regex Event = new(@"^(b\.)?(error|paused|resumed|hidden|shown|signal:(born|heard)|gone:(ended|stopped|owner|failed)|finished:(ended|stopped|failed))" +
        @"#[1-9]\d*@\d+\((idle|loading|playing|ending|finished|failed|deleted)(\+paused)?\)$");

    internal sealed record Step(int Line, string Call, string State, bool Paused, int Time, int Cpu, bool Refused, string Events);
    internal sealed class Case
    {
        public string Name = "", Package = "", Handler = "", Absent = "";
        public readonly List<Step> Steps = [];
        public readonly Dictionary<(string Engine, int Step, string Field), string> Differs = [];
    }

    internal static void Write(string directory)
    {
        foreach (var (name, graph) in new[] { ("loop", Loop()), ("short", Lives()), ("brief", Brief()), ("pair", Pair()), ("forced", Forced()) })
        {
            GraphValidator.ValidateDocument(graph);
            File.WriteAllBytes(Path.Combine(directory, $"playback-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        }
        var text = File.ReadAllText(Source());
        Read(text);
        File.WriteAllText(Path.Combine(directory, Table), text.Replace("\r\n", "\n"));
    }

    internal static void Run(string library)
    {
        RefusesTypingErrors();
        var wrong = new List<string>();
        var cases = Read(File.ReadAllText(Source()));
        foreach (var item in cases) PlaybackStage.Play(item, wrong);
        PlaybackStage.Interface();
        Console.WriteLine($"Playback table: Core played {cases.Count} cases through its C interface.");
        if (wrong.Count != 0) throw new InvalidOperationException(string.Join("\n", wrong));
    }

    internal static byte[] Package(string name) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(name switch
    {
        "loop" => Loop(), "short" => Lives(), "pair" => Pair(), "forced" => Forced(), _ => Brief()
    }));

    // The same rules as the readers of the engines: a word that nobody knows is an error with its line.
    private static List<Case> Read(string text)
    {
        var cases = new List<Case>();
        var number = 0;
        foreach (var raw in text.Split('\n'))
        {
            number++;
            var line = raw.Trim();
            if (line == "" || line[0] == '#') continue;
            var words = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            Exception Bad(string why) => new InvalidDataException($"{Table}({number}): {why}: {line}");
            if (words[0] == "case")
            {
                if (words.Length != 3 || !Packages.Contains(words[2]) || cases.Any(item => item.Name == words[1])) throw Bad("a case needs a new name and a package");
                cases.Add(new Case { Name = words[1], Package = words[2] });
                continue;
            }
            var current = cases.LastOrDefault() ?? throw Bad("a line before the first case");
            switch (words[0])
            {
                case "on":
                    if (words.Length != 3 || (words[1].StartsWith("b.") ? words[1][2..] : words[1]) is not ("finished" or "signal" or "error") || !IsCall(words[2]) || current.Handler != "" || current.Steps.Count != 0)
                        throw Bad("a handler is on finished, signal or error, before the calls");
                    current.Handler = line;
                    break;
                case "do":
                    var columns = line.Split('|');
                    var call = columns[0].Split(' ', StringSplitOptions.RemoveEmptyEntries);
                    if (columns.Length != 3 || call.Length != 2 || !IsCall(call[1])) throw Bad("do <call> | <state> | <events>");
                    var state = columns[1].Split(' ', StringSplitOptions.RemoveEmptyEntries);
                    if (state.Length is < 3 or > 4 || !States.Contains(state[0].Replace("+paused", "")) || !Number(state[1], "time=", out var time) ||
                        !Number(state[2], "cpu=", out var cpu) || state.Length == 4 && state[3] != "refused") throw Bad("<state> time=<n> cpu=<n> [refused]");
                    var events = string.Join(' ', columns[2].Split(' ', StringSplitOptions.RemoveEmptyEntries));
                    if (events.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault(word => !IsEvent(word)) is { } unknown) throw Bad($"no event '{unknown}'");
                    current.Steps.Add(new Step(number, call[1], state[0].Replace("+paused", ""), state[0].EndsWith("+paused"), time, cpu, state.Length == 4, events));
                    break;
                case "differs":
                    var equals = line.IndexOf('=');
                    var why = line.IndexOf(" : ", StringComparison.Ordinal);
                    if (words.Length < 4 || !Engines.Contains(words[1]) || !int.TryParse(words[2], out var at) || at < 1 || at > current.Steps.Count ||
                        equals < 0 || why < equals || why + 3 >= line.Length || !Fields.Contains(words[3].Split('=')[0])) throw Bad("differs <engine> <line> <field>=<value> : <why>");
                    if (!current.Differs.TryAdd((words[1], at, words[3].Split('=')[0]), line[(equals + 1)..why].Trim())) throw Bad("said twice");
                    break;
                case "absent":
                    if (words.Length < 4 || !Engines.Contains(words[1]) || words[2] != ":") throw Bad("absent <engine> : <why>");
                    current.Absent += words[1] + " ";
                    break;
                default: throw Bad("no such line");
            }
        }
        return cases;

        static bool Number(string word, string name, out int value) { value = -1; return word == name + "-" || word.StartsWith(name) && int.TryParse(word[name.Length..], out value) && value >= 0; }
        static bool IsCall(string word)
        {
            if (word.StartsWith("late:")) return !word[5..].Contains("frame") && !word[5..].StartsWith("late:") && IsCall(word[5..]);
            var parts = (word.StartsWith("b.") ? word[2..] : word).Split(':');
            return parts.Length == 1 && parts[0] is "start" or "stop" or "finish" or "restart" or "pause" or "resume" or "signal" or "prewarm" or "break" or "delete" ||
                parts.Length == 2 && (parts[0] == "frame" && int.TryParse(parts[1], out var count) && count > 0 || parts[0] == "stop" && parts[1] != "" ||
                    parts[0] == "assign" && Packages.Contains(parts[1]));
        }
        static bool IsEvent(string word) => word is "/" or "call:ok" or "call:refused" || Event.IsMatch(word);
    }

    private static void RefusesTypingErrors()
    {
        const string good = "case a loop\ndo start | playing time=0 cpu=2 |\n";
        Read(good);
        foreach (var bad in new[] { "case a lop\n", "do start | playing time=0 cpu=2 |\n", good + "do late:strat | playing time=0 cpu=2 |\n", good + "do late:frame:1 | playing time=0 cpu=2 |\n", good + "do strat | playing time=0 cpu=2 |\n", good + "do start | plays time=0 cpu=2 |\n",
            good + "do start | playing cpu=2 time=0 |\n", good + "do start | playing time=0 cpu=2 | signal:bron#1@0(playing)\n", good + "do start | playing time=0 cpu=2 | signal:born\n", good + "differs unity 2 cpu=3 : no such line\n",
            good + "differs unity 1 gpu=3 : no such field\n", good + "differs unity 1 cpu=3\n", good + "absent uniyt : a typing error\n", good + "door\n" })
        {
            var refused = false;
            try { Read(bad); }
            catch (InvalidDataException error) { refused = error.Message.Contains(Table + "("); }
            if (!refused) throw new InvalidOperationException("The playback table takes a line that is wrong: " + bad);
        }
    }

    // On Start: Signal "born"; the game's "Go": Signal "heard" and, in "loop", three particles more. Two
    // particles at the start. An effect whose particles the game can call for at any time never ends by itself, so "short" has none.
    private static GraphSnapshot Loop() => Effect(1000, false);
    private static GraphSnapshot Lives() => Effect(Short, true);

    private static GraphSnapshot Effect(double life, bool automatic)
    {
        var start = Node("OnStart");
        var born = Signal("born");
        var go = Node("InputSignal", Parameter("name", "string", "Go"));
        var both = Node("Sequence", Parameter("outputs", "int", 2));
        var heard = Signal("heard");
        var cpu = Cpu(life, 0);
        cpu = cpu with { ChildGraph = cpu.ChildGraph! with { Nodes = [ParticleEmission.Create(cpu.Id, 0, 2, 3, true),
            .. cpu.ChildGraph.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind))] } };
        return (new GraphSnapshot([start, born, go, both, heard, cpu],
        [
            new(start.Id, born.Id, "signal", "then"), new(go.Id, both.Id, "signal", "then"), new(both.Id, heard.Id, "signal", "then_0"),
            .. automatic ? Array.Empty<GraphConnectionSnapshot>() : [new(both.Id, cpu.Id, ParticleEmission.PortId(ParticleEmission.DerivedId(cpu.Id, "burstSignal")), "then_1")]
        ]) with { AutoDestroyWhenIdle = automatic }).Alike();
    }

    // Two Signals of one frame, so that a handler of the first can end the play while the second waits. It never ends by itself.
    private static GraphSnapshot Pair()
    {
        var start = Node("OnStart");
        var both = Node("Sequence", Parameter("outputs", "int", 2));
        var (born, heard) = (Signal("born"), Signal("heard"));
        return (new GraphSnapshot([start, both, born, heard], [new(start.Id, both.Id, "signal", "then"),
            new(both.Id, born.Id, "signal", "then_0"), new(both.Id, heard.Id, "signal", "then_1")]) with { AutoDestroyWhenIdle = false }).Alike();
    }

    // The game's "Go" forces the whole effect, inside the call: over between two frames.
    private static GraphSnapshot Forced()
    {
        var (start, born, go, force) = (Node("OnStart"), Signal("born"), Node("InputSignal", Parameter("name", "string", "Go")), Node("ForceEffect"));
        return (new GraphSnapshot([start, born, go, force], [new(start.Id, born.Id, "signal", "then"), new(go.Id, force.Id, "signal", "then")])
            with { AutoDestroyWhenIdle = false }).Alike();
    }

    private static GraphSnapshot Brief()
    {
        var start = Node("OnStart");
        var born = Signal("born");
        return (new GraphSnapshot([start, born], [new(start.Id, born.Id, "signal", "then")]) with { AutoDestroyWhenIdle = true }).Alike();
    }

    // The build puts it beside the test program, which may stand outside the repository.
    private static string Source() => Path.Combine(AppContext.BaseDirectory, Table);
}
