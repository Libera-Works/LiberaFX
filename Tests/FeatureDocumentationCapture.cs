using LiberaFx.Services.Assets;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.VisualTree;
using Dock.Model.Core;
using LiberaFx.Extensions.Abstractions;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

/// <summary>
/// Documentation pictures of single features, which their own tests draw (lines, shapes, a text as curves, a formula), the
/// revision history of a small Git repository, and the two pictures of the README with the sample Fireworks (English only).
/// </summary>
internal static class FeatureDocumentationCapture
{
    // What a test draws, the name that the pages use, and how much of its height is not empty.
    private static readonly (string Drawn, string Page, int Height)[] Names =
    [
        ("draw-lines", "draw-lines", 1180), ("emit-from-shape-ball-inside", "emit-from-shape", 222),
        ("emit-from-shape-leaf-surface", "emit-from-shape-reason", 256), ("shape-cards", "point-set-shape-cards", 356),
        ("text-curves", "text-curves", 720), ("formula-field", "formula-field", 460)
    ];

    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = ThemeSettingsService.SmokyQuartz });
        var drawn = Path.Combine(AppDataDirectory.Root, "drawn");
        DistanceToLinesTests.DrawPictures(drawn);
        LiberaFx.Tests.EmitShapeTests.Capture(drawn);
        LiberaFx.Tests.ShapeCardTests.Capture(drawn);
        LiberaFx.Tests.TextPointTests.Capture(drawn);
        LiberaFx.Tests.FormulaPictures.Documentation(drawn);
        foreach (var (from, to, height) in Names)
            foreach (var language in new[] { "en", "ja" })
                DocumentationPicture.Upper(Path.Combine(drawn, $"{from}-{language}.png"), Path.Combine(directory, $"{to}-{language}.png"), height);

        var text = LocalizationService.Shared;
        var original = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var language in new[] { "ja", "en" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == language);
                RevisionHistory(language, Path.Combine(directory, $"revision-history-{language}.png"));
            }
            Readme(directory); // in English, the last language of the loop
        }
        finally { (text.SelectedLanguage, text.SelectedNodeLanguage) = original; }
    }

    /// <summary>Two saved revisions of a small effect in a Git repository of its own, and what differs between them.</summary>
    private static void RevisionHistory(string language, string file)
    {
        // The bundled Git plugin runs only after it was trusted and the editor started again.
        var first = new MainViewModel();
        first.Extensions.SetEnabled("liberafx.git", true, explicitlyTrusted: true);
        first.DisposeStorageFiles();
        var root = Path.Combine(AppDataDirectory.Root, "Effects-" + language);
        Directory.CreateDirectory(root);
        var project = Path.Combine(root, "DriftHome.lfxproj");
        Git("init", "--initial-branch=main");
        var graph = new GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        graph.InitializeFromSnapshot(BundledSamples.Open("CpuDriftHome"));
        Commit("First version");
        graph.EnterLayer(GraphLayer.Effect);
        graph.RenameNode(graph.Nodes.First(node => GraphLayers.IsParticle(node.Definition.Kind)), "Slow drift");
        graph.CreateNode(new("InputSignal"), 60, -160);
        Commit("Slow drift");

        var main = new MainViewModel { SelectedColorScheme = ThemeSettingsService.SmokyQuartz };
        var view = new RevisionHistoryWindow(main, project);
        var window = new Window { Content = view, Width = 1100, Height = 640 };
        window.Show();
        try
        {
            view.GetVisualDescendants().OfType<Expander>().Single().IsExpanded = false;
            Press("Vcs.History");
            ComboBox Choice(string name) => view.GetVisualDescendants().OfType<ComboBox>().Single(item => AutomationProperties.GetName(item) == LocalizationService.Shared.Get(name));
            DocumentationPicture.WaitFor(window, () => Choice("Vcs.After").ItemCount == 3, "the revisions");
            Choice("Vcs.Before").SelectedIndex = 1;
            Choice("Vcs.After").SelectedIndex = 1;
            Press("Vcs.Compare");
            DocumentationPicture.WaitFor(window, () => view.GetVisualDescendants().OfType<TextBlock>().Any(item => item.Text == LocalizationService.Shared.Get("Vcs.Legend")), "the comparison");
            Save(window, file);
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
        }

        void Press(string name) => Invoke(view.GetVisualDescendants().OfType<Button>().Single(item => AutomationProperties.GetName(item) == LocalizationService.Shared.Get(name)));

        void Commit(string message)
        {
            using (var stream = File.Create(project)) new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            Git("add", "--all");
            Git("commit", "-m", message);
        }

        void Git(params string[] arguments)
        {
            var start = new ProcessStartInfo("git") { WorkingDirectory = root, UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
            foreach (var value in new[] { "-c", "user.name=LiberaFX", "-c", "user.email=example@example.invalid", "-c", "commit.gpgsign=false",
                         "-c", "core.autocrlf=false", "-c", "core.hooksPath=" + Path.Combine(root, "none") }.Concat(arguments))
                start.ArgumentList.Add(value);
            start.Environment["GIT_AUTHOR_DATE"] = start.Environment["GIT_COMMITTER_DATE"] = "2026-01-01T12:00:00Z";
            using var process = Process.Start(start)!;
            process.StandardOutput.ReadToEnd();
            var error = process.StandardError.ReadToEnd();
            process.WaitForExit();
            if (process.ExitCode != 0) throw new InvalidOperationException("Git: " + error);
        }
    }

    /// <summary>Fireworks in the whole window, and beside it the AI Chat with an example conversation that is played back here; no model is asked.</summary>
    private static void Readme(string directory)
    {
        var free = new TcpListener(IPAddress.Loopback, 0);
        free.Start();
        var host = new McpHost(((IPEndPoint)free.LocalEndpoint).Port);
        free.Stop();
        var main = new MainViewModel(host.AccessToken, mcpEndpoint: host.ActualEndpoint) { SelectedColorScheme = ThemeSettingsService.SmokyQuartz };
        var conversation = new ExampleConversation();
        main.Extensions.RegisterBuiltIn(conversation);
        var window = new MainWindow { Width = 1760, Height = 800, DataContext = main };
        window.Show();
        try
        {
            var open = main.OpenLocalProjectAsync(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "Fireworks.lfxproj"));
            DocumentationPicture.WaitFor(window, () => open.IsCompleted, "the sample Fireworks");
            var graph = main.RequireGraph();
            graph.EnterLayer(GraphLayer.Effect);
            graph.SelectNode(Named("Launch"));
            // The graph has the room of the Timeline and the F-Curve, which have nothing to show here.
            var factory = (DockFactory)main.Layout.Factory!;
            foreach (var id in new[] { "Timeline", "Curves" }) factory.CloseDockable(factory.Tools.Single(item => item.Id == id));
            Frame();
            Save(window, Path.Combine(directory, "readme-fireworks-en.png"));

            // Beside the graph, in the place of the Inspector.
            var panel = factory.Tools.Single(item => item.Id == "Chat");
            factory.AddDockable((IDock)factory.Tools.Single(item => item.Id == "Properties").Owner!, panel);
            factory.SetActiveDockable(panel);
            foreach (var id in new[] { "Resources", "History", "EngineConnection" }) factory.CloseDockable(factory.Tools.Single(item => item.Id == id));
            var start = host.StartAsync(main.ActiveGraphProvider);
            DocumentationPicture.WaitFor(window, () => start.IsCompleted, "the MCP server");
            start.GetAwaiter().GetResult();
            DocumentationPicture.Ready(window);
            var chat = window.GetVisualDescendants().OfType<ChatWindow>().Single(item => item.IsEffectivelyVisible);
            conversation.Replies.Enqueue($"{Link("Split the cue")} is a Sequence. Its first output spawns {Link("Launch")} at once. Its second goes through " +
                $"{Link("Wait 0.7 seconds")}, a Delay, and spawns Launch once more.\n\nWhen a Launch ends, its Destroy output spawns {Link("Burst")} where the rocket was.");
            conversation.Replies.Enqueue($"Set Output count of {Link("Split the cue")} to 3. Wire the new output into a second Delay with 1.4 seconds, and that Delay into the Spawn input of {Link("Launch")}.");
            Field<ComboBox>(chat, "_adapters").SelectedIndex = 1; // after the one that comes with the editor
            Field<CheckBox>(chat, "_share").IsChecked = true;
            DocumentationPicture.Pump(window);
            Invoke(Field<Button>(chat, "_connect"));
            var input = Field<TextBox>(chat, "_input");
            foreach (var question in new[] { "Why do the two rockets start one after the other?", "How do I add a third rocket?" })
            {
                DocumentationPicture.WaitFor(window, () => input.IsEnabled, "the AI Chat");
                input.Text = question;
                DocumentationPicture.Pump(window);
                Invoke(Field<Button>(chat, "_send"));
            }
            DocumentationPicture.WaitFor(window, () => conversation.Replies.Count == 0 && input.IsEnabled, "the answers");
            Frame();
            Save(window, Path.Combine(directory, "readme-chat-en.png"));

            GraphNodeViewModel Named(string name) => graph.Nodes.Single(node => node.Name == name);
            string Link(string name) => $"[{name}](liberafx-node:{Named(name).Id:D})";
            void Frame()
            {
                DocumentationPicture.Ready(window);
                var editor = window.GetVisualDescendants().OfType<GraphEditorView>().First(view => view.IsEffectivelyVisible);
                editor.FrameAll();
                DocumentationPicture.Pump(window);
                // Without the comment at the end, which would make the cards too small to read.
                typeof(GraphEditorView).GetMethod("FrameNodes", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!
                    .Invoke(editor, [graph.Nodes.Where(node => node.Definition.Kind != GraphNodeKind.Comment).ToArray(), double.MaxValue]);
            }
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
            Task.Run(host.StopAsync).GetAwaiter().GetResult();
        }
    }

    private sealed class ExampleConversation : IChatAdapter
    {
        public Queue<string> Replies { get; } = new();
        public string Id => "documentation.example";
        public string Name => "Example";
        public string Destination => "Recorded conversation";
        public string PrivacyNotice => "Nothing is sent.";
        public Task<ChatReply> SendAsync(ChatRequest request, CancellationToken cancellation) => Task.FromResult(new ChatReply(Replies.Dequeue(), []));
    }

    private static T Field<T>(object owner, string name) =>
        (T)owner.GetType().GetField(name, System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!.GetValue(owner)!;

    private static void Invoke(Button button) => new ButtonAutomationPeer(button).GetProvider<IInvokeProvider>()!.Invoke();

    private static void Save(Window window, string file)
    {
        DocumentationPicture.Ready(window);
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
        bitmap.Render(window);
        bitmap.Save(file, PngBitmapEncoderOptions.Default);
    }
}
