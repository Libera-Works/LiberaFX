using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text.Json;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Main;

/// <summary>
/// #237: the Godot editor live preview, end to end. A PreviewHost and a discovery pipe with a test name stand in for
/// the LIBERA FX editor (with the CpuFountain sample open); a staged Godot project enables the LIBERA FX plugin; the
/// Godot editor (a window, not headless: the check reads the 3D viewport's pixels) presses "Connect to LIBERA FX",
/// which finds the pipe, pins the certificate and plays the package in the editor viewport.
/// The plugin's test hook (Tests/liberafx_editor_preview_test.gd) checks placement, camera and pixels.
/// </summary>
internal static class GodotEditorPreviewTests
{
    public static void Run(string godotExecutable, string extensionDll)
    {
        var dataRoot = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
        Require(!string.IsNullOrWhiteSpace(dataRoot) && Path.IsPathFullyQualified(dataRoot),
            "Set an absolute isolated LIBERAFX_DATA_ROOT for the Godot editor preview check.");
        Require(Path.IsPathFullyQualified(godotExecutable) && File.Exists(godotExecutable),
            "Pass an absolute path to the Godot executable.");
        Require(Path.IsPathFullyQualified(extensionDll) && File.Exists(extensionDll),
            "Pass an absolute path to the Godot extension DLL.");
        GodotPackagePreviewTests.RunWithDispatcher(VerifyAsync(godotExecutable, extensionDll, dataRoot!),
            TimeSpan.FromMinutes(6));
    }

    private static async Task VerifyAsync(string godotExecutable, string extensionDll, string dataRoot)
    {
        if (!OperatingSystem.IsWindows())
        {
            TestEnvironment.Skip("platform:windows", "Local discovery is Windows-only.");
            return;
        }
        var probe = new TcpListener(IPAddress.Loopback, 0);
        probe.Start();
        var port = ((IPEndPoint)probe.LocalEndpoint).Port;
        probe.Stop();

        var repository = GodotPackagePreviewTests.FindRepositoryRoot();
        using var host = new PreviewHost(port);
        var model = new MainViewModel();
        var sample = Path.Combine(repository, "Editor", "Assets", "Samples", "CpuFountain.lfxproj");
        model.SetStorageProvider(LiberaFx.Tests.AssetPickEndToEndTests.LocalPicker.Create(sample));
        await model.OpenProjectPathAsync(Path.Combine(repository, "Editor", "Assets", "Samples", "CpuFountain.lfxproj"));
        model.Playback.Play();

        var projectRoot = Path.Combine(dataRoot, "godot-editor-preview-" + Guid.NewGuid().ToString("N"));
        var addon = Path.Combine(projectRoot, "addons", "liberafx");
        Directory.CreateDirectory(Path.Combine(addon, "bin"));
        Directory.CreateDirectory(Path.Combine(addon, "shaders"));
        var godotSource = Path.Combine(repository, "Plugins", "Godot");
        foreach (var name in new[] { "liberafx.gdextension", "plugin.cfg", "icon.png" })
            File.Copy(Path.Combine(godotSource, name), Path.Combine(addon, name));
        foreach (var script in Directory.GetFiles(godotSource, "liberafx_*.gd"))
            File.Copy(script, Path.Combine(addon, Path.GetFileName(script)));
        foreach (var shader in Directory.GetFiles(Path.Combine(godotSource, "shaders")))
            File.Copy(shader, Path.Combine(addon, "shaders", Path.GetFileName(shader)));
        File.Copy(Path.Combine(godotSource, "Tests", "liberafx_editor_preview_test.gd"),
            Path.Combine(addon, "liberafx_editor_preview_test.gd"));
        // #279: the hook's viewport read-back goes through the capture helper at the project root (res://).
        File.Copy(Path.Combine(godotSource, "Tests", "liberafx_test_capture.gd"), Path.Combine(projectRoot, "liberafx_test_capture.gd"));
        File.Copy(extensionDll, Path.Combine(addon, "bin", "liberafx_godot.dll"));
        File.WriteAllText(Path.Combine(projectRoot, "project.godot"),
            "config_version=5\n\n[application]\nconfig/name=\"LIBERA FX editor preview test\"\n" +
            "run/main_scene=\"res://main.tscn\"\n\n" +
            "[editor_plugins]\nenabled=PackedStringArray(\"res://addons/liberafx/plugin.cfg\")\n\n" +
            "[libera_fx]\nruntime/keep_compute_shaders=false\n\n" +
            "[rendering]\nrenderer/rendering_method=\"forward_plus\"\n");
        File.WriteAllText(Path.Combine(projectRoot, "main.tscn"),
            "[gd_scene format=3]\n\n[node name=\"Main\" type=\"Node3D\"]\n");
        // The extension is registered up front, as in a project that has opened the addon once: when the first scan
        // finds it instead and loads it mid-run, Godot 4.8 crashes while quitting right after the import (#243: a
        // Godot bug; any GDExtension that registers a class does it; docs/site/troubleshooting.md#godot-first-import).
        Directory.CreateDirectory(Path.Combine(projectRoot, ".godot"));
        File.WriteAllText(Path.Combine(projectRoot, ".godot", "extension_list.cfg"), "res://addons/liberafx/liberafx.gdextension\n");
        var resultPath = Path.Combine(projectRoot, "editor-preview-result.json");
        var pipeName = PreviewDiscoveryPipe.Prefix + Environment.ProcessId + ".godot-editor." + Guid.NewGuid().ToString("N");

        Process? godot = null;
        var log = new System.Text.StringBuilder();
        try
        {
            await host.StartAsync(model);
            using var discovery = new PreviewDiscoveryPipe(host.ActualEndpoint, host.AccessToken, host.Fingerprint,
                pipeName, host.PublicCertificatePem);
            var appData = Directory.CreateDirectory(Path.Combine(projectRoot, "appdata")).FullName;
            // One import pass registers the extension, as a freshly copied addon needs.
            RunGodot(godotExecutable, projectRoot, appData, TimeSpan.FromMinutes(3),
                "--headless", "--path", projectRoot, "--import");
            godot = StartGodot(godotExecutable, projectRoot, appData, log, new Dictionary<string, string>
            {
                ["LIBERAFX_GODOT_TEST_EDITOR_PREVIEW"] = resultPath,
                ["LIBERAFX_PREVIEW_DISCOVERY_PIPE"] = pipeName
            }, "--editor", "--path", projectRoot, "--resolution", "1280x800");
            var deadline = DateTime.UtcNow + TimeSpan.FromMinutes(4);
            var pictures = PicturesAsync(model, godot, projectRoot);
            var stopped = false;
            while (!godot.HasExited && DateTime.UtcNow < deadline)
            {
                await Task.Delay(200);
                if (stopped || !pictures.IsCompleted) continue;
                stopped = true;
                discovery.Dispose(); // the editor is gone with its pipe; the dock tells which attempt runs
                await host.StopAsync();
            }
            Require(godot.HasExited, "The Godot editor did not finish the preview check within 4 minutes.");
            Require(File.Exists(resultPath),
                $"The Godot editor exited ({godot.ExitCode}) without a result.\n{log}");
            using var result = JsonDocument.Parse(File.ReadAllText(resultPath));
            var root = result.RootElement;
            Require(root.GetProperty("ok").GetBoolean(),
                "Godot editor preview failed: " + root.GetProperty("error").GetString() +
                " (status: " + root.GetProperty("status").GetString() + ")\n" + log);
            await pictures;
            Console.WriteLine("Godot editor preview PASS: one-button discovery, pinned certificate, internal preview " +
                "root in the editor viewport, editor camera, attempts counted in the dock, " +
                root.GetProperty("checks").GetProperty("changed_pixels").GetInt32() + " changed pixels.");
        }
        finally
        {
            if (godot is { HasExited: false })
            {
                try { godot.Kill(true); await godot.WaitForExitAsync(); }
                catch (InvalidOperationException) { }
            }
            godot?.Dispose();
            await host.StopAsync();
            model.DisposeStorageFiles();
        }
    }

    // #354: requests the editor sends over the real connection: an asset page and the preview pictures.
    private static async Task PicturesAsync(MainViewModel model, Process godot, string projectRoot)
    {
        var engine = model.PreviewAssets;
        while (!engine.AnyDrawsPictures)
        {
            if (godot.HasExited) return; // the caller tells why
            await Task.Delay(200);
        }
        try
        {
            var page = await engine.CatalogAsync(assetClass: "texture");
            Require(page.Assets.Any(asset => asset.Path.EndsWith("icon.png", StringComparison.Ordinal)), "Godot lists its textures over the connection.");
            var settings = new PreviewPictureSettings([0, 30, 60], 256, 1, [0.35, 0.35, 0.35], [0, 1, -8], [0, 1, 0]);
            var first = await engine.PicturesAsync(settings);
            var second = await engine.PicturesAsync(settings);
            Require(first.Images.Length == 3 && first.Images.Zip(second.Images).All(pair => pair.First.AsSpan().SequenceEqual(pair.Second)),
                "The same request gives the same pictures.");
            Require(!first.Images[0].AsSpan().SequenceEqual(first.Images[2]), "The fountain is seen after a second.");
            var sheet = PreviewPictureSheet.Create(first, second);
            File.WriteAllBytes(Path.Combine(projectRoot, "preview-pictures.png"), sheet);
            if (Environment.GetEnvironmentVariable("LIBERAFX_TEST_CAPTURE_DIR") is { Length: > 0 } captures)
                File.WriteAllBytes(Path.Combine(Directory.CreateDirectory(captures).FullName, "preview-pictures.png"), sheet);
            await FluidPicturesAsync(engine, projectRoot);
        }
        finally { File.WriteAllText(Path.Combine(projectRoot, "pictures.done"), ""); }
    }

    // #400: a fluid that is not the effect on show, from the request to the files.
    private static async Task FluidPicturesAsync(PreviewAssetStore engine, string projectRoot)
    {
        var captures = Environment.GetEnvironmentVariable("LIBERAFX_TEST_CAPTURE_DIR");
        var smoke = 0d;
        // #349: a dense smoke without light and in the light of the pictures' sun, where it throws a shadow on itself.
        foreach (var name in new[] { "Fluid3DSmoke", "DenseSmoke", "DenseSmokeLit", "Fluid3DFire", "Fluid3DWater", LiberaFx.Services.Samples.ParticleSamples.LitExplosionName })
        {
            var (dense, lit) = (name.StartsWith("Dense", StringComparison.Ordinal), name == "DenseSmokeLit");
            var graph = LiberaFx.Services.Samples.ParticleSamples.Create(dense ? "Fluid3DSmoke" : name);
            if (dense) graph = FluidPicturesTests.WithVolume(graph, volume => volume with
                { Absorption = 180, Light = lit ? new() { Source = LiberaFx.Converter.Gpu.Fluid3DLightSource.Scene } : null });
            var fluid = FluidPicturesTests.Fluid(graph).Id;
            var watch = Stopwatch.StartNew();
            var result = await FluidPictures.WriteAsync(graph, new(fluid, new() { Name = name, Width = 128, Height = 128, Frames = 16, Seconds = 1 },
                Path.Combine(projectRoot, "fluid-pictures")), engine);
            var file = result.Pictures.Files.Single();
            var (width, height, pixels) = PictureSequenceTests.Decode(File.ReadAllBytes(file));
            Require(width == 512 && height == 512, $"{name}: the sheet has 4 x 4 tiles.");
            // The pixels of one tile that the fluid covers.
            int Covered(int column, int row) => Enumerable.Range(0, 128 * 128)
                .Count(index => pixels[((row * 128 + index / 128) * width + column * 128 + index % 128) * 4 + 3] > 8);
            var (second, last) = (Covered(1, 0), Covered(3, 3));
            Console.WriteLine($"OBS: {name}: 16 pictures of 128 x 128 in {watch.Elapsed.TotalSeconds:0.0} s, brightness {result.Pictures.Description.Brightness:0.00}, " +
                $"{new FileInfo(file).Length} bytes, cut at the edge: {result.Pictures.CutAtEdge}, covered: {second} to {last} of 16384 pixels");
            // They all grow from their source; the water also has a pool from the start. The explosion stands in a Spawnable Group.
            Require(second > 100 && last > second + 200, $"{name}: the fluid is in the pictures and grows.");
            // The darkest twentieth (0 to 255) of where the last tile is covered.
            var shades = Enumerable.Range(0, 128 * 128).Select(index => ((3 * 128 + index / 128) * width + 3 * 128 + index % 128) * 4)
                .Where(at => pixels[at + 3] > 8).Select(at => (pixels[at] + pixels[at + 1] + pixels[at + 2]) / 3d).Order().ToArray();
            var shade = shades[shades.Length / 20];
            Console.WriteLine($"OBS: {name}: darkest twentieth of the last tile {shade:0.0}");
            if (dense && !lit) smoke = shade;
            if (lit) Require(shade < smoke - 20, $"The smoke has a shadow side in the light: {smoke:0.0} without it, {shade:0.0} with it.");
            if (captures is { Length: > 0 }) File.Copy(file, Path.Combine(Directory.CreateDirectory(captures).FullName, name + ".png"), true);
        }
    }

    private static Process StartGodot(string executable, string workingDirectory, string appData,
        System.Text.StringBuilder log, IReadOnlyDictionary<string, string>? environment, params string[] arguments)
    {
        var start = new ProcessStartInfo(executable)
        {
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            WorkingDirectory = workingDirectory
        };
        foreach (var argument in arguments) start.ArgumentList.Add(argument);
        start.Environment["APPDATA"] = appData;
        start.Environment["LOCALAPPDATA"] = appData;
        if (environment is not null)
            foreach (var (key, value) in environment) start.Environment[key] = value;
        var process = Process.Start(start) ?? throw new InvalidOperationException("Could not start Godot.");
        void Append(object _, DataReceivedEventArgs line)
        {
            if (line.Data is null) return;
            lock (log) log.AppendLine(line.Data);
        }
        process.OutputDataReceived += Append;
        process.ErrorDataReceived += Append;
        process.BeginOutputReadLine();
        process.BeginErrorReadLine();
        return process;
    }

    private static void RunGodot(string executable, string workingDirectory, string appData, TimeSpan timeout,
        params string[] arguments)
    {
        var log = new System.Text.StringBuilder();
        using var process = StartGodot(executable, workingDirectory, appData, log, null, arguments);
        if (!process.WaitForExit(timeout))
        {
            process.Kill(true);
            throw new TimeoutException("Godot import timed out.\n" + log);
        }
        process.WaitForExit();
        // A Windows exception code as exit code (0xC0000005 ...): Godot crashed. The test runners turn off the
        // crash dialog (Tools/liberatools/crash_dialogs.py), so the crash ends the process here instead of a timeout.
        if ((process.ExitCode & 0xF0000000) == 0xC0000000)
            throw new InvalidOperationException($"Godot crashed (exception 0x{process.ExitCode:X8}).\n" + log);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
