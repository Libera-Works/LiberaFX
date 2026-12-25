using System.Diagnostics;
using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

namespace LiberaFx.Tests;

// #391 (docs/design/target-renderers.md §9): the lists, the Problems panel, the log, the export, MCP and the command line. Part of --not-drawn.
internal static class NotDrawnEverywhereTests
{
    private const string Compatibility = "Godot/compatibility", BuiltIn = "Unity/builtin";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Not drawn, everywhere: " + message);
    }

    private static GraphNodeDefinition Definition(string typeName) => GraphNodeDefinition.All.Single(item => item.TypeName == typeName);

    private static GraphNodeSnapshot Node(string typeName, string? name = null, GraphSnapshot? child = null)
    {
        var definition = Definition(typeName);
        return new(Guid.NewGuid(), definition.Kind, name ?? definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child);
    }

    // Two screens in a group and a fluid: Compatibility draws none of them, and the fluid is left out too.
    private static GraphSnapshot Effect() => new([Node("GraphGroup", "Smoke", new([NotDrawnTests.ScreenNode("Screen A"), NotDrawnTests.ScreenNode("Screen B")], [])), Node("Float")], []);

    public static void Run()
    {
        try
        {
            Report();
            Lists();
            Panel();
            Mcp();
        }
        finally { TargetRenderers.Current = []; }
    }

    private static GraphWorkspaceViewModel Open(GraphSnapshot root)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(root);
        graph.RefreshTypeDiagnostics();
        return graph;
    }

    private static void Report()
    {
        TargetRenderers.Current = [];
        Require(RendererReport.Of(Effect()).Count == 0, "nothing is checked, but there is a line.");
        TargetRenderers.Current = [new(BuiltIn), new(Compatibility)];
        var lines = RendererReport.Of(Effect());
        Require(lines is [{ Count: 2, Stops: false } line] && line.Renderer.Id == Compatibility && line.English == $"{line.Renderer.Name}: 2 nodes are not drawn (Screen A, Screen B).",
            string.Join(" | ", lines.Select(item => item.English)));
        Require(RendererReport.Of(Effect() with { TargetEngines = ["Unreal"] }).Count == 0, "an effect for another engine has a line.");
        // The command line has no translations: its sentences are the editor's English ones.
        var texts = LocalizationService.Shared;
        foreach (var (key, english) in new[] { ("NotDrawn.ReportOne", RendererReportLine.One), ("NotDrawn.Report", RendererReportLine.Many), ("EngineThen.effectDoesNotStart", RendererReportLine.StopsText) })
            Require(texts.GetEnglishOrDefault(key, "") == english, $"{key} is not what the command line says.");
        var model = new MainViewModel();
        TargetRenderers.Current = [new(Compatibility)]; // the window read its own project's list
        model.LogNotDrawn(Effect(), "Smoke.lfxproj").Wait();
        Dispatcher.UIThread.RunJobs();
        Require(model.Log.Entries.Count(entry => entry.Message.StartsWith("Smoke.lfxproj: ", StringComparison.Ordinal) && entry.Message.Contains("Screen A", StringComparison.Ordinal)) == 1, "opening an effect does not log one line.");
    }

    private static void Lists()
    {
        TargetRenderers.Current = [new(Compatibility)];
        var graph = Open(Effect());
        var entries = NodeCatalogViewModel.BuildEntries(graph, null, null);
        NodeCatalogEntryViewModel Entry(string kind) => entries.First(entry => entry.KindName == Definition(kind).Kind.Value);
        NodeCatalogEntryViewModel Screen() => entries.Single(entry => entry.Preset == NotDrawnTests.Screen);
        Require(Screen() is { NotDrawn.IsNotDrawn: true, CanCreate: true } && Entry("GpuParticle").NotDrawn is not null && Entry("Float").NotDrawn is null, "the node list has no mark, or refuses the node.");
        var before = Screen();
        TargetRenderers.Current = [];
        graph.RefreshTypeDiagnostics();
        Require(NodeCatalogViewModel.BuildEntries(graph, null, null).All(entry => entry.NotDrawn is null), "a mark stays when nothing is checked.");
        TargetRenderers.Current = [new(BuiltIn), new("Unreal/mobile")];
        graph.RefreshTypeDiagnostics();
        // A renderer in a menu is judged in its slot: Unreal Mobile draws a sprite on the screen, but not into a target.
        IReadOnlyList<GraphNodeDefinition> Offered(string kind) => RendererCardContext.Offered(GraphNodeDefinition.All, RendererCardContext.CpuParticle, card => card.Name, kind);
        var menu = CpuParticleFlowView.BuildAddTargetMenu([], Offered, definition => definition.Name, (_, _) => { }, (definition, slot) => graph.NotDrawnKind(definition, slot));
        MenuItem Item(int target, string kind) => ((MenuItem)menu.Items[target]!).Items.OfType<MenuItem>().First(item => ((GraphNodeDefinition)item.Tag!).TypeName == kind);
        Require(Item(0, "CpuParticleSpriteDraw").Icon is null && Item(1, "CpuParticleSpriteDraw").Icon is NotDrawnMark { Jumps: false } &&
            Item(0, "CpuParticleDecalRenderer").Icon is NotDrawnMark && ToolTip.GetTip(Item(0, "CpuParticleDecalRenderer")) is string { Length: > 0 }, "the menu of the renderers has the wrong marks.");
        Require(before.NotDrawn!.Text.Length > 0, "an entry has no reason.");
    }

    private static void Panel()
    {
        TargetRenderers.Current = [new(Compatibility)];
        var graph = Open(Effect());
        var view = new ProblemsWindow { DataContext = graph };
        var window = new Window { Width = 420, Height = 320, Content = view };
        try
        {
            window.Show();
            Dispatcher.UIThread.RunJobs();
            Button[] Buttons() => [.. view.GetVisualDescendants().OfType<Button>().Where(button => button.DataContext is GraphNotDrawnViewModel)];
            Require(!graph.HasTypeProblems && Buttons().Length == 2 && ((GraphNotDrawnViewModel)Buttons()[1].DataContext!).Name == "Smoke / Screen B", $"the panel lists {Buttons().Length} nodes.");
            Buttons()[1].Command!.Execute(null);
            Require(graph.SelectedNode?.Name == "Screen B", "a click does not go to the node.");
            graph.DeleteSelection();
            Dispatcher.UIThread.RunJobs();
            Require(Buttons().Length == 1, "the list does not follow an edit.");
            TargetRenderers.Current = [];
            graph.RefreshTypeDiagnostics();
            Dispatcher.UIThread.RunJobs();
            Require(Buttons().Length == 0, "the list stays when nothing is checked.");
        }
        finally { window.Close(); }
    }

    private static JsonElement Answer(Task<string> call)
    {
        while (!call.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
        return JsonDocument.Parse(call.GetAwaiter().GetResult()).RootElement;
    }

    private static void Mcp()
    {
        TargetRenderers.Current = [new(Compatibility)];
        var provider = new ActiveGraphProvider(Open(Effect()));
        var answer = Answer(TargetRendererMcpTools.NotDrawn(provider));
        var nodes = answer.GetProperty("nodes");
        Require(answer.GetProperty("renderers")[0].GetProperty("notDrawn").GetInt32() == 2 && nodes.GetArrayLength() == 2 && nodes[0].GetProperty("path").GetArrayLength() == 1 &&
            nodes[0].GetProperty("notDrawnIn")[0].GetProperty("renderers")[0].GetString() == Compatibility && nodes[0].GetProperty("notDrawnIn")[0].GetProperty("then").GetString() == EngineFeatureSupport.LeftOut, answer.ToString());
        var types = Answer(LiberaFxMcpTools.ListNodeTypes(provider, kinds: [Definition("GpuParticle").Kind.Value, Definition("Float").Kind.Value]));
        Require(types.EnumerateArray().Count(type => type.TryGetProperty("notDrawnIn", out _)) == 1, "the node types do not say notDrawnIn.");
        TargetRenderers.Current = [];
        provider.Graph.RefreshTypeDiagnostics();
        Require(Answer(TargetRendererMcpTools.NotDrawn(provider)).GetProperty("checkedRenderers").GetArrayLength() == 0, "nothing is checked, but MCP names renderers.");
    }

    // Runs with --project-settings, which has the converter.
    public static void CommandLine()
    {
        var folder = Directory.CreateTempSubdirectory("liberafx-391-");
        try
        {
            var samples = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples");
            // A bundled sample that the renderer does not draw whole, by the editor's own judgement.
            TargetRenderers.Current = [new(Compatibility)];
            var (sample, expected) = Directory.GetFiles(samples, "*.lfxproj").Order(StringComparer.Ordinal).Select(path => (path, RendererReport.Of(LiberaFx.Services.Assets.EffectNodeAssets.Load(path).Root))).First(item => item.Item2.Count == 1);
            (int Code, string Error) Convert(params string[] options)
            {
                var start = new ProcessStartInfo(TestEnvironment.ConverterExecutable()) { RedirectStandardError = true, RedirectStandardOutput = true, UseShellExecute = false, StandardErrorEncoding = System.Text.Encoding.UTF8 };
                foreach (var argument in (string[])["convert", sample, Path.Combine(folder.FullName, "out.lfxp"), "--force", .. options]) start.ArgumentList.Add(argument);
                using var process = Process.Start(start)!;
                var output = process.StandardOutput.ReadToEndAsync();
                var error = process.StandardError.ReadToEnd();
                process.WaitForExit();
                output.Wait();
                return (process.ExitCode, error);
            }
            var plain = Convert();
            Require(plain.Code == 0 && !plain.Error.Contains("not drawn", StringComparison.Ordinal), "without the option there is a line: " + plain.Error);
            var told = Convert("--target-renderers", $"{Compatibility}=1");
            Require(told.Code == 0 && told.Error.Contains($"warning: {sample}: {expected[0].Renderer.Name}: ", StringComparison.Ordinal) && told.Error.Contains("not drawn", StringComparison.Ordinal), $"the line is missing: {expected[0].English} / {told.Error}");
            var wrong = Convert("--target-renderers", "Godot/compatible");
            Require(wrong.Code != 0 && wrong.Error.Contains("Godot/compatible", StringComparison.Ordinal), "a wrong id is not refused: " + wrong.Error);
        }
        finally
        {
            TargetRenderers.Current = [];
            folder.Delete(true);
        }
    }
}
