using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

// #448 the shape Speeds of the Ease node: its two inputs, its curve on the card, and the same node in CPU and GPU programs. That both
// VMs give the same numbers is in Core/tests/Vm/FormulaReference.txt and in NodePackCpuTests.
internal static class EaseSpeedsTests
{
    public static void Run(string? pictures = null)
    {
        Shape();
        Card(pictures);
        Programs();
        Console.WriteLine("  Ease with speeds: shape, card, CPU and GPU programs");
    }

    private static void Shape()
    {
        const int points = 1001;
        float[] Curve(float start, float end) => CoreEase.Curve(EaseSchema.Speeds, start, end, points)!;
        foreach (var (start, end) in new[] { (0f, 0f), (1f, 1f), (0f, 2.5f), (3f, 0f), (-1f, 4f) })
        {
            var values = Curve(start, end);
            Require(values[0] == 0 && values[^1] == 1, $"speeds {start} and {end}: it goes from 0 to 1");
            Require(Math.Abs((values[1] - values[0]) * (points - 1) - start) < .02 && Math.Abs((values[^1] - values[^2]) * (points - 1) - end) < .02,
                $"speeds {start} and {end}: it starts and ends that fast");
        }
        Require(Curve(1, 1).Select((value, index) => Math.Abs(value - index / (points - 1f))).Max() < 1e-6, "1 and 1 is a straight line");
        // Two movements, the first half as long and twice as far as the second: metres a second at the join.
        var (first, second) = (Curve(0, 1.5f), Curve(1.5f * (2 / .5f) / (1 / 1f), 0));
        Require(Math.Abs((first[^1] - first[^2]) * 2 / .5 - (second[1] - second[0]) * 1 / 1) < 1e-3, "they join without a jerk");
        Require(CoreEase.Curve(EaseSchema.Speeds, float.NaN, 0, 3) is [0, 0, 0] && CoreEase.Curve(9, 0, 0, 3) is [0, .5f, 1], "a speed that is no number gives 0, as in an effect (#581); the other shapes are as they were");
        Require(CoreEase.Curve(30, 0, 0, 3)![2] == 1, "InOutBounce ends at 1");
    }

    private static void Card(string? pictures)
    {
        _ = new LiberaFx.Services.Settings.ThemeSettingsService(); // the colours of the curve
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var ease = graph.CreateNode(new("Ease"), 40, 40);
        var speed = graph.CreateNode(new("Float"), -260, 40);
        string[] Pins() => [.. graph.GetNode(ease.Id).InputPorts.Select(port => port.Id!)];
        void Choose(int type) => graph.SetParameter(graph.GetNode(ease.Id), EaseSchema.TypeParameter, JsonSerializer.SerializeToElement(type));
        Require(Pins() is ["t"], "the other shapes have no speeds");
        var window = new Window { Width = 460, Height = 340, Content = new GraphNodeView { DataContext = graph.GetNode(ease.Id), HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Center } };
        window.Show();
        try
        {
            Choose(EaseSchema.Speeds);
            Require(Pins() is ["t", EaseSchema.StartSpeed, EaseSchema.EndSpeed], "Speeds has two more inputs: " + string.Join(", ", Pins()));
            graph.SetParameter(graph.GetNode(ease.Id), EaseSchema.EndSpeed, JsonSerializer.SerializeToElement(2.0));
            Dispatcher.UIThread.RunJobs();
            var view = window.GetVisualDescendants().OfType<EaseCurveView>().Single();
            Require(view.Values is { } drawn && drawn.SequenceEqual(CoreEase.Curve(EaseSchema.Speeds, 0, 2, drawn.Count)!), "the card shows the curve with its numbers");
            CardGraphTests.Proof(window, "ease-speeds-card.png");
            if (pictures is not null)
            {
                var text = LiberaFx.Services.Settings.LocalizationService.Shared;
                var before = (text.SelectedLanguage, text.SelectedNodeLanguage);
                foreach (var id in new[] { "en", "ja" })
                {
                    text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(language => language.Id == id);
                    Dispatcher.UIThread.RunJobs();
                    Save(window, Path.Combine(pictures, $"ease-speeds-card-{id}.png"));
                }
                (text.SelectedLanguage, text.SelectedNodeLanguage) = before;
            }
            graph.BeginConnection(graph.GetNode(speed.Id));
            graph.CompleteConnection(graph.GetNode(ease.Id), EaseSchema.EndSpeed);
            Require(graph.Connections.Count == 1, "a speed can come from another card");
            Choose(9);
            Require(graph.Connections.Count == 0 && Pins() is ["t"], "another shape has no pin for the wire");
            Require(graph.History.Undo() && graph.Connections.Count == 1 && Pins().Length == 3, "undo brings both back");
        }
        finally { window.Close(); }
    }

    private static void Save(Window window, string file)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        using var bitmap = new Avalonia.Media.Imaging.RenderTargetBitmap(new Avalonia.PixelSize((int)window.Width, (int)window.Height));
        bitmap.Render(window);
        bitmap.Save(file, Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
    }

    private static void Programs()
    {
        // A renderer whose sprites grow by the eased time, on the GPU.
        static byte[] Packet(int type, double end) =>
            Convert.FromBase64String(GpuRenderGraph.Compile(ScalabilityTests.EasedRenderer(GpuRenderGraph.SpriteRendererKind, type, end), new GpuEditorState()).Base64);
        static int Count(byte[] packet, GpuInstructionOpcode opcode) => GpuPacketReader.Instructions(packet).Count(instruction => instruction.Opcode == opcode);
        Require(Count(Packet(EaseSchema.Speeds, 2), GpuInstructionOpcode.EaseSpeeds) == 1, "the GPU runs the shape Speeds by its own instruction");
        Require(Count(Packet(9, 2), GpuInstructionOpcode.EaseSpeeds) == 0 && Count(Packet(9, 2), GpuInstructionOpcode.Ease) == 1, "and the others as before");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Ease with speeds: " + message);
    }
}
