using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

// The Field nodes' settings in the real inspector: labelled choices instead of
// numbers, and settings that do nothing for the current choice disabled.
internal static class FieldInterfaceTests
{
    public static void Run(string directory)
    {
        Directory.CreateDirectory(directory);
        var model = new MainViewModel();
        var workspace = model.RequireGraph();
        Require(workspace.EnterLayer(GraphLayer.Field), "The World Field graph opens.");
        var publish = workspace.CreateNode(new("WorldFieldPublishAttractor"), 40, 40);
        var collect = workspace.CreateNode(new("WorldFieldCollectFields"), 40, 360);
        var graph = new GraphEditorView { DataContext = workspace };
        var inspector = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new(workspace)) };
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,380") };
        layout.Children.Add(graph);
        Grid.SetColumn(inspector, 1);
        layout.Children.Add(inspector);
        var window = new Window { Title = "LIBERA FX Field settings verification", Width = 1280, Height = 900, Content = layout };
        var text = LocalizationService.Shared;
        var previousLanguage = text.SelectedLanguage;
        window.Show();
        try
        {
            workspace.SelectNode(workspace.GetNode(publish.Id));
            Pump();
            ComboBox Combo(string id) => inspector.GetVisualDescendants().OfType<ComboBox>().Single(control =>
                control.DataContext is NodeParameterEditorViewModel parameter && parameter.Id == id);
            NodeParameterEditorViewModel Editor(string id) => inspector.GetVisualDescendants().Select(control => control.DataContext)
                .OfType<NodeParameterEditorViewModel>().First(parameter => parameter.Id == id);
            var push = Combo("forceMode");
            Require(push.ItemsSource!.Cast<GraphEnumValue>().Select(item => item.Name)
                    .SequenceEqual(["Pull in", "Wind", "Swirl"]),
                "Push lists its choices by name.");
            Require(!Editor("extent").IsEnabled && !Editor("direction").IsEnabled && !Editor("duration").IsEnabled && Editor("linger").IsEnabled,
                "With a point that pulls always, Box half size, Direction and Duration are disabled.");
            Capture("field-publish-default-en.png");
            void Choose(string id, int value)
            {
                var combo = Combo(id);
                combo.SelectedItem = combo.ItemsSource!.Cast<GraphEnumValue>().Single(item => item.Value == value);
                Pump();
            }
            Choose("forceMode", 1);
            Choose("coreShape", 1);
            Choose("timeShape", 2);
            int Value(string id) => workspace.GetNode(publish.Id).Parameters!.Single(item => item.Id == id).Value.GetInt32();
            Require(Value("forceMode") == 1 && Value("coreShape") == 1 && Value("timeShape") == 2,
                "Choosing in the visible controls stores the values.");
            Require(Editor("extent").IsEnabled && Editor("direction").IsEnabled && Editor("duration").IsEnabled,
                "A gust (box, along Direction, fade) enables Box half size, Direction and Duration.");
            Require(workspace.History.Undo() && !Editor("duration").IsEnabled && workspace.History.Redo() && Editor("duration").IsEnabled,
                "Undo and redo update the disabled settings.");
            Capture("field-publish-gust-en.png");
            text.SelectedLanguage = text.Languages.Single(language => language.Id == "ja");
            Pump();
            Require(inspector.GetVisualDescendants().OfType<TextBlock>().Any(block => block.Text == "押し方"),
                "The Field settings are labelled in Japanese.");
            Capture("field-publish-gust-ja.png");
            workspace.SelectNode(workspace.GetNode(collect.Id));
            Pump();
            Require(Combo("combine").ItemsSource!.Cast<GraphEnumValue>().Select(item => item.Name)
                    .SequenceEqual(["足す", "最も強いもの", "最も弱いもの"]), "Combine lists its choices by name.");
            Capture("field-collect-ja.png");
        }
        finally
        {
            text.SelectedLanguage = previousLanguage;
            window.Close();
        }

        void Capture(string name)
        {
            window.UpdateLayout();
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)layout.Bounds.Width, (int)layout.Bounds.Height));
            bitmap.Render(layout);
            bitmap.Save(Path.Combine(directory, name), PngBitmapEncoderOptions.Default);
        }
    }

    private static void Pump()
    {
        var frame = new DispatcherFrame();
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(150) };
        timer.Tick += (_, _) => { timer.Stop(); frame.Continue = false; };
        timer.Start();
        Dispatcher.UIThread.PushFrame(frame);
    }

    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
}
