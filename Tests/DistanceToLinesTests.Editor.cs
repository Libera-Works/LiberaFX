using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Procedural;

// #467: the lines are drawn in the Inspector of the node.
internal static partial class DistanceToLinesTests
{
    internal static void DrawPictures(string directory) => DrawnInTheEditor(directory);

    private static void DrawnInTheEditor(string? captureDirectory)
    {
        var text = LocalizationService.Shared;
        var original = text.SelectedLanguage;
        if (captureDirectory is not null) // the pictures of the documentation have the default colours
        {
            var appearance = new ThemeSettingsService();
            appearance.Apply(appearance.Current with { ColorScheme = ThemeSettingsService.SmokyQuartz });
        }
        try
        {
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            Edits(captureDirectory is null ? null : Path.Combine(captureDirectory, "draw-lines-en.png"));
            if (captureDirectory is null) return;
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "ja");
            Edits(Path.Combine(captureDirectory, "draw-lines-ja.png"));
        }
        finally { text.SelectedLanguage = original; }
    }

    private static void Edits(string? picture)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        PictureLineStrip[] start =
        [
            new([new(.3f, .05f, .06f), new(.5f, .4f, .045f), new(.4f, .55f, .04f), new(.6f, .95f, 0)]),
            new([new(.5f, .4f, .03f), new(.85f, .6f, 0)])
        ];
        graph.ApplyProceduralRecipe(graph.GetNode(id), new ProceduralRecipe { Operations = [Node(start)], OutputRegister = 1 });
        graph.OpenCardDisplay(graph.GetNode(id), true);
        var node = graph.Nodes.Single(item => item.Definition.Kind.Value == PictureLineSource.Kind);
        graph.SelectNode(node);
        PictureLineStrip[] Now() => ProceduralPixelGraph.ReadOperation(graph.CreateCurrentSnapshot().Nodes.Single(item => item.Id == node.Id)).Strips!;
        var host = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new(graph)) };
        var window = new Window { Content = host, Width = 440, Height = 860, ShowActivated = false };
        void Pump()
        {
            window.UpdateLayout();
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
        window.Show();
        try
        {
            Pump();
            LineStripsCanvas Canvas() => host.GetVisualDescendants().OfType<LineStripsCanvas>().Single();
            T Named<T>(string name) where T : Control => host.GetVisualDescendants().OfType<T>().Single(item => item.Name == name);
            Point At(double x, double y) => Canvas().ToScreen(x, y);
            void Click(string button) { Named<Button>(button).RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); Pump(); }
            void Undo(string what, int strips, int points)
            {
                Require(graph.History.Undo(), what + " is an undo step.");
                Pump();
                Require(Now().Length == strips && Now()[0].Points.Length == points, what + " is one undo step.");
            }

            var first = Canvas();
            if (picture is not null)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(picture)!);
                InProcessInput.Click(first, window, At(.5, .4), Pump);
                using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Width * 2, 600 * 2), new Vector(192, 192));
                bitmap.Render(window);
                bitmap.Save(picture, PngBitmapEncoderOptions.Default);
            }
            InProcessInput.Drag(Canvas(), window, At(.4, .55), At(.3, .7), pump: Pump);
            var moved = Now()[0].Points[2];
            Require(MathF.Abs(moved.X - .3f) < .01f && MathF.Abs(moved.Y - .7f) < .01f && moved.Width == .04f, $"A drag moves the point and keeps its width ({moved}).");
            Require(Named<TextBox>("LineWidth").Text == "0.04", "The numbers are those of the point that was dragged.");
            Require(ReferenceEquals(first, Canvas()), "An edit keeps the control, with its selection and the keyboard.");
            Undo("A drag", 2, 4);
            Require(Now()[0].Points.SequenceEqual(start[0].Points), "Undo gives the old place back.");

            InProcessInput.Drag(Canvas(), window, At(.85, .6), At(.605, .945), pump: Pump);
            Require(Now()[1].Points[1] is { X: .6f, Y: .95f }, "Near a point of another strip, a point holds to it.");
            Undo("The second drag", 2, 4);

            void DoubleClick(double x, double y)
            {
                var place = At(x, y);
                InProcessInput.Click(Canvas(), window, place, Pump);
                InProcessInput.Click(Canvas(), window, place, Pump, clickCount: 2);
            }
            DoubleClick(.4, .225);
            Require(Now()[0].Points is { Length: 5 } and [_, { Width: > .045f and < .06f }, ..], $"A double click on a line adds a point there with the width of the line ({Now()[0].Points.Length} points).");
            Undo("A point in a line", 2, 4);
            DoubleClick(.15, .85);
            Require(Now()[0].Points is { Length: 5 } and [.., { X: < .2f }], "A double click beside the lines lets the selected strip go on.");
            Undo("A strip that goes on", 2, 4);

            InProcessInput.Click(Canvas(), window, At(.4, .55), Pump);
            Click("LineAddStrip");
            Require(Now() is { Length: 3 } added && added[2].Points[0] is { X: .4f, Y: .55f }, "A new strip begins at the selected point.");
            Click("LineRemoveStrip");
            Require(Now().Length == 2, "The new strip can go again.");

            InProcessInput.Click(Canvas(), window, At(.4, .55), Pump);
            Named<ToggleButton>("LineClosed").IsChecked = true;
            Named<ComboBox>("LineSet").SelectedIndex = 2;
            Pump();
            Require(Now()[0] is { Closed: true, Set: 2 }, "Closed and Set belong to the strip.");
            var width = Named<TextBox>("LineWidth");
            foreach (var (typed, stays) in new[] { ("0.2", .2f), ("9", .2f), ("x", .2f) })
            {
                width.Text = typed;
                width.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Enter, Source = width });
                Pump();
                Require(Now()[0].Points[2].Width == stays && width.Text == "0.2", $"'{typed}' as a width gives {stays}.");
            }
            void Delete() => Canvas().RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Delete, Source = Canvas() });
            for (var press = 0; press < 12; ++press) { Delete(); Pump(); }
            Require(Now() is [{ Points.Length: >= 2 }] && graph.Nodes.Any(item => item.Id == node.Id), "Delete removes points and strips, never the last line or the node.");
            Require(!Named<Button>("LineRemoveStrip").IsEnabled, "The last strip stays.");
        }
        finally { window.Close(); }
    }
}
