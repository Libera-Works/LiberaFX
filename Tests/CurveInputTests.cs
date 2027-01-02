using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Tests;

/// <summary>#531: a Curve reads 0 to 1 only. The card and the curve editor say so, say what is outside, and offer to bring the wire there.</summary>
internal static class CurveInputTests
{
    public static void Run(string? folder)
    {
        Ranges();
        Fit();
        Messages();
        View(folder);
    }

    private static string T(string key, params object?[] args) => LocalizationService.Shared.Get("PictureNodes.Curve." + key, args);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static GraphNodeSnapshot Node(string kind, params (string Id, double Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return new(Guid.NewGuid(), definition.Kind, kind, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: values.Length == 0 ? null : [.. values.Select(value => new NodeParameterSnapshot(value.Id, "float", JsonSerializer.SerializeToElement(value.Value)))]);
    }

    private static void Ranges()
    {
        var (sin, noise, uv, two) = (Node("ImageSin"), Node("ImageNoise"), Node("ImageUV"), Node("ImageConstant", ("red", 2), ("green", 2), ("blue", 2), ("alpha", 2)));
        (double, double)? Of(GraphNodeSnapshot node, string? port = "value", params (string Port, GraphNodeSnapshot Source)[] inputs) => PictureValueRange.Of(
            new([.. inputs.Select(input => input.Source).Append(node).DistinctBy(item => item.Id)], [.. inputs.Select(input => new GraphConnectionSnapshot(input.Source.Id, node.Id, input.Port, "value"))]), node.Id, port);
        foreach (var (what, range, expected) in new (string, (double, double)?, (double, double)?)[]
        {
            ("Sin", Of(sin), (-1, 1)), ("Noise", Of(noise), (0, 1)), ("the middle of a Noise cell", Of(noise, "center"), null), ("UV", Of(uv), null), ("Constant", Of(two), (2, 2)),
            ("Invert of Sin", Of(Node("ImageInvert"), "value", ("a", sin)), (0, 2)), ("Abs of Sin", Of(Node("ImageAbs"), "value", ("a", sin)), (0, 1)),
            ("Sin times 2", Of(Node("ImageMultiply"), "value", ("a", sin), ("b", two)), (-2, 2)), ("Sin and 2", Of(Node("ImageAdd"), "value", ("a", sin), ("b", two)), (1, 3)),
            ("2 less Noise", Of(Node("ImageSubtract"), "value", ("a", two), ("b", noise)), (1, 2)), ("UV times 2", Of(Node("ImageMultiply"), "value", ("a", uv), ("b", two)), null),
            ("Clamp of UV", Of(Node("ImageClamp", ("b", -3), ("c", 4)), "value", ("a", uv)), (-3, 4)), ("Clamp of Sin", Of(Node("ImageClamp", ("b", 0), ("c", 4)), "value", ("a", sin)), (0, 1)),
            ("Remap of Sin", Of(Node("ImageRemap", ("inLower", -1), ("inUpper", 1), ("outLower", 10), ("outUpper", 0)), "value", ("a", sin)), (0, 10)),
            ("Remap of UV", Of(Node("ImageRemap"), "value", ("a", uv)), null)
        })
            Require(range == expected, $"{what} gives {range?.ToString() ?? "no range"}, not {expected?.ToString() ?? "no range"}.");
        // It must be the truth: many values of the nodes whose numbers are simple lie in the range.
        for (var step = 0; step <= 100; step++)
        {
            var angle = step * .2;
            Require(Math.Sin(angle) is >= -1 and <= 1 && 1 - Math.Sin(angle) is >= 0 and <= 2 && 10 + (Math.Sin(angle) + 1) / 2 * -10 is >= -1e-9 and <= 10 + 1e-9, "The ranges of Sin, Invert and Remap.");
        }
    }

    private static (GraphWorkspaceViewModel Graph, GraphNodeViewModel Source, GraphNodeViewModel Curve) Picture(string source)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.EnterGraph(graph.CreateNode(new("ProceduralTexture"), 0, 0));
        var (from, curve) = (graph.CreateNode(new(source), 0, 0), graph.CreateNode(new("ImageCurve"), 600, 0));
        Require(graph.TryConnectNodes(from, curve, out var error, targetPortId: "a", sourcePortId: "value"), $"{source} -> Curve: {error}");
        return (graph, from, curve);
    }

    private static void Fit()
    {
        var (graph, sin, curve) = Picture("ImageSin");
        Require(graph.CurveInputRange(curve) == (-1, 1) && graph.CanFitCurveInput(curve), "The Curve knows what Sin gives.");
        var (nodes, wires) = (graph.Nodes.Count, graph.Connections.Count);
        var remap = graph.FitCurveInput(curve);
        Require(remap is not null && graph.Nodes.Count == nodes + 1 && graph.Connections.Count == wires + 1 &&
            graph.Connections.Any(wire => wire.Source == sin && wire.Target == remap && wire.TargetPortId == "a") && graph.Connections.Any(wire => wire.Source == remap && wire.Target == curve && wire.TargetPortId == "a"),
            "A Remap stands in the wire.");
        Require(graph.CurveInputRange(curve) == (0, 1) && !graph.CanFitCurveInput(curve), "Now the wire gives 0 to 1, and there is nothing to offer.");
        Require(graph.History.Undo() && graph.Nodes.Count == nodes && graph.Connections.Count == wires && graph.CanFitCurveInput(graph.GetNode(curve.Id)), "It is one undo step.");
        Require(Picture("ImageNoise") is var noise && !noise.Graph.CanFitCurveInput(noise.Curve), "0 to 1 needs nothing.");
        Require(Picture("ImageUV") is var uv && uv.Graph.CurveInputRange(uv.Curve) is null && !uv.Graph.CanFitCurveInput(uv.Curve), "Nothing is offered when nobody knows the range.");
    }

    private static void Messages()
    {
        var (graph, _, curve) = Picture("ImageSin");
        var keys = JsonSerializer.SerializeToElement(new[] { new { time = 0.0, value = 0.0 }, new { time = 3.5, value = 1.0 } });
        string Error(Action action)
        {
            try { action(); }
            catch (Exception error) when (error is ArgumentException or InvalidDataException) { return error.Message; }
            throw new InvalidOperationException("A key at 3.5 must be refused.");
        }
        Require(Error(() => graph.SetParameter(curve, "curve", keys)).Contains(T("KeyOutside", 3.5), StringComparison.Ordinal), "A key outside is refused with the reason.");
        var level = graph.CreateCurrentSnapshot();
        var wrong = level with { Nodes = [.. level.Nodes.Select(node => node.Id == curve.Id ? node with { Parameters = [new("curve", CurveParameter.Type, keys)] } : node)] };
        Require(Error(() => ProceduralPixelGraph.ReadOperation(wrong.Nodes.Single(node => node.Id == curve.Id))).Contains("lie from 0 to 1, and one is at 3.5", StringComparison.Ordinal), "So does a file.");
        Require(CurveParameter.Why("float", keys) == "" && CurveParameter.Why(CurveParameter.Type, JsonSerializer.SerializeToElement(Array.Empty<object>())) == "", "Another mistake has no such reason.");
    }

    private static void View(string? folder)
    {
        var text = LocalizationService.Shared;
        var original = text.SelectedLanguage;
        try
        {
            foreach (var language in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                var (graph, _, curve) = Picture("ImageSin");
                var pin = curve.VisibleInputPorts.Single();
                // The names of nodes have a language of their own.
                Require(pin.Name == text.GetNodeLabel("Procedural.CurveInput", "") && pin.Hint is { } hint && hint.Contains(text.GetNodeHint("Procedural.CurveInput", "0 to 1")!, StringComparison.Ordinal),
                    $"The hint of the pin says 0 to 1: {pin.Name}, {pin.Hint}");
                var window = new Window { Content = new ParameterEditorHost { DataContext = curve.InlineParameters.Single(row => row.Id == "curve") }, Width = 420, Height = 420, ShowActivated = false };
                window.Show();
                try
                {
                    void Pump() { window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); }
                    T Find<T>(string name) where T : Control => window.GetVisualDescendants().OfType<T>().Single(item => item.Name == name);
                    string Says(string name) => Find<TextBlock>(name).Text ?? "";
                    Pump();
                    var editor = window.GetVisualDescendants().OfType<CurveKeysEditor>().Single();
                    Require(Says("CurveNote") == T("Range.Hold") && editor.Canvas.Outside == CurveOutside.Hold, "The editor says what it reads and what is outside: " + Says("CurveNote"));
                    Require(Says("CurveInput") == T("InputLeaves", "-1.0", "1.0") && Find<Button>("CurveFit").IsVisible, "It says what the wire gives: " + Says("CurveInput"));
                    Save("leaves");
                    graph.SetParameter(curve, "outside", JsonSerializer.SerializeToElement("repeat"));
                    Pump();
                    Require(Says("CurveNote") == T("Range.Repeat") && editor.Canvas.Outside == CurveOutside.Repeat, "It follows the other setting of the card.");
                    Save("repeats");
                    // Somebody types a place outside: it goes to the end, and that is told.
                    var time = editor.GetVisualDescendants().OfType<TextBox>().First();
                    editor.Canvas.SelectedIndex = 1;
                    time.Text = "3";
                    time.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Enter });
                    Pump();
                    Require(Says("CurveNote") == T("KeyOutside", "3.0") && time.Text == "1.0" && editor.Curve.Keys[1].Time == 1, $"3 becomes 1, and the editor says why: {Says("CurveNote")}, {time.Text}.");
                    Save("typed");
                    editor.Canvas.SelectedIndex = 0;
                    Require(Says("CurveNote") == T("Range.Repeat"), "With another key the usual note is back.");
                    Find<Button>("CurveFit").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    Pump();
                    Require(graph.Nodes.Any(node => node.BaseDefinition.Kind.Value == "ImageRemap") && Says("CurveInput") == T("InputFits", "0.0", "1.0") && !Find<Button>("CurveFit").IsVisible, "One click brings the wire to 0 to 1.");

                    void Save(string name)
                    {
                        if (folder is null) return;
                        Directory.CreateDirectory(folder);
                        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
                        bitmap.Render(window);
                        bitmap.Save(Path.Combine(folder, $"curve-input-{name}-{language}.png"), PngBitmapEncoderOptions.Default);
                    }
                }
                finally { window.Close(); }
            }
        }
        finally { text.SelectedLanguage = original; }
        // A curve along a path has no outside.
        var sweep = new CurveKeysEditor(Converter.Gpu.GpuCurveData.DefaultLinear());
        Require(sweep.Outside == CurveOutside.Nothing && sweep.Children.OfType<TextBlock>().First(block => block.Name == "CurveNote").Text == T("Range.Nothing"), "A curve along a path says that nothing is outside.");
    }
}
