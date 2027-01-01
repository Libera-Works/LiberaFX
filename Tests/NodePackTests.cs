using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Services.Mcp;
using LiberaFx.Views.Windows;

internal static class NodePackTests
{
    private const string Pulse = "studio.nodes.fx.Pulse";

    /// <summary>The open Update graph of a particle on the GPU, with the card of a pack's operator in it.</summary>
    private sealed class Stage(GraphWorkspaceViewModel graph, Guid card)
    {
        private Guid _used = card;
        public string Problem => graph.GetNode(_used).DiagnosticToolTip ?? "";

        public bool Offered(string node) => graph.AvailableNodeDefinitions.SingleOrDefault(item => item.QualifiedName == node) is { } found && graph.CanCreateNode(found.Kind, out _);
        public GraphNodeViewModel Add(string node) => graph.CreateNode(graph.AvailableNodeDefinitions.Single(item => item.QualifiedName == node).Kind);

        /// <summary>Puts <paramref name="node"/> in the place of the card: it takes its wires.</summary>
        public void Use(string node)
        {
            var (before, after) = (graph.GetNode(_used), Add(node));
            var (read, write) = (graph.Connections.Single(edge => edge.Target == before), graph.Connections.First(edge => edge.Source == before));
            Require(graph.TryConnectNodes(read.Source, after, out var error, targetPortId: after.Definition.InputPorts!.Single().Id, sourcePortId: read.SourcePortId) &&
                graph.TryConnectNodes(after, write.Target, out error, targetPortId: write.TargetPortId, sourcePortId: "value", replaceExisting: true), "The wires go to the other card: " + error);
            _used = after.Id;
        }

        public string? Refused()
        {
            try { SpawnableGroupPackage.Compile(graph.Document.CreateSnapshot()); return null; }
            catch (Exception error) when (error is InvalidDataException or GpuValidationException) { return error.Message; }
        }

        public void Works(string what) => Require(!graph.GetNode(_used).HasDiagnostics && Refused() is null, $"{what}: {Problem} {Refused()}");
        public void Says(string part, string what) => Require(graph.GetNode(_used).HasDiagnostics && Problem.Contains(part) && Refused() is not null, $"{what}: {Problem} {Refused()}");
    }

    // #323, U4 (user, 2026-12-20): the author changes an operator and keeps its name. The open editor takes the new formula by itself.
    public static void Run(string? captureDirectory = null)
    {
        var root = Path.Combine(AppDataDirectory.Root, "node-pack-tests", Guid.NewGuid().ToString("N")[..8]);
        var folder = Path.Combine(root, "packs");
        var file = Path.Combine(Directory.CreateDirectory(Path.Combine(folder, "fx")).FullName, NodePackFile.FileName);
        void Pack(string formula) => File.WriteAllText(file, $$"""
            { "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.2.0", "operators": [
              { "id": "Pulse", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "graph": "{{formula}}" }] }
            """);
        Pack("sin(time)");
        var settings = Path.Combine(root, "packs.lfxsettings");
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { Owner = "studio" });
        var model = new MainViewModel();
        try
        {
            if (!model.TeamProfiles.Save(null, "Packs " + Guid.NewGuid().ToString("N"), "", folder) || !model.TeamProfiles.SetProjectSettingsFile(model.TeamProfiles.Active.Id, settings))
                throw new InvalidOperationException(model.TeamProfiles.Status);
            static string Formula() => ProjectNodePacks.Usable.Single().Graph;
            if (Formula() != "sin(time)") throw new InvalidOperationException("The project's pack is not used: " + Formula());

            // An effect with the operator in Update of a particle that runs on the GPU, open in the editor.
            var effect = Path.Combine(root, "pulse.lfxproj");
            File.WriteAllBytes(effect, UnknownNodeTests.WithPackNode());
            var opening = model.OpenLocalProjectAsync(effect);
            while (!opening.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
            var workspace = opening.GetAwaiter().GetResult().Workspace;
            foreach (var name in new[] { "Pulse (GPU)", "Update" }) Require(workspace.EnterGraph(workspace.Nodes.Single(node => node.Name == name)), "Open " + name);
            var stage = new Stage(workspace, workspace.Nodes.Single(node => node.Definition.QualifiedName == Pulse).Id);
            stage.Works("The operator is an ordinary node");
            Require(stage.Offered(Pulse), "It is offered like another node");
            stage.Add(Pulse);
            stage.Works("It can be added like another node");
            workspace.History.Undo();

            var refreshed = 0;
            workspace.PreviewRefreshRequested += (_, _) => refreshed++;
            model.NodeDefinitions.Refresh();
            if (refreshed != 0) throw new InvalidOperationException("The preview restarted without a change of a pack.");
            Pack("sin(time * 3)");
            WaitFor(() => refreshed > 0);
            if (refreshed == 0 || Formula() != "sin(time * 3)") throw new InvalidOperationException($"The open preview did not take the changed formula: {refreshed}, {Formula()}");
            stage.Works("It still compiles");
            // A mistake in the formula shows at once where the operator is used, and goes away with it.
            Pack("sine(time)");
            WaitFor(() => stage.Problem.Contains("sine"));
            stage.Says("sine", "The mistake is shown on the node");
            Pack("sin(time)");
            WaitFor(() => stage.Problem.Length == 0);
            stage.Works("The repaired operator works again");
            SettingsPage(model, stage, folder, settings, captureDirectory);
            DllPage(model, stage, folder, settings, captureDirectory);
        }
        finally
        {
            model.DisposeStorageFiles();
            ProjectNodePacks.Use([], null);
        }
        TrustStore(root);
        Console.WriteLine("A changed node pack reaches the open preview.");
    }

    // #324: Settings ▸ Node Packs. One checkbox a pack; the choice is in the project settings file, and everything follows it.
    private static void SettingsPage(MainViewModel model, Stage stage, string folder, string file, string? captureDirectory)
    {
        var page = new SettingsWindow { DataContext = model };
        page.Show();
        try
        {
            T Find<T>(string name) where T : Control => page.FindControl<T>(name) ?? throw new InvalidOperationException(name);
            Find<TabControl>("SettingsTabs").SelectedItem = Find<TabItem>("NodePacksTab");
            Dispatcher.UIThread.RunJobs();
            CheckBox[] Boxes() => [.. Find<StackPanel>("NodePackRows").GetVisualDescendants().OfType<CheckBox>()];
            void Click(string pack, bool used)
            {
                var box = Boxes().Single(item => Equals(item.Content, pack));
                box.IsChecked = used;
                box.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Dispatcher.UIThread.RunJobs();
            }
            bool Offered() => stage.Offered(Pulse);
            IReadOnlyList<string> Off() => ProjectSettingsFile.Load(file).NodePacksOff ?? [];
            JsonElement Mcp(string? pack = null, bool? use = null)
            {
                var call = SharedPointMcpTools.SettingsFile(model, nodePack: pack, useNodePack: use);
                WaitFor(() => call.IsCompleted);
                return JsonDocument.Parse(call.GetAwaiter().GetResult()).RootElement.GetProperty("nodePacks");
            }

            Require(Boxes() is [{ IsChecked: true, Content: "studio.nodes.fx" }] && Offered() && Off().Count == 0, "A pack in the folder is used without a choice");
            Require(!Find<TextBox>("NodePacksOwner").IsEnabled, "The owner stays while a pack has its name");
            Require(!model.TeamProfiles.SaveOwner(model.TeamProfiles.Active.Id, "other") && model.TeamProfiles.Status.Contains("studio.nodes.fx"), "A pack keeps the owner: " + model.TeamProfiles.Status);

            Click("studio.nodes.fx", false);
            Require(Off().SequenceEqual(["studio.nodes.fx"]) && Boxes().Single().IsChecked == false, "The choice is saved in the project's file: " + model.TeamProfiles.Status);
            Require(!Offered(), "Its nodes are not offered");
            stage.Says("studio.nodes.fx", "A node in use stays, marked with the pack");
            Require(stage.Refused()?.Contains("switched off") == true, "It does not compile: " + stage.Refused());
            Require(!Mcp()[0].GetProperty("used").GetBoolean(), "MCP sees the same choice");
            Click("studio.nodes.fx", true);
            Require(Off().Count == 0 && Offered(), "Ticked again, it is offered again");
            stage.Works("Ticked again, the node works again");
            Require(!Mcp("studio.nodes.fx", false)[0].GetProperty("used").GetBoolean() && Boxes().Single().IsChecked == false && !Offered(), "The page follows a choice made through MCP");
            Require(Mcp("studio.nodes.fx", true)[0].GetProperty("used").GetBoolean() && Offered(), "MCP uses it again");
            try { Mcp("studio.nodes.none", false); throw new InvalidOperationException("MCP must refuse a pack that is not in the folder."); }
            catch (ModelContextProtocol.McpException) { }

            // New packs show by themselves: one that can be used, and one that is refused with its reason.
            void Add(string name, string text) => File.WriteAllText(Path.Combine(Directory.CreateDirectory(Path.Combine(folder, name)).FullName, NodePackFile.FileName), text);
            Add("sky", """
                { "schemaVersion": 1, "id": "studio.nodes.sky", "version": "0.3.0", "comment": "Clouds and stars", "operators": [
                  { "id": "Twinkle", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "graph": "abs(sin(time * 7))" },
                  { "id": "Drift", "typePolicy": "FloatBroadcast", "inputs": [{ "id": "a", "type": "Float" }, { "id": "b", "type": "Float" }], "graph": "a + b * 0.25" }] }
                """);
            Add("water", """{ "schemaVersion": 1, "id": "other.nodes.water", "version": "1.0.0", "operators": [] }""");
            WaitFor(() => ProjectNodePacks.Found.Count == 3 && Boxes().Length == 2);
            Dispatcher.UIThread.RunJobs();
            Require(Boxes().All(box => box.IsChecked == true), "A new pack in the folder is ticked");
            Click("studio.nodes.sky", false);
            string[] Shown() => [.. Find<StackPanel>("NodePackRows").GetVisualDescendants().OfType<TextBlock>().Select(item => item.Text ?? "")];
            Require(Shown().Any(text => text.Contains("other.nodes.water")) && Shown().Any(text => text.Contains("Twinkle, Drift")) && Shown().Contains("Clouds and stars"),
                "The page lists the nodes, and why a pack is refused: " + string.Join(" | ", Shown()));
            // #327: a shader function with a mistake is told on its pack's card; the pack stays in use.
            Directory.CreateDirectory(Path.Combine(folder, "wave", "shaders"));
            File.WriteAllText(Path.Combine(folder, "wave", "shaders", "wave.lsl"), "// A wave\nfloat StudioWave(float t)\n{\n    return missing * t;\n}\n");
            Add("wave", """{ "schemaVersion": 1, "id": "studio.nodes.wave", "version": "1.0.0", "operators": [{ "id": "Wave", "typePolicy": "FloatUnary", "lsl": "StudioWave", "inputs": [{ "id": "t", "type": "Float" }] }] }""");
            WaitFor(() => ProjectNodePacks.Found.Any(item => item.Pack?.Id == "studio.nodes.wave") && Boxes().Length == 3);
            Dispatcher.UIThread.RunJobs();
            var data = Path.Combine(folder, "..");
            ShaderCheckCompilerTests.Page(page, data, (key, values) => model.Localization.Get(key, values!), WaitFor, model.Localization.Get("NodePacks.Shader.Error", "StudioWave", "shaders/wave.lsl", 4, "").TrimEnd());
            Require(Boxes().Single(box => Equals(box.Content, "studio.nodes.wave")).IsChecked == true, "A pack with a mistake in a function stays in use");
            if (captureDirectory is not null)
                foreach (var language in new[] { "en", "ja" })
                {
                    model.Localization.SelectedLanguage = model.Localization.Languages.Single(item => item.Id.StartsWith(language));
                    page.Close();
                    page = new SettingsWindow { DataContext = model };
                    page.Show();
                    Find<TabControl>("SettingsTabs").SelectedItem = Find<TabItem>("NodePacksTab");
                    page.UpdateLayout();
                    Dispatcher.UIThread.RunJobs();
                    Directory.CreateDirectory(captureDirectory);
                    using var bitmap = new RenderTargetBitmap(new PixelSize((int)page.Bounds.Width, (int)page.Bounds.Height));
                    bitmap.Render(page);
                    bitmap.Save(Path.Combine(captureDirectory, $"settings-node-packs-{language}.png"), PngBitmapEncoderOptions.Default);
                    ShaderCheckCompilerTests.Pictures(page, data, captureDirectory, language, WaitFor);
                }
        }
        finally { page.Close(); }
    }

    // The list of allowed DLLs: several contents of one pack, and nothing is lost when the file cannot be read or two editors save.
    private static void TrustStore(string root)
    {
        var path = Path.Combine(root, "trust", "node-pack-dlls.json");
        string a = new('a', 64), b = new('b', 64);
        const string id = "studio.nodes.fx";
        LiberaFx.Services.Extensions.NodePackTrustStore store = new(path), other = new(path);
        bool Has(params (string, string)[] expected) => store.Read().SetEquals(expected);
        Require(Has(), "Nothing is allowed at first");
        store.Set(id, a, true);
        other.Set(id, b, true);
        store.Set("studio.nodes.sky", a, true);
        Require(Has((id, a), (id, b), ("studio.nodes.sky", a)), "Allowing one content keeps the others");
        store.Set(id, a, false);
        Require(Has((id, b), ("studio.nodes.sky", a)), "Taking one back keeps the others");
        var kept = File.ReadAllText(path);
        bool Stops()
        {
            try { store.Set(id, a, true); return false; }
            catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException) { return true; }
        }
        // Linux does not lock files; there the wrong contents below are the test.
        if (OperatingSystem.IsWindows())
        {
            using (new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.None)) Require(Stops() && Has(), "A file that cannot be read now allows nothing, and is not written");
            Require(File.ReadAllText(path) == kept, "The list is as before");
        }
        foreach (var wrong in new[] { "", "{", "[]", "{ \"schemaVersion\": 2, \"packs\": {} }", $"{{ \"schemaVersion\": 1, \"packs\": {{ \"{id}\": [\"x\"] }} }}", $"{{ \"schemaVersion\": 1, \"packs\": {{ \"{id}\": null }} }}" })
        {
            File.WriteAllText(path, wrong);
            Require(Stops() && Has() && File.ReadAllText(path) == wrong, "Not a list, so nothing is allowed and nothing written over: " + wrong);
        }
        File.WriteAllText(path, kept);
        Parallel.For(0, 40, index => { try { new LiberaFx.Services.Extensions.NodePackTrustStore(path).Set(id, index.ToString("x64"), true); } catch (Exception error) when (error is IOException or UnauthorizedAccessException) { } });
        Require(store.Read().Contains((id, b)) && Directory.GetFiles(Path.GetDirectoryName(path)!).Length == 1, "Saving at the same time leaves a whole list and no other file");
    }

    // #325: the DLL of a pack runs only after a yes to a question that shows the file, and no longer when the file changes.
    private static void DllPage(MainViewModel model, Stage stage, string folder, string settings, string? captureDirectory)
    {
        const string id = "studio.nodes.code", runs = "liberafx.test.pack.runs";
        static int Runs() => AppContext.GetData(runs) as int? ?? 0;
        AppContext.SetData("liberafx.test.pack.mistake", "pulse"); // the test DLL then makes the operator Pulse
        var page = new SettingsWindow { DataContext = model };
        page.Show();
        try
        {
            page.FindControl<TabControl>("SettingsTabs")!.SelectedItem = page.FindControl<TabItem>("NodePacksTab");
            var directory = Directory.CreateDirectory(Path.Combine(folder, "code")).FullName;
            var dll = Path.Combine(directory, "StudioTestNodes.dll");
            File.Copy(Path.Combine(AppContext.BaseDirectory, "TestPack", "StudioTestNodes.dll"), dll);
            File.WriteAllText(Path.Combine(directory, NodePackFile.FileName), """
                { "schemaVersion": 1, "id": "studio.nodes.code", "version": "2.0.0", "comment": "Made in C#", "assembly": "StudioTestNodes.dll", "operators": [
                  { "id": "Pulse", "displayName": "Code Pulse", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "handler": true, "renderNodes": ["Studio.CodePulse"] }] }
                """);
            NodePackCpuTests.Definition(folder, "CodePulse", "Float", 1, gpu: "gpuUpdate"); // a node of a DLL has a definition file
            NodePackFile? Found() => ProjectNodePacks.Found.Select(item => item.Pack).SingleOrDefault(pack => pack?.Id == id);
            CheckBox? Allow() => page.FindControl<StackPanel>("NodePackRows")!.GetVisualDescendants().OfType<CheckBox>().SingleOrDefault(box => box.Tag is NodePackFile { Id: id });
            bool Offered() => stage.Offered("Studio.CodePulse");
            string Shown() => string.Join(" | ", page.FindControl<StackPanel>("NodePackRows")!.GetVisualDescendants().OfType<TextBlock>().Select(item => item.Text));
            JsonElement Mcp()
            {
                var call = SharedPointMcpTools.SettingsFile(model);
                WaitFor(() => call.IsCompleted);
                return JsonDocument.Parse(call.GetAwaiter().GetResult()).RootElement.GetProperty("nodePacks").EnumerateArray().Single(item => item.TryGetProperty("id", out var name) && name.GetString() == id).GetProperty("dll");
            }
            void Capture(Window window, string name)
            {
                if (captureDirectory is null) return;
                window.UpdateLayout();
                Dispatcher.UIThread.RunJobs();
                using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
                bitmap.Render(window);
                bitmap.Save(Path.Combine(Directory.CreateDirectory(captureDirectory).FullName, name + ".png"), PngBitmapEncoderOptions.Default);
            }
            string? questionPicture = null;
            // Ticks the box and answers the question.
            void Answer(string button)
            {
                var box = Allow()!;
                box.IsChecked = true;
                box.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                WaitFor(() => page.OwnedWindows.Count > 0);
                var question = page.OwnedWindows.Single();
                var text = string.Join(" ", question.GetVisualDescendants().OfType<TextBlock>().Select(item => item.Text));
                Require(text.Contains(Found()!.Assembly!.Hash) && text.Contains(dll) && text.Contains(id), "The question shows what is allowed: " + text);
                Require(Allow()!.IsChecked == false && Runs() == 0, "Nothing is allowed while it is open");
                if (questionPicture is not null) Capture(question, questionPicture);
                question.GetVisualDescendants().OfType<Button>().Single(item => item.Name == button).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                WaitFor(() => page.OwnedWindows.Count == 0);
                Dispatcher.UIThread.RunJobs();
            }

            WaitFor(() => Allow() is not null);
            Require(Allow() is { IsChecked: false } && !Offered() && Shown().Contains("Code Pulse"), "A new DLL is not allowed, and the page says what waits for it: " + Shown());
            Require(!Mcp().GetProperty("allowed").GetBoolean() && Runs() == 0, "MCP sees it and cannot allow it");
            foreach (var language in captureDirectory is null ? [] : new[] { "en", "ja" })
            {
                model.Localization.SelectedLanguage = model.Localization.Languages.Single(item => item.Id.StartsWith(language));
                page.Close();
                page = new SettingsWindow { DataContext = model };
                page.Show();
                page.FindControl<TabControl>("SettingsTabs")!.SelectedItem = page.FindControl<TabItem>("NodePacksTab");
                Dispatcher.UIThread.RunJobs();
                Capture(page, "settings-node-pack-dll-" + language);
                questionPicture = "node-pack-dll-question-" + language;
                Answer("NodePackDllCancel");
            }
            questionPicture = null;
            // The list of permissions is damaged: the yes is not saved, and the page says so.
            var list = Path.Combine(AppDataDirectory.Root, "LiberaFx", "node-pack-dlls.json");
            Directory.CreateDirectory(Path.GetDirectoryName(list)!);
            var before = File.Exists(list) ? File.ReadAllText(list) : null;
            File.WriteAllText(list, "{");
            try
            {
                Answer("NodePackDllAllow");
                WaitFor(() => Shown().Contains("node-pack-dlls.json"));
                Require(Allow() is { IsChecked: false } && !Offered() && Runs() == 0 && File.ReadAllText(list) == "{" && Shown().Contains("node-pack-dlls.json"), "A yes that cannot be saved allows nothing, and the page says it: " + Shown());
            }
            finally
            {
                if (before is null) File.Delete(list);
                else File.WriteAllText(list, before);
            }
            Answer("NodePackDllCancel");
            Require(Allow() is { IsChecked: false } && !Offered() && Runs() == 0, "A no changes nothing");
            Answer("NodePackDllAllow");
            Require(Allow() is { IsChecked: true } && Offered() && Runs() == 1 && Mcp().GetProperty("allowed").GetBoolean(), "A yes takes effect at once: " + Shown());
            Require(!File.ReadAllText(settings).Contains("code", StringComparison.OrdinalIgnoreCase) && model.NodeDefinitions.Trust.Read().Single().Pack == id, "The permission is the user's, and not in the project");
            stage.Use("Studio.CodePulse");
            Require(stage.Refused() is null, "The node of the DLL is converted: " + stage.Refused());

            // A rebuilt DLL: the editor notices it by itself, and asks again.
            File.AppendAllText(dll, " ");
            WaitFor(() => Allow()?.IsChecked == false);
            Require(!Offered() && stage.Refused()?.Contains("not trusted") == true, "Another content is not allowed: " + stage.Refused());
            Require(Shown().Contains(model.Localization.Get("NodePacks.Dll.Changed")), "The page says why: " + Shown());
            // Allowed too, as for another project with that version: the first one keeps its permission. Then the user takes back the one that is shown.
            var second = Found()!.Assembly!.Hash;
            model.NodeDefinitions.Trust.Set(id, second, true);
            File.Copy(Path.Combine(AppContext.BaseDirectory, "TestPack", "StudioTestNodes.dll"), dll, true);
            WaitFor(() => Allow()?.IsChecked == true);
            Require(Offered(), "The allowed content is still allowed");
            var used = Allow()!;
            used.IsChecked = false;
            used.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            WaitFor(() => Allow()?.IsChecked == false);
            Require(!Offered() && model.NodeDefinitions.Trust.Read().SetEquals([(id, second)]) && page.OwnedWindows.Count == 0, "Taken back without a question, and only the one that is shown");
            Require(Shown().Contains(model.Localization.Get("NodePacks.Dll.Changed")), "Another version is still allowed, and the page says so: " + Shown());
            model.NodeDefinitions.Trust.Set(id, second, false);
        }
        finally
        {
            page.Close();
            AppContext.SetData("liberafx.test.pack.mistake", null);
        }
    }

    // The catalog waits with a timer, which needs the message loop.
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
