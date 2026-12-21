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

        foreach (var invalid in new[]
        {
            Statistics(5, """{"signalValueRejects":-1}""", "{}"),
            Statistics(5, """{"signalValueRejects":1.5}""", "{}"),
            Statistics(5, """{"signalValueRejects":"3"}""", "{}"),
            Statistics(5, """{"signalValueRejects":1,"signalValueRejects":2}""", "{}"),
            Statistics(5, "[]", "{}"),
            Statistics(-1, "{}", "{}"),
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
        telemetry.Disconnect(engine);
        Require(PreviewStatisticsWarnings.Summary(telemetry.Clients()).Length == 0, "A disconnected engine's warning goes away.");
        Console.WriteLine("Preview statistics (#263) checks passed.");
    }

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
