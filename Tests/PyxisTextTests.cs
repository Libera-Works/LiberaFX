using LiberaFx.Converter;

namespace LiberaFx.Tests;

/// <summary>
/// The Pyxis of a few samples, and of effects with the cards that no sample has (Tests/Fixtures/Nodes), as text (docs/design/foundation-2.md, P1), compared with Tests/Fixtures/Pyxis. A difference is a change of what the converter writes: look at it, and
/// when it is meant, write the files again with <c>--pyxis-text write</c>.
/// </summary>
internal static class PyxisTextTests
{
    // CPU stages, a Render Graph on the GPU and pictures; a GPU particle; a Direct Draw; constraints.
    private static readonly string[] Samples = ["CpuFountain", "GpuCurlTurbulence", "DirectRubberBand", "CpuConstraintRope"];

    public static async Task RunAsync(bool write)
    {
        var nodes = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "Nodes");
        string[] fixtures = [.. Directory.GetFiles(nodes, "*.lfxproj").Order(StringComparer.Ordinal).Select(path => Path.GetFileNameWithoutExtension(path)!)];
        var written = string.Concat(fixtures.Select(name => File.ReadAllText(Path.Combine(nodes, name + ".lfxproj"))));
        foreach (var call in new[] { "evenDirections(", "remap(", "twoPointTransform(", "burstPerEvent(", "eventOfParticle(", "repeats:" }) Require(written.Contains(call, StringComparison.Ordinal), $"No fixture has {call}.");
        var folder = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "Pyxis");
        var different = new List<string>();
        foreach (var sample in Samples.Concat(fixtures))
        {
            var path = Path.Combine(fixtures.Contains(sample) ? nodes : Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), sample + ".lfxproj");
            var text = await PyxisText.OfFileAsync(path, "godot");
            Require(text == await PyxisText.OfFileAsync(path, "godot"), $"{sample}: the text is another one the second time.");
            var golden = Path.Combine(folder, sample + ".txt");
            if (write) { Directory.CreateDirectory(folder); File.WriteAllText(golden, text); continue; }
            Require(File.Exists(golden), $"{golden} is missing. Write it with --pyxis-text write.");
            var (now, was) = (text.Split('\n'), File.ReadAllText(golden).ReplaceLineEndings("\n").Split('\n'));
            var line = Enumerable.Range(0, Math.Max(now.Length, was.Length)).FirstOrDefault(index => now.ElementAtOrDefault(index) != was.ElementAtOrDefault(index), -1);
            if (line >= 0) different.Add($"{sample}, line {line + 1}:\n    was {was.ElementAtOrDefault(line)}\n    now {now.ElementAtOrDefault(line)}");
        }
        Require(different.Count == 0, "The converter writes other instructions. When that is meant: --pyxis-text write.\n  " + string.Join("\n  ", different));
        Console.WriteLine($"PASS Pyxis as text: {Samples.Length} samples and {fixtures.Length} fixtures {(write ? "written" : "as before")}");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Pyxis as text: " + message);
    }
}
