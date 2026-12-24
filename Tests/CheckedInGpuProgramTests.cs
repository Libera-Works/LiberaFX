using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Project;
using LiberaGpu.UnrealExport;

namespace LiberaFx.Tests;

// #446: GPU programs that are checked in as compiled packets must be what the compiler writes today. The packets of math.kernels.json
// were once out of date and nothing said so. Generated shaders have their own check (converter: shaders --verify), and so has
// white-emitter.lfxgpu (--gpu-program-export). Not checked: the sample effects in the Unreal plugin's content, which only Unreal
// writes (Tools/Write-UnrealClipSample.py).
internal static partial class CheckedInGpuProgramTests
{
    private const string Unreal = "Plugins/Unreal/LiberaRuntimeForUnreal/";
    private const string RenderPasses = Unreal + "Source/LiberaGpuRuntime/Private/LiberaGpuRenderPasses.cpp";

    [GeneratedRegex("TEXT\\(\"([A-Za-z0-9+/=]+)\"\\)")]
    private static partial Regex Piece();

    public static void Run()
    {
        var root = Repository();
        var stale = new List<string>();
        Probes(root, stale);
        DefaultSprite(root, stale);
        if (stale.Count > 0)
            throw new InvalidOperationException("Checked-in GPU programs are not what the compiler writes now:\n  " + string.Join("\n  ", stale));
        Console.WriteLine("PASS checked-in GPU programs: the Unreal math and noise probes and the default Sprite Render Graph are what the compiler writes now.");
    }

    private static string Repository()
    {
        foreach (var start in new[] { Environment.CurrentDirectory, AppContext.BaseDirectory })
            for (var directory = new DirectoryInfo(start); directory is not null; directory = directory.Parent)
                if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        throw new InvalidOperationException("The repository was not found.");
    }

    private static void Probes(string root, List<string> stale)
    {
        foreach (var (name, program) in new[] { ("math", GpuSamples.CreateMathProbe()), ("noise", GpuSamples.CreateNoiseProbe()), ("noiseguards", GpuSamples.CreateNoiseGuardProbe()) })
        {
            var file = $"{Unreal}Source/LiberaGpuRuntime/Private/Tests/Fixtures/{name}.kernels.json";
            using var document = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(root, file)));
            var compiled = GpuCompiler.Compile(program);
            var written = document.RootElement.GetProperty("kernels").EnumerateArray()
                .Select(kernel => (kernel.GetProperty("id").GetString(), kernel.GetProperty("stage").GetString(), kernel.GetProperty("base64").GetString()));
            var wanted = compiled.RegisterKernels
                .Select(kernel => ((string?)kernel.KernelId, (string?)kernel.Stage.ToString(), (string?)Convert.ToBase64String(kernel.SerializeLittleEndian())));
            if (document.RootElement.GetProperty("contentHash").GetString() != compiled.ContentHash || !written.SequenceEqual(wanted))
                stale.Add($"{file}: write the probes with Converter/Gpu.Tests, then run Converter/UnrealExport.Tests --ue-fixtures <probes> <the folder of this file>.");
        }
    }

    private static void DefaultSprite(string root, List<string> stale)
    {
        var bundle = UnrealGpuExporter.Compile(GpuSamples.CreateEmitter() with { Resources = [new() { Id = "billboardTexture", Kind = ResourceKind.Texture2D }] },
            new Dictionary<string, string> { ["billboardTexture"] = "/Game/FX/T_Spark.T_Spark" });
        var wanted = bundle.RendererBindings[0].RenderGraph!.Base64;
        var written = string.Concat(Piece().Matches(File.ReadAllText(Path.Combine(root, RenderPasses))).Select(match => match.Groups[1].Value).Where(text => text.Length > 60 || text.EndsWith('=')));
        if (written != wanted) stale.Add($"{RenderPasses}: the text of LiberaGpuDiagnosticSpriteStep has to be\n    {wanted}");
    }
}
