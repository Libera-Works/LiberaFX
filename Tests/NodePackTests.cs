using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Gpu;

internal static class NodePackTests
{
    // #323, U4 (user, 2026-12-20): the author changes an operator and keeps its name. The open editor takes the new formula by itself.
    public static void Run()
    {
        var root = Path.Combine(AppDataDirectory.Root, "node-pack-tests");
        var folder = Path.Combine(root, "packs");
        var file = Path.Combine(Directory.CreateDirectory(Path.Combine(folder, "fx")).FullName, NodePackFile.FileName);
        void Pack(string formula) => File.WriteAllText(file, $$"""
            { "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.2.0", "operators": [
              { "id": "Pulse", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "graph": "{{formula}}" }] }
            """);
        Pack("sin(time)");
        var settings = Path.Combine(root, "packs.lfxsettings");
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { Owner = "studio", NodePacks = [new("studio.nodes.fx", "1.2.0")] });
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
        }
        finally
        {
            window?.Close();
            model.DisposeStorageFiles();
            ProjectNodePacks.Use([], null, null);
        }
        Console.WriteLine("A changed node pack reaches the open preview.");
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
