using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Assets;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Timeline;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

/// <summary>#628: the bars and buttons of the editor are as tight as those of the F-Curve window. With a folder it only takes pictures.</summary>
internal static partial class EditorSpacingTests
{
    public static void Pictures(string folder)
    {
        Directory.CreateDirectory(folder);
        var text = LocalizationService.Shared;
        var themes = new ThemeSettingsService();
        var (language, nodes, theme) = (text.SelectedLanguage, text.SelectedNodeLanguage, themes.Current);
        try
        {
            foreach (var (scheme, look) in new[] { (ThemeSettingsService.SmokyQuartz, "dark"), (ThemeSettingsService.Moonstone, "light") })
                foreach (var id in new[] { "ja", "en" })
                {
                    themes.Apply(theme with { ColorScheme = scheme });
                    text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                    Places((name, part, height) => Save(part, Path.Combine(folder, $"{name}-{look}-{id}.png"), height));
                }
        }
        finally
        {
            themes.Apply(theme);
            (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodes);
        }
    }

    // Every place of the issue, as it is opened by hand; the height is how much of its top belongs in a picture.
    private static void Places(Action<string, Control, double> show)
    {
        var main = new MainViewModel();
        var window = new MainWindow { Width = 1500, Height = 1000, DataContext = main };
        window.Show();
        try
        {
            Open("CpuFountain");
            var graph = main.RequireGraph();
            graph.EnterLayer(GraphLayer.Effect);
            graph.SelectNode(graph.Nodes.First(node => node.Definition.Kind.Value == "CpuParticle"));
            main.ShowDockPanel("Properties");
            main.ShowDockPanel("Resources");
            Settle(window);
            show("menu", window, 150);
            show("breadcrumbs", View<GraphEditorView>(), 90);
            show("inspector", View<NodePropertiesView>(), 160);
            graph.SetSelection([]);
            Settle(window);
            show("inspector-effect", View<NodePropertiesView>(), 1000);
            graph.SelectNode(graph.Nodes.First(node => node.Definition.Kind.Value == "CpuParticle"));
            Settle(window);
            show("resources", View<ProjectResourcesView>(), 460);
            var resources = main.AssetBrowser.ViewModel.ProjectResources;
            resources.SourceIndex = 1;
            Settle(window);
            show("resources-local", View<ProjectResourcesView>(), 460);
            resources.SourceIndex = 0;
            main.ShowDockPanel("Content");
            Settle(window);
            show("content", View<EngineAssetsWindow>(), 330);
            main.ShowDockPanel("Curves");
            var curve = graph.CreateNode(GraphNodeKind.FloatFCurve, 0, 0);
            graph.SelectNode(curve);
            Settle(window);
            show("curves", View<CurveEditorView>(), 420);
            graph.History.Undo();
            main.ShowDockPanel("Log");

            foreach (var (sample, name, open) in new (string, string, Action<GraphWorkspaceViewModel>)[]
                     {
                         ("ReferenceExplosion", "overview", item => item.ShowRootOverview()),
                         ("ReferenceExplosion", "draw-order", item => item.ShowDrawOrderOverview()),
                         ("ReferenceExplosion", "quality", item => item.ShowQualityLodOverview()),
                         ("FieldParentExplosion", "local-field", item => item.ShowLocalFieldOverview()),
                         ("CpuMeshSurface", "attribute", item => item.EnterLayer(GraphLayer.Attribute)),
                         ("CpuMeshSurface", "topology-empty", item => item.EnterLayer(GraphLayer.Topology))
                     })
            {
                Open(sample);
                var opened = main.RequireGraph();
                opened.ShowRootOverview();
                open(opened);
                Settle(window);
                show(name, View<GraphEditorView>(), 640);
            }
        }
        finally
        {
            foreach (var floating in main.Layout.Windows?.ToArray() ?? []) floating.Host?.Exit();
            window.Close();
            main.DisposeStorageFiles();
        }

        void Open(string sample) => Wait(main.OpenLocalProjectAsync(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", sample + ".lfxproj")));
        T View<T>() where T : Control => (((DockFactory)main.Layout.Factory!).HostWindows.OfType<Window>().Append(window)).SelectMany(host => host.GetVisualDescendants()).OfType<T>()
            .First(view => view.IsEffectivelyVisible && view.Bounds.Width > 50);
    }

    // The whole window is drawn and cut, so that the ground of the window is behind the part.
    private static void Save(Control part, string file, double height)
    {
        var top = (Window)TopLevel.GetTopLevel(part)!;
        var full = new PixelSize((int)top.Bounds.Width, (int)top.Bounds.Height);
        using var bitmap = new RenderTargetBitmap(full);
        bitmap.Render(top);
        var origin = part.TranslatePoint(default, top) ?? default;
        var rect = new PixelRect((int)origin.X, (int)origin.Y, (int)part.Bounds.Width, (int)Math.Min(height, part.Bounds.Height)).Intersect(new PixelRect(full));
        using var cut = new WriteableBitmap(rect.Size, new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Premul);
        using (var target = cut.Lock()) bitmap.CopyPixels(rect, target.Address, target.RowBytes * rect.Height, target.RowBytes);
        cut.Save(file, PngBitmapEncoderOptions.Default);
    }

    private static void Settle(Window window)
    {
        var until = DateTime.UtcNow + TimeSpan.FromMilliseconds(600); // the cards fade in
        while (DateTime.UtcNow < until) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Thread.Sleep(20); }
    }

    private static void Wait(Task task)
    {
        while (!task.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        task.GetAwaiter().GetResult();
    }
}
