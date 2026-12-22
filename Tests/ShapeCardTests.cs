using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

/// <summary>Shapes made directly in the Attribute Graph (#192): the node, what the compiler reads, the marks and the card.</summary>
internal static class ShapeCardTests
{
    public static void Run(string? pictures = null)
    {
        VerifyExpansion();
        VerifyAbilities();
        VerifyCard();
        if (pictures is not null) Capture(pictures);
        Console.WriteLine("Shape cards: Point Sets by the name on the card, marks of all shapes, card edits and undo passed.");
    }

    private static GraphSnapshot Root(params GraphNodeSnapshot[] nodes)
    {
        var root = GraphLayers.Ensure(new GraphSnapshot([], []), GraphLayer.Attribute, out var layer);
        return root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new([.. nodes], []) } : node)] };
    }

    private static void VerifyExpansion()
    {
        var card = ShapeCards.Create("Sphere", "Ball");
        card = card with { Parameters = GraphLayers.WithTags(card.Parameters, ["Wind"]) };
        var root = Root(card);
        GraphValidator.ValidateDocument(root);
        Require(PointSetTable.Names(root).SequenceEqual(["Ball"]), "The name on the card is a Point Set of the effect.");
        var set = PointSetTable.Extract(root).Sets.Single();

        // The same model with a Point Set Output gives the same set, to the byte.
        var plain = card with { Parameters = [] };
        var expanded = ShapeCards.Expand(new([card], []));
        Require(ReferenceEquals(ShapeCards.Expand(expanded), expanded), "Expanding twice changes nothing.");
        var wired = Root();
        wired = wired with { Nodes = [.. wired.Nodes.Select(node => node with
        {
            ChildGraph = expanded with { Nodes = [plain, .. expanded.Nodes.Where(item => item.Id != card.Id)] }
        })] };
        var same = PointSetTable.Extract(wired).Sets.Single();
        Require(set.ProceduralModel.Length > 0 && set.ProceduralModel.SequenceEqual(same.ProceduralModel) && set.Name == same.Name &&
            set.Tags.SequenceEqual(["Wind"]) && same.Tags.SequenceEqual(set.Tags), "A shape card and a model with an Output are the same set.");

        Require(PointSetTable.Names(Root(plain)).Count == 0, "A model without a name is not a Point Set by itself.");
        try { PointSetTable.Extract(Root(card, ShapeCards.Create("Box", "Ball"))); }
        catch (InvalidDataException error) when (error.Message.Contains("Ball", StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Two shapes with one name must be refused.");
    }

    private static ShapeAbility Ability(string shape, params string[] modifiers)
    {
        var node = ShapeCards.Create(shape, shape);
        if (modifiers.Length > 0)
            node = node with { ChildGraph = ProceduralGeometryGraph.FromRecipe(ShapeCards.Recipe(shape) with
            {
                Modifiers = [.. modifiers.Select(name => ProceduralGeometryGraph.CreateModifier(Array.IndexOf(ProceduralResourceSchema.ModifierNames, name)))]
            }, node.Id) };
        return Stats(node).Ability;
    }

    private static PointSetStats Stats(GraphNodeSnapshot node)
    {
        for (var spin = 0; spin < 2000; spin++)
        {
            if (PointSetCardStats.Get(node) is { } stats) return stats;
            Dispatcher.UIThread.RunJobs();
            Thread.Sleep(5);
        }
        throw new InvalidOperationException($"'{node.Name}' has no stats: is the native library there?");
    }

    private static void VerifyAbilities()
    {
        var found = ProceduralResourceSchema.ShapeNames.ToDictionary(shape => shape, shape => Ability(shape));
        Console.WriteLine("Marks: " + string.Join(", ", found.Select(item => $"{item.Key} {item.Value}")));
        foreach (var solid in new[] { "Sphere", "Box", "Cylinder", "Cone", "Capsule" })
            Require(found[solid] == ShapeAbility.Solid, $"A {solid} is solid, not {found[solid]}.");
        foreach (var open in new[] { "Disk", "Plane", "Leaf", "Ribbon", "Ring", "Cross" })
            Require(found[open] == ShapeAbility.Open, $"A {open} is open, not {found[open]}.");
        Require(found["Torus"] == ShapeAbility.Folded, "No middle point sees every face of a torus.");
        Require(Ability("Sphere", "Twist") == ShapeAbility.Solid, "A twisted sphere stays solid.");
    }

    private static void VerifyCard()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(Root());
        workspace.EnterLayer(GraphLayer.Attribute);
        var ball = workspace.CreateShape("Sphere", 0, 0);
        var second = workspace.CreateShape("Sphere", 240, 0);
        var circle = workspace.CreateShape("Disk", 480, 0);
        Require(workspace.PointSetNames().SequenceEqual(["Sphere", "Sphere 2", "Circle"]), "New shapes get free names: " + string.Join(", ", workspace.PointSetNames()));
        var view = new LayerFlowView { DataContext = workspace };
        var window = new Window { Width = 1000, Height = 700, Content = view };
        window.Show();
        try
        {
            Pump(window);
            Recipe(ball, recipe => recipe.SegmentsU == 32 && recipe.SegmentsV == 16, "A Sphere starts with 32 x 16.");
            Set(window, ball, "Radius", "2");
            Recipe(ball, recipe => recipe.Size.All(size => size == 4), "The radius is half the size.");
            Set(window, circle, "Radius", "3");
            Recipe(circle, recipe => recipe.Size.SequenceEqual([6f, 1f, 6f]), "A Circle's radius leaves its height.");
            Set(window, ball, "SegmentsU", "0");
            Recipe(ball, recipe => recipe.SegmentsU == 32, "Segments out of range are refused.");
            Require(Box(window, ball, "SegmentsU").Text == "32", "A refused value goes back.");
            Set(window, second, "Name", "Sphere");
            Require(workspace.PointSetNames().Contains("Sphere 2"), "A name that is taken is refused.");
            Set(window, second, "Name", "Ground");
            Require(workspace.PointSetNames().SequenceEqual(["Sphere", "Ground", "Circle"]), "The name is changed on the card.");
            Require(second.ChildGraph is not null && Read(second).Shape == Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Sphere"), "The name leaves the shape alone.");
            Set(window, ball, "Radius", "1");
            Require(workspace.PointSetNames()[0] == "Sphere", "An edit of the shape leaves the name.");
            var shapes = window.GetVisualDescendants().OfType<ComboBox>().Single(box => AutomationProperties.GetAutomationId(box) == LayerFlowView.FieldId(second, "Shape"));
            shapes.SelectedIndex = Array.IndexOf(ShapeCards.Common, "Box");
            Pump(window);
            Recipe(second, recipe => ProceduralResourceSchema.ShapeNames[recipe.Shape] == "Box", "The shape is changed on the card.");
            _ = Box(window, second, "SizeY");
            workspace.History.Undo(); // restores the state: the nodes are other objects now
            Pump(window);
            second = workspace.Nodes.Single(node => node.Id == second.Id);
            ball = workspace.Nodes.Single(node => node.Id == ball.Id);
            Recipe(second, recipe => ProceduralResourceSchema.ShapeNames[recipe.Shape] == "Sphere", "Undo brings the shape back.");
            // Cards do not cover each other: a card below starts under the tallest one of its row.
            var output = workspace.CreateNode(new(PointSetTable.OutputKind), 0, 600);
            Require(workspace.TryConnectNodes(ball, output, out var error, targetPortId: "model", sourcePortId: "value"), error ?? "");
            Pump(window);
            var cards = window.GetVisualDescendants().OfType<Border>().Where(border => border.Tag is GraphNodeViewModel).ToDictionary(border => (GraphNodeViewModel)border.Tag!);
            var above = cards[ball].TranslatePoint(new(0, cards[ball].Bounds.Height), view)!.Value.Y;
            Require(cards[output].TranslatePoint(default, view)!.Value.Y >= above + 20, "The Output stands under the shape card.");
            foreach (var card in cards.Where(card => card.Key != output))
                Require(card.Value.Bounds.Height <= 285, $"The shape card needs {card.Value.Bounds.Height}, more than its place.");
        }
        finally { window.Close(); }
    }

    private static TextBox Box(Window window, GraphNodeViewModel node, string field) => window.GetVisualDescendants().OfType<TextBox>()
        .Single(box => AutomationProperties.GetAutomationId(box) == LayerFlowView.FieldId(node, field));

    private static void Set(Window window, GraphNodeViewModel node, string field, string value)
    {
        var box = Box(window, node, field);
        box.Focus();
        box.Text = value;
        box.RaiseEvent(new Avalonia.Input.KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Avalonia.Input.Key.Enter, Source = box });
        Pump(window);
    }

    private static ProceduralRecipe Read(GraphNodeViewModel node) => ProceduralGeometryGraph.ToRecipe(node.ChildGraph!);

    private static void Recipe(GraphNodeViewModel node, Func<ProceduralRecipe, bool> test, string message) => Require(test(Read(node)), message);

    /// <summary>The cards in English and Japanese: a bare sphere, a circle, a moving one with modifiers, a box.</summary>
    private static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == id);
                text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
                var horn = ShapeCards.Create("Cone", "Horn", 480);
                var twist = ProceduralGeometryGraph.CreateModifier(0);
                var bend = ProceduralGeometryGraph.CreateModifier(1);
                twist = twist with { Flags = twist.Flags | 16 };
                horn = horn with { ChildGraph = ProceduralGeometryGraph.FromRecipe(ShapeCards.Recipe("Cone") with { SegmentsV = 12, Size = [1, 2, 1], Modifiers = [twist, bend] }, horn.Id) };
                workspace.InitializeFromSnapshot(Root(ShapeCards.Create("Sphere", "Sphere"), ShapeCards.Create("Disk", "Circle", 240), horn,
                    ShapeCards.Create("Leaf", "Leaf", 720)));
                workspace.EnterLayer(GraphLayer.Attribute);
                foreach (var node in workspace.CreateCurrentSnapshot().Nodes) Stats(node);
                var window = new Window { Width = 1100, Height = 480, Content = new LayerFlowView { DataContext = workspace } };
                window.Show();
                try
                {
                    Pump(window);
                    using var bitmap = new RenderTargetBitmap(new Avalonia.PixelSize(1100, 480));
                    bitmap.Render(window);
                    bitmap.Save(Path.Combine(directory, $"shape-cards-{id}.png"), PngBitmapEncoderOptions.Default);
                }
                finally { window.Close(); }
            }
        }
        finally { (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodes); }
    }

    private static void Pump(Window window)
    {
        for (var i = 0; i < 3; i++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
