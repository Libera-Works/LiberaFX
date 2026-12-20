using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Services.Mcp;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Windows;

internal static class NodePackTests
{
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
        Window? window = null;
        try
        {
            if (!model.TeamProfiles.Save(null, "Packs " + Guid.NewGuid().ToString("N"), "", folder) || !model.TeamProfiles.SetProjectSettingsFile(model.TeamProfiles.Active.Id, settings))
                throw new InvalidOperationException(model.TeamProfiles.Status);
            static string Formula() => ProjectNodePacks.Usable.Single().Graph;
            if (Formula() != "sin(time)") throw new InvalidOperationException("The project's pack is not used: " + Formula());

            // An effect with the operator in its GPU Particle, open in the GPU graph.
            GraphWorkspaceViewModel Workspace() => new(new UndoRedoManager(), model.GroupAssets, model.NodeDefinitions);
            var source = Workspace();
            var workspace = Workspace();
            using var saved = new MemoryStream();
            source.InitializeFromSnapshot(UnknownNodeTests.WithMissingGpuOperator(out var particle));
            new ProjectFileService().SaveAsync(saved, source).GetAwaiter().GetResult();
            var plain = UnknownNodeTests.WithPlainPulse(System.Text.Encoding.UTF8.GetString(saved.ToArray()));
            workspace.InitializeFromSnapshot(ProjectDocumentReader.LoadAsync(new MemoryStream(System.Text.Encoding.UTF8.GetBytes(plain))).GetAwaiter().GetResult().Graph);
            var view = new GpuWorkspaceView();
            window = new Window { Content = view, Width = 1200, Height = 800, ShowActivated = false };
            view.Open(workspace, particle);
            window.Show();
            var vm = view.Workspace!;
            vm.EnterKernel("update");
            Dispatcher.UIThread.RunJobs();
            bool Marked() => view.GetVisualDescendants().OfType<Border>().Any(item => item.Name == "MissingOperatorPanel");
            Require(!Marked() && vm.Diagnostics.Count == 0 && vm.TryCompile(out _), "The operator is an ordinary node: " + vm.Status + string.Join(" ", vm.Diagnostics));
            var offered = vm.Palette.Single(item => item.FullName == "studio.nodes.fx/Pulse");
            vm.Add(offered.Op, GpuType.Float);
            Dispatcher.UIThread.RunJobs();
            Require(vm.Kernel!.Nodes.Count(node => node.Op == offered.Op) == 2 && !Marked(), "It can be added like another node: " + vm.Status);
            Require(vm.Text.Length == 0, "A kernel with it has no text");

            var refreshed = 0;
            model.ActiveDocument!.Workspace.PreviewRefreshRequested += (_, _) => refreshed++;
            model.NodeDefinitions.Refresh();
            if (refreshed != 0) throw new InvalidOperationException("The preview restarted without a change of a pack.");
            Pack("sin(time * 3)");
            WaitFor(() => refreshed > 0);
            if (refreshed == 0 || Formula() != "sin(time * 3)") throw new InvalidOperationException($"The open preview did not take the changed formula: {refreshed}, {Formula()}");
            Require(vm.TryCompile(out _), "It still compiles: " + vm.Status);
            // A mistake in the formula shows at once where the operator is used, and goes away with it.
            Pack("sine(time)");
            WaitFor(() => vm.Diagnostics.Any(item => item.NodeId == "pulse" && item.Message.Contains("Unknown function 'sine'")));
            Dispatcher.UIThread.RunJobs();
            Require(Marked(), "The mistake is shown on the node: " + string.Join(" ", vm.Diagnostics));
            Pack("sin(time)");
            WaitFor(() => vm.Diagnostics.Count == 0);
            Dispatcher.UIThread.RunJobs();
            Require(!Marked() && vm.Diagnostics.Count == 0, "The repaired operator works again");
            SettingsPage(model, vm, Marked, folder, settings, captureDirectory);
        }
        finally
        {
            window?.Close();
            model.DisposeStorageFiles();
            ProjectNodePacks.Use([], null);
        }
        Console.WriteLine("A changed node pack reaches the open preview.");
    }

    // #324: Settings ▸ Node Packs. One checkbox a pack; the choice is in the project settings file, and everything follows it.
    private static void SettingsPage(MainViewModel model, LiberaFx.ViewModels.Panels.GpuWorkspaceViewModel vm, Func<bool> marked, string folder, string file, string? captureDirectory)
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
            bool Offered() => vm.Palette.Any(item => item.FullName == "studio.nodes.fx/Pulse");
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
            Require(marked() && vm.Kernel!.Nodes.Any(node => node.Id == "pulse") && vm.Diagnostics.Any(item => item.NodeId == "pulse" && item.Message.Contains("switched off")),
                "A node in use stays, marked with the reason: " + string.Join(" ", vm.Diagnostics));
            Require(!Mcp()[0].GetProperty("used").GetBoolean(), "MCP sees the same choice");
            Click("studio.nodes.fx", true);
            Require(Off().Count == 0 && Offered() && !marked() && vm.TryCompile(out _), "Ticked again, the node works again: " + vm.Status);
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
                }
        }
        finally { page.Close(); }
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
