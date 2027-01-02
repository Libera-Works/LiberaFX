using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Windows;

/// <summary>What a new user meets first: the empty document, the templates, a graph that opens for the first time.</summary>
internal static class FirstStepsTests
{
    public static void Run()
    {
        LabelsAreTranslated();
        var main = new MainViewModel();
        var window = new MainWindow { Width = 1600, Height = 900, DataContext = main };
        window.Show();
        try
        {
            Settle(window);
            Menu(window);
            TheEmptyDocumentGivesItsPlace(main, window);
            LevelsOpenWhole(main, window);
            Figures();
            Templates(main, window);
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
        }
        ATouchedDocumentStays();
        Console.WriteLine("First steps passed.");
    }

    private static string Sample(string name) => Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", name + ".lfxproj");

    private static void Menu(Window window)
    {
        var offered = window.GetLogicalDescendantsOfMenu("TemplatesMenu").Select(item => (string)item.CommandParameter!).ToArray();
        Require(offered.ToHashSet().SetEquals(EffectTemplates.Names) && offered.Length == EffectTemplates.Names.Count,
            "The menu must offer each template once: " + string.Join(", ", offered));
        foreach (var name in EffectTemplates.Names)
            Require(LocalizationService.Shared.Get("Template." + name) != "Template." + name, name + " has no name in the menu.");
    }

    private static void TheEmptyDocumentGivesItsPlace(MainViewModel main, Window window)
    {
        Require(main.Documents.Count == 1, "A new editor has one document.");
        Wait(main.OpenLocalProjectAsync(Sample("CpuFountain")));
        Settle(window);
        Require(main.Documents is [{ FileName: "CpuFountain.lfxproj" }] && ReferenceEquals(main.ActiveDocument, main.Documents[0]),
            "The untouched empty document must give its place to the first effect.");
        main.NewDocumentCommand.Execute(null);
        Wait(main.OpenLocalProjectAsync(Sample("CpuRadial")));
        Require(main.Documents.Count == 3, "A document that somebody made must stay.");
        main.CloseActiveDocument(true);
        main.CloseActiveDocument(true);
        Settle(window);
    }

    private static void ATouchedDocumentStays()
    {
        var main = new MainViewModel();
        main.RequireGraph().CreateNode(GraphNodeKind.Float, 100, 100);
        Wait(main.OpenLocalProjectAsync(Sample("CpuFountain")));
        Require(main.Documents.Count == 2, "An empty document with a change must stay.");
        main.DisposeStorageFiles();
    }

    // The tutorials name nodes: they have to be in sight when the level opens. A view that was moved comes back as it was.
    private static void LevelsOpenWhole(MainViewModel main, Window window)
    {
        var graph = main.RequireGraph();
        graph.EnterLayer(GraphLayer.Effect);
        Settle(window);
        InSight(window, graph, "Effect");
        graph.EnterGraph(graph.Nodes.Single(node => node.Name == "Fountain"));
        foreach (var stage in new[] { "Spawn", "Update" })
        {
            graph.EnterGraph(graph.Nodes.First(node => node.Definition.Kind.Value == "CpuParticle" + stage));
            Settle(window);
            InSight(window, graph, stage);
            graph.NavigateToGraph(1);
        }
        Settle(window);
        graph.NavigateToGraph(0);
        Settle(window);
        var view = View(window);
        view.FindControl<ScrollViewer>("GraphScrollViewer")!.Offset += new Vector(150, 90);
        Settle(window);
        var moved = view.ViewArea;
        graph.EnterGraph(graph.Nodes.Single(node => node.Name == "Fountain"));
        Settle(window);
        graph.NavigateToGraph(0);
        Settle(window);
        var back = View(window).ViewArea;
        Require(Math.Abs(back.X - moved.X) < 2 && Math.Abs(back.Y - moved.Y) < 2 && Math.Abs(back.Width - moved.Width) < 2,
            $"A view that was moved must come back: {moved} became {back}.");
    }

    // The figures from a formula have as many points as their text counts, and every card that can be seen does something.
    private static void Figures()
    {
        foreach (var (name, lines) in new[] { ("FigureDots", false), ("FigureLines", true) })
        {
            var graph = EffectTemplates.Create(name);
            var nodes = All(graph).ToArray();
            double Number(GraphNodeSnapshot node, string id) => node.Parameters!.Single(value => value.Id == id).Value.GetDouble();
            double Input(string input) => Number(nodes.Single(node => node.Name == input && node.Kind.Value == "GroupInputFloat"), "value");
            var counted = lines ? Input("Lines") * Input("Points per line") : Input("Count");
            Require(Number(nodes.Single(node => node.Kind.Value == "CpuParticle"), "capacity") == counted &&
                Number(nodes.Single(node => node.Kind.Value == "EmissionBurst"), "value") == counted, $"{name}: Burst, Capacity and the text must count the same points, {counted}.");
            Require(!lines || Number(nodes.Single(node => node.Kind.Value == "TopologyChain"), "pointsPerLine") == Input("Points per line"), name + ": Chain and the text must cut the same lines.");
            Require(nodes.Count(node => node.Kind.Value == "ProceduralMaterial") == 1, name + " needs one material.");
            var text = nodes.Single(node => node.Name == "Figure");
            var cards = nodes.Length - All(text.ChildGraph!).Count() - nodes.Count(node => node.Kind == GraphNodeKind.Comment);
            Require(cards <= 30, $"{name} has {cards} cards beside its text.");
        }
    }

    private static void Templates(MainViewModel main, Window window)
    {
        foreach (var name in EffectTemplates.Names)
        {
            // Random numbers come from the ids: two effects of one template have none in common. Both can be built.
            var (one, other) = (EffectTemplates.Create(name), EffectTemplates.Create(name));
            Require(!All(one).Select(node => node.Id).Intersect(All(other).Select(node => node.Id)).Any(), name + " gives two documents the same ids.");
            LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(other);
            main.NewFromTemplateCommand.Execute(name);
            Settle(window);
            var document = main.ActiveDocument!;
            Require(!document.IsDirty && document.FileKey is null && main.Documents.Count == 2, name + " must open as a new document without a change.");
            InSight(window, main.RequireGraph(), name);
            Require(main.RequireGraph().Nodes.Count > 0, name + " is empty.");
            Colours(name, main.RequireGraph().CreateSnapshot());
            main.CloseActiveDocument(false);
        }
    }

    // The first picture and the later ones have the colour of the theme.
    private static void Colours(string name, GraphSnapshot graph)
    {
        var nodes = All(graph).ToArray();
        if (nodes.FirstOrDefault(node => node.Name == "Tint and opacity") is not { } later) return;
        double[] Read(GraphNodeSnapshot node, params string[] ids) => [.. ids.Select(id => node.Parameters!.Single(value => value.Id == id).Value.GetDouble())];
        var first = nodes.Single(node => node.Name == "Initial tint").Parameters!.Single(value => value.Id == "value").Value.EnumerateArray().Take(3).Select(item => item.GetDouble());
        Require(first.SequenceEqual(Read(later, "r", "g", "b")), name + " is born in another colour than it has later.");
    }

    private static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);

    private static GraphEditorView View(Window window) => window.GetVisualDescendants().OfType<GraphEditorView>().Single(view => view.IsEffectivelyVisible);

    private static void InSight(Window window, GraphWorkspaceViewModel graph, string level)
    {
        var area = View(window).ViewArea;
        var out_ = graph.Nodes.Where(node => !area.Contains(new Rect(node.DisplayX, node.DisplayY, node.RenderedWidth, 40))).Select(node => node.Name).ToArray();
        Require(out_.Length == 0, $"{level} opens with these nodes out of sight: {string.Join(", ", out_)} (view {area}).");
    }

    // A text that stands in a view directly stays English in every language, and no list of translations misses it.
    private static void LabelsAreTranslated()
    {
        string[] same = ["LIBERA FX", "Hex sRGB", "sRGB", "V (Value)", "A (Alpha)", "X-LiberaFx-Preview-Token", "X-LiberaFx-Token",
            "VISUAL EFFECTS  /  NODE GRAPH", "CREATIVE WORKSPACE", "Ki.Blue", "Battle.Enemy, Cutscene.Keep"];
        var root = Repository();
        if (root is null) { Console.WriteLine("No sources beside the test: the labels of the views were not checked."); return; }
        var wrong = Directory.EnumerateFiles(Path.Combine(root, "Editor", "Views"), "*.axaml", SearchOption.AllDirectories)
            .SelectMany(file => Regex.Matches(File.ReadAllText(file), "(?<![\\w.])(?:Text|Header|ToolTip\\.Tip|PlaceholderText|Title|(?<!SizeTo)Content)=\"([^\"{]*[A-Za-z]{3,}[^\"{]*)\"")
                .Select(match => match.Groups[1].Value).Where(text => !same.Contains(text) && !text.StartsWith("LIBERA FX  Aa", StringComparison.Ordinal))
                .Select(text => $"{Path.GetFileName(file)}: {text}")).ToArray();
        Require(wrong.Length == 0, "These labels are not translated: " + string.Join("; ", wrong));
    }

    private static string? Repository()
    {
        for (var folder = new DirectoryInfo(Environment.CurrentDirectory); folder is not null; folder = folder.Parent)
            if (File.Exists(Path.Combine(folder.FullName, "Editor", "LiberaFx.csproj"))) return folder.FullName;
        return null;
    }

    private static IEnumerable<MenuItem> GetLogicalDescendantsOfMenu(this Window window, string name) =>
        window.FindControl<MenuItem>(name)!.Items.OfType<MenuItem>();

    private static void Wait(Task task)
    {
        while (!task.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
        task.GetAwaiter().GetResult();
    }

    private static void Settle(Window window)
    {
        for (var pass = 0; pass < 6; pass++) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); }
    }

    private static void Require(bool condition, string message)
    { if (!condition) throw new InvalidOperationException(message); }
}
