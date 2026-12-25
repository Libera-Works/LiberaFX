using System.Text;
using LiberaFx.Services.Preview;

// #263: the engines' "statistics" message (counters and limits of the previewed effect) and the warning the editor
// shows for dropped valued signal firings.
internal static class PreviewStatisticsTests
{
    public static void Run()
    {
        var telemetry = new PreviewTelemetryStore();
        var peer = Guid.NewGuid();
        telemetry.Connect(peer, 3, _ => Task.CompletedTask);
        Require(telemetry.Receive(peer, Utf8(
            """{"type":"hello","version":1,"engine":"Unity","role":"editor","capabilities":["values"],"viewerName":"Unity Editor"}""")),
            "The fixture peer must say hello.");
        Require(!telemetry.Receive(peer, Statistics(1, """{"signalValueRejects":3}""", """{"signalValuesPerFrame":256}""")),
            "A peer without the statistics capability must not send statistics.");

        var engine = Guid.NewGuid();
        telemetry.Connect(engine, 3, _ => Task.CompletedTask);
        Require(telemetry.Receive(engine, Utf8(
            """{"type":"hello","version":1,"engine":"Godot","role":"editor","capabilities":["statistics"]}""")),
            "The statistics peer must say hello.");
        Require(telemetry.Clients(engine).Single() is { Statistics: null, StatisticsWarning: null },
            "No statistics, no warning.");
        Require(telemetry.Receive(engine, Statistics(4,
                """{"cpuSpawns":2,"signalValueRejects":37,"futureCounter":9}""", """{"signalValuesPerFrame":256,"futureLimit":1}""")),
            "A statistics message with known and unknown keys is accepted.");
        var statistics = telemetry.Clients(engine).Single().Statistics!;
        Require(statistics.ProgramSequence == 4 && statistics.Counters.Count == 1 && statistics.Counters["signalValueRejects"] == 37 &&
            statistics.Limits.Count == 1 && statistics.Limits["signalValuesPerFrame"] == 256,
            "Only the known counters and limits are kept.");
        var warning = telemetry.Clients(engine).Single().StatisticsWarning;
        Require(warning is not null && warning.StartsWith("Godot: ", StringComparison.Ordinal) && warning.Contains("37") &&
            warning.Contains("256") && warning.Contains("signalValuesPerFrame") && !warning.Contains("Connections."),
            "The warning names the engine, the count, the limit and the profile setting: " + warning);
        Require(PreviewStatisticsWarnings.Summary(telemetry.Clients()) == warning,
            "The status bar lists only the engines with a warning.");
        foreach (var language in new[] { "en", "ja" })
        {
            var path = Path.Combine(Translations(), $"Connections.{language}.json");
            using var json = System.Text.Json.JsonDocument.Parse(File.ReadAllText(path));
            var text = json.RootElement.GetProperty("Connections.SignalValueRejects").GetString()!;
            Require(text.Contains("{0}") && text.Contains("{1}") && text.Contains("{2}") && text.Contains("signalValuesPerFrame"),
                $"The {language} warning text has the engine, count and limit: {text}");
        }

        // #391: the renderer an engine draws with; one that its definition does not list gets a sentence.
        foreach (var (renderer, name, warns) in new[] { ("compatibility", "Compatibility", false), ("other_one", "other_one", true) })
        {
            var id = Guid.NewGuid();
            telemetry.Connect(id, 3, _ => Task.CompletedTask);
            Require(telemetry.Receive(id, Utf8(
                $$"""{"type":"hello","version":1,"engine":"Godot","role":"editor","capabilities":[],"renderer":"{{renderer}}"}""")), "Hello with a renderer.");
            var client = telemetry.Clients(id).Single();
            Require(client.Renderer == renderer && client.RendererName == name && client.RendererWarning is not null == warns &&
                (!warns || client.RendererWarning!.Contains("other_one") && client.RendererWarning.Contains("forwardPlus, mobile, compatibility")),
                "The renderer of the hello: " + client.RendererName + " " + client.RendererWarning);
            telemetry.Disconnect(id);
        }
        Require(telemetry.Clients(engine).Single() is { Renderer: null, RendererName: null, RendererWarning: null }, "A hello without a renderer.");

        foreach (var invalid in new[]
        {
            Statistics(5, """{"signalValueRejects":-1}""", "{}"),
            Statistics(5, """{"signalValueRejects":1.5}""", "{}"),
            Statistics(5, """{"signalValueRejects":"3"}""", "{}"),
            Statistics(5, """{"signalValueRejects":1,"signalValueRejects":2}""", "{}"),
            Statistics(5, "[]", "{}"),
            Statistics(-1, "{}", "{}"),
            Groups(5, """{"id":"no","name":"","rejected":1,"limit":32,"memory":false}"""),
            Groups(5, """{"id":"6f0c7d1e-58a2-4d0b-9f3e-2b1a4c5d6e7f","name":"","rejected":-1,"limit":32,"memory":false}"""),
            Groups(5, """{"id":"6f0c7d1e-58a2-4d0b-9f3e-2b1a4c5d6e7f","name":"","rejected":1,"limit":32}"""),
            Groups(5, string.Join(",", Enumerable.Repeat(Group("", 1, 32, false), 33))),
            Utf8("""{"type":"statistics","programSequence":5,"counters":{}}"""),
            Utf8("""{"type":"statistics","programSequence":5,"counters":{},"limits":{},"extra":1}"""),
            Statistics(5, "{" + string.Join(",", Enumerable.Range(0, 33).Select(i => $"\"c{i}\":1")) + "}", "{}"),
        })
            Require(!telemetry.Receive(engine, invalid), "An invalid statistics message is refused: " + Encoding.UTF8.GetString(invalid));
        Require(!telemetry.Receive(engine, Statistics(3, "{}", "{}")) &&
            telemetry.Clients(engine).Single().Statistics!.Counters["signalValueRejects"] == 37,
            "A message about an older program is refused.");
        Require(telemetry.Receive(engine, Statistics(5, "{}", """{"signalValuesPerFrame":256}""")) &&
            telemetry.Clients(engine).Single().StatisticsWarning is null,
            "A new program whose effect dropped nothing clears the warning.");
        Require(telemetry.Receive(engine, Statistics(5, """{"signalValueRejects":2}""", "{}")) &&
            telemetry.Clients(engine).Single().StatisticsWarning!.Contains(" 256 "),
            "Without a limit the warning uses the default of 256.");
        VerifyGroups(telemetry, engine);
        telemetry.Disconnect(engine);
        Require(PreviewStatisticsWarnings.Summary(telemetry.Clients()).Length == 0, "A disconnected engine's warning goes away.");
        Console.WriteLine("Preview statistics (#263) checks passed.");
    }

    // #376: a Spawnable Group at its limit, beside the other warning; without a name the warning shows the group's id.
    private static void VerifyGroups(PreviewTelemetryStore telemetry, Guid engine)
    {
        Require(telemetry.Receive(engine, Groups(6, Group("Sparks", 12, 32, false) + "," + Group("", 3, 4194304, true),
            """{"signalValueRejects":2}""")), "A statistics message with groups is accepted.");
        var peer = telemetry.Clients(engine).Single();
        Require(peer.Statistics!.Groups.Count == 2 && peer.Statistics.Groups[0] is { Name: "Sparks", Rejected: 12, Limit: 32, Memory: false },
            "Every group is kept.");
        var lines = peer.StatisticsWarning!.Split(Environment.NewLine);
        Require(lines.Length == 3 && lines.All(line => line.StartsWith("Godot: ", StringComparison.Ordinal) && !line.Contains("Connections.")) &&
            lines[0].Contains("signalValuesPerFrame") &&
            lines[1].Contains("Sparks") && lines[1].Contains("12") && lines[1].Contains("32") && lines[1].Contains("maxActivePerTemplate") &&
            lines[2].Contains("6f0c7d1e-58a2-4d0b-9f3e-2b1a4c5d6e7f") && lines[2].Contains("4096 KiB") && lines[2].Contains("memoryPerTemplateKiB"),
            "One line per warning, with the group, the count, the limit and the setting: " + peer.StatisticsWarning);
        foreach (var language in new[] { "en", "ja" })
        {
            using var json = System.Text.Json.JsonDocument.Parse(File.ReadAllText(Path.Combine(Translations(), $"Connections.{language}.json")));
            foreach (var key in new[] { "Connections.GroupInstanceRejects", "Connections.GroupInstanceRejectsMost", "Connections.GroupMemoryRejects" })
            {
                var text = json.RootElement.GetProperty(key).GetString()!;
                Require(Enumerable.Range(0, 4).All(index => text.Contains("{" + index + "}")), $"The {language} text {key} has every number: {text}");
            }
        }
        Require(telemetry.Receive(engine, Groups(6, Group("Sparks", 1, PreviewStatisticsWarnings.MaxInstancesPerGroup, false))) &&
            telemetry.Clients(engine).Single().StatisticsWarning is { } most && most.Contains("Sparks") && !most.Contains("maxActivePerTemplate"),
            "At the highest limit the warning names no setting to raise.");
        Require(telemetry.Receive(engine, Statistics(7, "{}", "{}")) && telemetry.Clients(engine).Single() is
            { Statistics.Groups.Count: 0, StatisticsWarning: null }, "A message without groups clears the warning.");
    }

    private static string Group(string name, ulong rejected, ulong limit, bool memory) =>
        $$"""{"id":"6f0c7d1e-58a2-4d0b-9f3e-2b1a4c5d6e7f","name":"{{name}}","rejected":{{rejected}},"limit":{{limit}},"memory":{{(memory ? "true" : "false")}}}""";

    private static byte[] Groups(long sequence, string groups, string counters = "{}") =>
        Utf8($$"""{"type":"statistics","programSequence":{{sequence}},"counters":{{counters}},"limits":{},"groups":[{{groups}}]}""");

    private static byte[] Statistics(long sequence, string counters, string limits) =>
        Utf8($$"""{"type":"statistics","programSequence":{{sequence}},"counters":{{counters}},"limits":{{limits}}}""");

    // The repository's Editor/Assets/Translations, found upward from the test binary.
    private static string Translations()
    {
        for (var folder = new DirectoryInfo(AppContext.BaseDirectory); folder is not null; folder = folder.Parent)
        {
            var candidate = Path.Combine(folder.FullName, "Editor", "Assets", "Translations");
            if (File.Exists(Path.Combine(candidate, "Connections.en.json"))) return candidate;
        }
        var current = Path.Combine(Environment.CurrentDirectory, "Editor", "Assets", "Translations");
        if (Directory.Exists(current)) return current;
        throw new DirectoryNotFoundException("Editor/Assets/Translations not found above " + AppContext.BaseDirectory);
    }

    private static byte[] Utf8(string text) => Encoding.UTF8.GetBytes(text);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
