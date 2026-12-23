using System.Diagnostics;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Windows;

/// <summary>
/// #329/#325: the sample of a node made by C# code (Samples/NodePack.Studio.Handler) goes through the steps of docs/site/node-packs.md: it is
/// built with the page's command, and converted on the command line and in the editor, with the permission each of them needs.
/// </summary>
internal static class NodePackHandlerSampleTests
{
    private const string Id = "studio.nodes.code", Effect = "effects/Ripple.lfxproj", BuildArguments = "build Samples/NodePack.Studio.Handler -c Release";

    public static void Run()
    {
        var repository = GodotPackagePreviewTests.FindRepositoryRoot();
        var source = Path.Combine(repository, "Samples", "NodePack.Studio.Handler");
        var root = Path.Combine(AppDataDirectory.Root, "node-pack-handler-sample", Guid.NewGuid().ToString("N")[..8]);

        // Steps 1 and 2: the build folder is the pack, and nothing else is in it.
        var built = Build(repository, root);
        string[] files = [.. Directory.GetFiles(built).Select(file => Path.GetFileName(file)).Order(StringComparer.Ordinal)];
        Require(files.SequenceEqual(["StudioNodes.dll", NodePackFile.FileName]), "The build folder is the finished pack: " + string.Join(", ", files));
        var sample = NodePackSampleTests.Copy(Path.Combine(repository, "Samples", "NodePack.Studio"), Path.Combine(root, "NodePack.Studio"));
        var dll = Path.Combine(NodePackSampleTests.Copy(built, Path.Combine(sample, "nodes", "code")), "StudioNodes.dll");
        File.Copy(Path.Combine(source, Effect), Path.Combine(sample, Effect));

        CommandLine(root, sample, dll);
        Editor(sample, dll);

        try
        {
            Use(Path.Combine(sample, "nodes"), sample);
            Require(GraphSnapshot.SameModule(NodePackSampleTests.Load(SampleRegeneration.Bytes(Create())), NodePackSampleTests.Load(File.ReadAllBytes(Path.Combine(source, Effect)))),
                "The sample's effect is as its generator makes it");
            Values();
        }
        finally { ProjectNodePacks.Use([], null); }
        Pages(repository, source);
        Console.WriteLine("The sample of a node made by C# code: built, not run before it is allowed, converted on the command line and in the editor, and shown by the page.");
    }

    /// <summary>Saves the effect of the sample again from code.</summary>
    public static void Write(string sample)
    {
        var root = Path.Combine(AppDataDirectory.Root, "node-pack-handler-sample", Guid.NewGuid().ToString("N")[..8]);
        var folder = NodePackSampleTests.Copy(Build(GodotPackagePreviewTests.FindRepositoryRoot(), root), Path.Combine(root, "nodes", "code"));
        Use(Path.GetDirectoryName(folder)!, Path.Combine(sample, "..", "NodePack.Studio"));
        Directory.CreateDirectory(Path.Combine(sample, "effects")); // not beside the .csproj: dotnet build takes every file named *proj there for a project
        File.WriteAllBytes(Path.Combine(sample, Effect), SampleRegeneration.Bytes(Create()));
        ProjectNodePacks.Use([], null);
    }

    // Step 1, in the page's words, in a copy of the two projects it needs: nothing is written into the repository, where other builds may run.
    private static string Build(string repository, string root)
    {
        var copy = Path.Combine(root, "repository");
        foreach (var project in new[] { "Samples/NodePack.Studio.Handler", "SDK/LiberaFx.Nodes.Abstractions" })
        {
            var folder = Directory.CreateDirectory(Path.Combine(copy, project)).FullName;
            foreach (var file in Directory.GetFiles(Path.Combine(repository, project))) File.Copy(file, Path.Combine(folder, Path.GetFileName(file)));
        }
        var start = new ProcessStartInfo("dotnet", BuildArguments) { WorkingDirectory = copy, UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
        start.Environment["MSBUILDDISABLENODEREUSE"] = "1"; // no process stays behind
        start.Environment["UseSharedCompilation"] = "false";
        using var process = Process.Start(start)!;
        var error = process.StandardError.ReadToEndAsync();
        var printed = process.StandardOutput.ReadToEnd();
        process.WaitForExit();
        Require(process.ExitCode == 0, $"dotnet {BuildArguments} ended with {process.ExitCode}: {printed}{error.Result}");
        return Path.Combine(copy, "Samples", "NodePack.Studio.Handler", "bin", "Release", "net10.0");
    }

    // The command of the page, first without the permission: the message shows the text to add, which is then used as it is.
    private static void CommandLine(string root, string sample, string dll)
    {
        string effects = Path.Combine(sample, "effects"), output = Path.Combine(root, "out");
        string[] options = ["--nodes", Path.Combine(sample, "nodes"), "--project", Path.Combine(sample, "project.lfxsettings")];
        var refused = NodePackSampleTests.Converter(1, ["batch", effects, Path.Combine(root, "refused"), .. options]);
        var permission = $"--trust-pack {Id}={Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(dll)))}";
        Require(refused.Contains(permission, StringComparison.Ordinal), $"The message shows '{permission}': {refused}");
        NodePackSampleTests.Converter(0, ["batch", effects, output, .. options, .. permission.Split(' ')]);
        var ripple = NodePackSampleTests.Operators(output, "Ripple");
        Require(ripple.Contains("libera.nodes.gpu/Sin") && !ripple.Any(name => name.StartsWith("studio.", StringComparison.Ordinal)),
            "Ripple is made of built-in operators, so it needs nothing in the game: " + string.Join(", ", ripple));
    }

    // Steps 3 and 4: the box on the page Node Packs, the question, and the effect.
    private static void Editor(string sample, string dll)
    {
        if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT"))) return; // never touch the user's own list
        var model = new MainViewModel();
        SettingsWindow? page = null;
        Window? window = null;
        var hash = "";
        try
        {
            Require(model.TeamProfiles.Save(null, "Studio " + Guid.NewGuid().ToString("N"), "", Path.Combine(sample, "nodes")) &&
                model.TeamProfiles.SetProjectSettingsFile(model.TeamProfiles.Active.Id, Path.Combine(sample, "project.lfxsettings")), model.TeamProfiles.Status);
            page = new SettingsWindow { DataContext = model };
            page.Show();
            page.FindControl<TabControl>("SettingsTabs")!.SelectedItem = page.FindControl<TabItem>("NodePacksTab");
            CheckBox? Allow() => page.FindControl<StackPanel>("NodePackRows")!.GetVisualDescendants().OfType<CheckBox>()
                .SingleOrDefault(box => box.Tag is NodePackFile { Id: Id } && Equals(box.Content, model.Localization.Get("NodePacks.Dll.Allow").Replace("{0}", "StudioNodes.dll")));
            static string[] Usable() => [.. ProjectNodePacks.Usable.Select(item => item.Descriptor.FullName).Order(StringComparer.Ordinal)];
            WaitFor(() => Allow() is not null);
            Require(Allow() is { IsChecked: false } && Usable().SequenceEqual(["studio.nodes.fx/Glow", "studio.nodes.fx/Pulse", "studio.nodes.fx/Wobble"]),
                "Before the permission the sample project has its own nodes only: " + string.Join(", ", Usable()));
            hash = ProjectNodePacks.Found.Single(item => item.Pack?.Id == Id).Pack!.Assembly!.Hash;

            var box = Allow()!;
            box.IsChecked = true;
            box.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            WaitFor(() => page.OwnedWindows.Count > 0);
            var question = page.OwnedWindows.Single();
            Require(question.GetVisualDescendants().OfType<TextBlock>().Any(text => text.Text?.Contains(dll, StringComparison.Ordinal) == true) && !Usable().Contains(Id + "/Ripple"),
                "The question shows the file, and nothing is allowed while it is open");
            question.GetVisualDescendants().OfType<Button>().Single(item => item.Name == "NodePackDllAllow").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            WaitFor(() => Usable().Contains(Id + "/Ripple"));
            Require(Usable().Contains(Id + "/Ripple") && Allow() is { IsChecked: true }, "After the yes the node is there: " + string.Join(", ", Usable()));

            var graph = NodePackSampleTests.Load(File.ReadAllBytes(Path.Combine(sample, Effect)));
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager(), model.GroupAssets, model.NodeDefinitions);
            workspace.InitializeFromSnapshot(graph);
            var view = new GpuWorkspaceView();
            window = new Window { Content = view, Width = 1200, Height = 800, ShowActivated = false };
            view.Open(workspace, graph.Nodes.Single().Id);
            window.Show();
            Dispatcher.UIThread.RunJobs();
            Require(view.Workspace!.TryCompile(out _) && view.Workspace.Diagnostics.Count == 0, "The effect converts in the editor: " + view.Workspace.Status + string.Join(" ", view.Workspace.Diagnostics));
        }
        finally
        {
            window?.Close();
            page?.Close();
            if (hash.Length > 0) model.NodeDefinitions.Trust.Set(Id, hash, false);
            model.DisposeStorageFiles();
            ProjectNodePacks.Use([], null);
        }
    }

    // The page's code is the sample's code, but for spaces and line ends, so what a reader copies is what this test has built.
    private static void Pages(string repository, string source)
    {
        static string Plain(string text) => string.Concat(text.Where(letter => !char.IsWhiteSpace(letter)));
        var code = Plain(File.ReadAllText(Path.Combine(source, "StudioNodes.cs")).TrimStart('\uFEFF'));
        var pack = Plain(File.ReadAllText(Path.Combine(source, NodePackFile.FileName)).TrimStart('\uFEFF'));
        foreach (var page in new[] { "docs/site/node-packs.md", "docs/site/ja/node-packs.md" })
        {
            var text = Plain(File.ReadAllText(Path.Combine(repository, page)));
            Require(text.Contains("```csharp" + code + "```", StringComparison.Ordinal), $"{page} shows the sample's StudioNodes.cs");
            Require(text.Contains("```json" + pack[pack.IndexOf("\"assembly\"", StringComparison.Ordinal)..^1] + "```", StringComparison.Ordinal), $"{page} shows the sample's {NodePackFile.FileName}");
            Require(text.Contains(Plain("`dotnet " + BuildArguments + "`"), StringComparison.Ordinal), $"{page} shows the build command");
            Require(text.Contains($"--trust-pack{Id}=<sha256>", StringComparison.Ordinal), $"{page} shows the command");
        }
    }

    // What the DLL builds has the value that the page promises: the sum of sin(x), sin(2x), sin(3x) and sin(4x), by the GPU interpreter's own operations in Core.
    private static void Values()
    {
        Require(GpuOperatorNames.TryParse(Id + "/Ripple", out var ripple, out var problem), problem ?? Id);
        var kernel = GpuDsl.Compile("@Rotation = sin(@Age);", "update", KernelStage.Update);
        kernel = kernel with { Nodes = [.. kernel.Nodes.Select(node => node.Op == GpuOp.Sin ? node with { Op = ripple } : node)] };
        var made = NodePackFormula.Expand(GpuSamples.CreateEmitter(1) with { Kernels = [kernel] }).Kernels.Single();
        var age = made.Nodes.Single(node => node.Op == GpuOp.ReadAttribute).Id;
        var nodes = made.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        List<GpuNode> order = [];
        void Add(string id)
        {
            if (id == age || order.Any(node => node.Id == id)) return;
            foreach (var input in nodes[id].Inputs) Add(input);
            order.Add(nodes[id]);
        }
        var result = made.Writes.Single(write => write.Attribute == "Rotation").Value;
        Add(result);
        Require(order.Count(node => node.Op == GpuOp.Sin) == 4, "Four waves: " + string.Join(", ", order.Select(node => node.Op)));
        for (var x = -10f; x <= 10f; x += 0.37f)
        {
            var value = NodePackCpuTests.Gpu(order, result, [(age, [x])])[0];
            var expected = Enumerable.Range(1, 4).Sum(wave => Math.Sin(wave * (double)x));
            Require(Math.Abs(value - expected) < 2e-5, $"Ripple({x}) is {value}, not {expected}");
        }
    }

    private static void Use(string nodes, string project)
    {
        GraphNodeDefinition.LoadDirectory(Path.Combine(project, "nodes"), out var warnings);
        Require(warnings.Count == 0, string.Join(Environment.NewLine, warnings));
        var owner = ProjectSettingsFile.Load(Path.Combine(project, "project.lfxsettings")).Owner;
        ProjectNodePacks.Use([nodes], owner);
        var pack = ProjectNodePacks.Found.Single(item => item.Pack?.Id == Id).Pack!;
        ProjectNodePacks.Use([nodes], owner, null, new HashSet<(string, string)> { (Id, pack.Assembly!.Hash) });
    }

    /// <summary>16 GPU particles in a row; each one's height is Ripple over its age and place.</summary>
    // One period of the waves, close enough together to be seen as a line.
    private static GraphSnapshot Create() => new([NodePackSampleTests.Row("Ripple (GPU)", 200, "particleId * 0.032 - 3.2, 0, 0", "0.08",
        "@Position = float3(@Position.x, sin(@Age * 2 + @Position.x) * 0.3, 0);", (GpuOp.Sin, Id + "/Ripple"))], []) { AutoDestroyWhenIdle = false };

    private static void WaitFor(Func<bool> ready)
    {
        var frame = new DispatcherFrame();
        var limit = DateTime.UtcNow.AddSeconds(20);
        DispatcherTimer.Run(() => frame.Continue = !ready() && DateTime.UtcNow < limit, TimeSpan.FromMilliseconds(20));
        Dispatcher.UIThread.PushFrame(frame);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
