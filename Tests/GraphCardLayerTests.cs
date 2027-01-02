using System.Reflection;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

/// <summary>#364: a level that one leaves keeps its cards, hidden. They take part in nothing, and they are right when it opens again.</summary>
internal static class GraphCardLayerTests
{
    public static void Run()
    {
        _ = new ThemeSettingsService();
        BackAndReturnMakeNoCard();
        UndoMakesOnlyWhatChanged();
        LargeLevel();
        SmallCards();
        HiddenLevelsTakeNoPart();
        ChangesWhileHidden();
        OldestLevelsGo();
        SizeOfACard();
        Console.WriteLine("Hidden graph levels passed.");
    }

    // The effect, its window, and a group with two numbers, a sum and a comment.
    private sealed class Fixture : IDisposable
    {
        public readonly GraphWorkspaceViewModel Graph;
        public readonly GraphEditorView View;
        public readonly Window Window;
        public readonly Guid Group;
        public GraphCardLayer Cards => View.FindControl<GraphCardLayer>("NodeCards")!;
        public GraphCardLayer Comments => View.FindControl<GraphCardLayer>("CommentCards")!;

        public Fixture(int numbers = 2, NodeDefinitionCatalog? definitions = null)
        {
            Graph = new GraphWorkspaceViewModel(new UndoRedoManager(), null, definitions);
            Graph.CreateNode(GraphNodeKind.Float, 80, 80);
            var group = Graph.CreateNode(GraphNodeKind.GraphGroup, 480, 80);
            Group = group.Id;
            var inner = Graph.OpenInlineGraph(group);
            var first = inner.CreateNode(GraphNodeKind.Float, 80, 80);
            var columns = numbers > 100 ? 40 : 8;
            for (var index = 1; index < numbers; index++) inner.CreateNode(GraphNodeKind.Float, 80 + index % columns * 340, 80 + index / columns * 260);
            var sum = inner.CreateNode(GraphNodeKind.Add, 480, 420);
            Require(inner.TryConnectNodes(first, sum, out _, "a"), "The wire of the fixture failed.");
            inner.CreateNode(new("Sin"), 820, 420);
            // The card of a wired vector is narrower than one with its three number boxes.
            var direction = inner.CreateNode(new("NormalizeVector3"), 480, 80);
            Require(inner.TryConnectNodes(direction, inner.CreateNode(new("LengthVector3"), 900, 80), out _, "a"), "The wire of the fixture failed.");
            inner.CreateNode(GraphNodeKind.Comment, 60, 400);
            View = Open(Graph);
            Window = new Window { Width = 1200, Height = 750, Content = View };
            Window.Show();
            Pump();
        }

        public void Pump()
        {
            for (var pass = 0; pass < 3; pass++)
            {
                Dispatcher.UIThread.RunJobs();
                Window.UpdateLayout();
            }
            Dispatcher.UIThread.RunJobs();
        }

        public void Enter()
        {
            Require(Graph.EnterGraph(Graph.GetNode(Group)), "The group does not open.");
            Pump();
        }

        public void Back()
        {
            Graph.NavigateToGraph(0);
            Pump();
        }

        public GraphNodeView[] All() => [.. View.GetVisualDescendants().OfType<GraphNodeView>()];
        public GraphNodeView[] Shown() => [.. All().Where(card => card.IsEffectivelyVisible)];

        public void Dispose()
        {
            Window.Close();
            Graph.Dispose();
        }
    }

    private static void BackAndReturnMakeNoCard()
    {
        using var test = new Fixture();
        test.Enter();
        var (cards, comments) = (test.Shown(), test.Comments.MadeCards);
        var controls = cards.Sum(Controls);
        var numbers = test.Cards.MadeCards;
        test.Back();
        var outside = test.Shown();
        Require(outside.Length == 2 && !outside.Intersect(cards).Any(), "The effect must show its own two cards.");
        for (var visit = 0; visit < 3; visit++)
        {
            test.Enter();
            Require(test.Shown().SequenceEqual(cards), "A level that opens again must show the cards that it had.");
            Require(cards.Sum(Controls) == controls, $"The level had {controls} controls and has {cards.Sum(Controls)}.");
            test.Back();
            Require(test.Shown().SequenceEqual(outside), "The level above must show the cards that it had.");
        }
        Require(test.Cards.MadeCards == numbers && test.Comments.MadeCards == comments,
            $"Going back and returning made {test.Cards.MadeCards - numbers + test.Comments.MadeCards - comments} cards.");
    }

    // To undo one edit made every card of the level again, 14 ms for each.
    private static void UndoMakesOnlyWhatChanged()
    {
        using var test = new Fixture();
        test.Enter();
        var cards = test.Shown().ToHashSet();
        var number = test.Graph.Nodes.First(node => node.Definition.Kind == GraphNodeKind.Float);
        var (id, written) = (number.Id, JsonSerializer.Serialize(test.Graph.CreateSnapshot()));
        test.Graph.SetParameter(number, "value", JsonSerializer.SerializeToElement(7.5));
        test.Pump();
        var changed = JsonSerializer.Serialize(test.Graph.CreateSnapshot());
        test.Graph.History.Undo();
        test.Pump();
        Require(JsonSerializer.Serialize(test.Graph.CreateSnapshot()) == written && test.Graph.GetNode(id) != number, "Undo must bring the number back.");
        Require(cards.Count(card => !test.Shown().Contains(card)) == 1 && test.Shown().Length == cards.Count, "Undo must make the card of the changed node only.");
        Require(test.Graph.Connections.All(wire => test.Graph.Nodes.Contains(wire.Source) && test.Graph.Nodes.Contains(wire.Target)), "The wires must lead to the cards that are shown.");
        var numbers = test.Cards.MadeCards;
        test.Graph.CreateNode(GraphNodeKind.Float, 500, 600);
        test.Pump();
        // A reset asks each pin of each card again: seconds in a graph of some hundred nodes.
        var resets = 0;
        void Count(object? sender, System.Collections.Specialized.NotifyCollectionChangedEventArgs e) =>
            resets += e.Action == System.Collections.Specialized.NotifyCollectionChangedAction.Reset ? 1 : 0;
        test.Graph.Nodes.CollectionChanged += Count;
        test.Graph.Connections.CollectionChanged += Count;
        test.Graph.History.Undo();
        test.Graph.Nodes.CollectionChanged -= Count;
        test.Graph.Connections.CollectionChanged -= Count;
        Require(resets == 0, "To take one node away must not tell every card of the level.");
        test.Pump();
        Require(test.Cards.MadeCards == numbers + 1 && JsonSerializer.Serialize(test.Graph.CreateSnapshot()) == written, "To take an added node away must make no card.");
        test.Graph.DeleteNode(test.Graph.GetNode(id));
        test.Pump();
        test.Graph.History.Undo();
        test.Pump();
        Require(JsonSerializer.Serialize(test.Graph.CreateSnapshot()) == written && test.Shown().Length == cards.Count, "Undo must bring a deleted node back with its wire.");
        Require(changed != written, "The number did not change.");
    }

    // From 40 nodes on, a level has cards only where one looks, and gets them bit by bit: it can be left at any time.
    private static void LargeLevel()
    {
        using var test = new Fixture(48);
        Require(test.Graph.EnterGraph(test.Graph.GetNode(test.Group)), "The group does not open.");
        Dispatcher.UIThread.RunJobs(DispatcherPriority.Loaded);
        var wires = test.View.FindControl<GraphSceneLayer>("ConnectionLayer")!;
        Require(!test.Cards.IsComplete && wires.IsFilling, "A large level must be filled bit by bit.");
        Require(test.Cards.Small.Cards.Count > 0, "A card whose turn has not come must be drawn without controls.");
        test.Back();
        Require(test.Shown().Length == 2, "A level that is left while it is filled must be hidden.");
        Require(!wires.IsFilling, "The wires of a small level must follow its cards at once.");
        test.Enter();
        Require(!wires.IsFilling, "The wires must follow the cards at once when the level is filled.");
        Require(test.Cards.IsComplete && test.Cards.Small.Cards.Count == 0, "The rest of the level must be filled when it opens again.");
        Require(test.Shown().Length == test.Graph.Nodes.Count, $"{test.Graph.Nodes.Count} nodes have {test.Shown().Length} cards.");
        var level = (Panel)test.Shown().Last().Parent!.Parent!;
        Require(level.Children.Select(place => ((Decorator)place).Child?.DataContext).SequenceEqual(test.Graph.ForegroundNodes), "The cards must lie in the order of the nodes.");
    }

    // #364: a large graph that is seen from far away has no cards with controls, and one can still find one's way in it.
    private static void SmallCards()
    {
        using var test = new Fixture(1000);
        var made = test.Cards.MadeCards;
        test.Enter();
        var (graph, view, cards) = (test.Graph, test.View, test.Cards);
        var zoom = view.FindControl<Slider>("ZoomSlider")!;
        void Zoom(double value) { zoom.Value = Math.Log2(value); test.Pump(); }
        GraphNodeView[] Whole() => [.. test.Shown().Where(card => card.DataContext is GraphNodeViewModel { IsComment: false })];
        Require(view.DebugZoom < GraphCardLayer.SmallBelow, $"The large graph of the test opens at a zoom of {view.DebugZoom}.");
        Require(cards.MadeCards == made && cards.IsComplete && cards.Small.Cards.Count == graph.ForegroundNodes.Count,
            $"{cards.MadeCards - made} cards were made for a graph that is seen from far away.");

        // The mouse on a small card.
        var nodes = graph.ForegroundNodes;
        var (first, second) = (nodes[0], nodes[1]);
        var pointer = new Avalonia.Input.Pointer(9366, PointerType.Mouse, true);
        var canvas = view.FindControl<Grid>("GraphCanvas")!;
        Point At(GraphNodeViewModel node, double x = 20, double y = 20) =>
            canvas.TranslatePoint(new Point(node.DisplayX + view.OriginX + x, node.DisplayY + view.OriginY + y), test.Window)!.Value;
        void Press(Point at, KeyModifiers keys = KeyModifiers.None, int clicks = 1, bool right = false) =>
            Hit(at).RaiseEvent(new PointerPressedEventArgs(Hit(at), pointer, test.Window, at, 0, new(right ? RawInputModifiers.RightMouseButton : RawInputModifiers.LeftMouseButton,
                right ? PointerUpdateKind.RightButtonPressed : PointerUpdateKind.LeftButtonPressed), keys, clicks));
        void Move(Point at, bool held = true) => cards.Small.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, cards.Small, pointer, test.Window, at, 1,
            new(held ? RawInputModifiers.LeftMouseButton : RawInputModifiers.None, PointerUpdateKind.Other), KeyModifiers.None));
        void Release(Point at, bool right = false) { cards.Small.RaiseEvent(new PointerReleasedEventArgs(cards.Small, pointer, test.Window, at, 2,
            new(RawInputModifiers.None, right ? PointerUpdateKind.RightButtonReleased : PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, right ? MouseButton.Right : MouseButton.Left)); test.Pump(); }
        Interactive Hit(Point at) => test.Window.InputHitTest(at) as Interactive ?? throw new InvalidOperationException($"The mouse meets nothing at {at} of {test.Window.Bounds}: {test.Window.InputHitTest(at)}.");

        // The mouse meets what was drawn last, and that happens beside this thread.
        for (var wait = 0; wait < 200 && !ReferenceEquals(Hit(At(first)), cards.Small); wait++) { Thread.Sleep(10); test.Pump(); }
        Require(ReferenceEquals(Hit(At(first)), cards.Small), $"The mouse must meet a small card, and not {Hit(At(first))}.");
        Require(!ReferenceEquals(Hit(At(first, -30, -30)), cards.Small), "Beside the small cards is the background.");
        Press(At(first)); Release(At(first));
        Require(graph.SelectedNodes.SequenceEqual([first]), "A click must select a small card.");
        Press(At(second), KeyModifiers.Control);
        Require(graph.SelectedNodes.ToHashSet().SetEquals([first, second]), "Ctrl and a click must add a small card to the selection.");
        var (place, other) = (new Point(first.X, first.Y), new Point(second.X, second.Y));
        var moved = new Vector(50, 30) * view.DebugZoom;
        Press(At(first)); Move(At(first) + moved);
        Require(Math.Abs(first.DisplayX - place.X - 50) < .5, "A small card must follow the mouse.");
        var end = At(first);
        Release(end);
        Require(Math.Abs(first.X - place.X - 50) < .5 && Math.Abs(second.Y - other.Y - 30) < .5, "The selected small cards must move together.");
        graph.History.Undo();
        test.Pump();
        (first, second) = (graph.GetNode(first.Id), graph.GetNode(second.Id));
        Require(first.X == place.X && second.X == other.X, "One undo must bring both back.");
        Press(At(first)); Move(At(first) + moved); pointer.Capture(null);
        test.Pump();
        Require(first.DisplayX == place.X && first.X == place.X, "A card goes back when the mouse is taken away.");
        graph.SelectNode(null);
        Press(At(second), right: true); Release(At(second), right: true);
        Require(graph.SelectedNodes.SequenceEqual([second]), "The right button must select a small card for the menu.");
        Require(canvas.ContextMenu!.IsOpen, "The menu must open on a small card.");
        canvas.ContextMenu.Close();

        second.SetDiagnostics("Something is missing here.");
        Move(At(second), held: false);
        Require(ToolTip.GetTip(cards.Small) is string tip && tip.Contains(second.DisplayName) && tip.Contains("Something is missing here."), "A small card must say its name and its problem.");
        Move(At(first, -30, -30), held: false);
        Require(ToolTip.GetTip(cards.Small) is null, "There is nothing to say beside the cards.");
        Require(Red(GraphDebugTools.Capture(view)), "The red frame of a problem must be on the small card.");
        second.SetDiagnostics("");
        Require(!Red(GraphDebugTools.Capture(view)), "Without a problem nothing is red.");

        graph.SelectNode(null);
        var (left, right) = (graph.ForegroundNodes[500], graph.ForegroundNodes[501]); // no wire is near them
        Marquee(test, new Point(left.X - 10, left.Y - 10), new Point(right.X + 20, right.Y + 20));
        Require(graph.SelectedNodes.Contains(left) && graph.SelectedNodes.Contains(right) && graph.SelectedNodes.Count < 20, $"The frame selected {graph.SelectedNodes.Count} small cards.");
        graph.SelectNode(null);
        Require(JsonSerializer.SerializeToElement(GraphDebugTools.Inspect(view)).GetProperty("nodes").GetArrayLength() == graph.Nodes.Count, "Agents must be told of small cards too.");
        Require(cards.MadeCards == made, "None of this may make a card.");

        // Over the limit and back: a little further than the limit itself.
        Zoom(.255);
        Require(cards.MadeCards == made, "A zoom that stands on the limit must not change the look.");
        Zoom(.27);
        var seen = Whole();
        var window = view.ViewArea;
        Require(cards.IsComplete && seen.Length > 0 && seen.Length < nodes.Count / 2, $"{seen.Length} of {nodes.Count} cards are there after the zoom.");
        Require(nodes.Where(node => window.Intersects(node.CardArea)).All(node => seen.Any(card => card.DataContext == node)), "Every card in the window must be whole.");
        Require(cards.Small.Cards.Count == nodes.Count - seen.Length, "The cards outside the window must still be drawn.");
        Zoom(.245);
        var number = cards.MadeCards;
        var there = Whole().Length; // the window shows a little more of the graph
        Require(there >= seen.Length, "A zoom that stands on the limit must not change the look back.");
        Zoom(.2);
        Require(Whole().Length == 0 && cards.Small.Cards.Count == nodes.Count, "Below the limit all cards must be small.");
        Zoom(.27);
        Require(cards.MadeCards == number && Whole().Length == there, $"{cards.MadeCards - number} cards were made again.");

        // A card that is moved stays what it is until it is let loose.
        var held = seen.First(card => card.DataContext is GraphNodeViewModel { IsReroute: false });
        pointer.Capture(held);
        held.RaiseEvent(new PointerPressedEventArgs(held, pointer, test.Window, default, 0, new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        pointer.Capture(held);
        Zoom(.1);
        Require(held.IsEffectivelyVisible, "A card that holds the mouse must not vanish.");
        pointer.Capture(null);
        cards.Follow();
        Require(!held.IsEffectivelyVisible, "Then it is small as the others.");

        // A wire that is pulled out of a card reaches one that comes into the window meanwhile. (A node that is added while the cards are small has none.)
        var takes = graph.CreateNode(new("Sin"), 16000, 80);
        test.Pump();
        Zoom(.5);
        var from = graph.ForegroundNodes.Last(node => node.Definition.Kind == GraphNodeKind.Float); // far below the nodes that take a wire
        graph.SelectNode(from);
        typeof(GraphEditorView).GetMethod("FrameSelection", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(view, null);
        Zoom(.5);
        var start = Whole().Single(card => card.DataContext == from);
        var pin = start.GetVisualDescendants().OfType<Control>().First(control => control.Tag is GraphOutputPortDefinition or "OutputPort" && control.IsEffectivelyVisible);
        var place0 = pin.TranslatePoint(new Point(pin.Bounds.Width / 2, pin.Bounds.Height / 2), test.Window)!.Value;
        pin.RaiseEvent(new PointerPressedEventArgs(pin, pointer, test.Window, place0, 0, new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        var scroll = view.FindControl<ScrollViewer>("GraphScrollViewer")!;
        (GraphNodeViewModel Node, string? Port)[] Targets() => [.. ((ValueTuple<Button, GraphNodeViewModel, string?>[])typeof(GraphNodeView)
            .GetField("_connectionTargets", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(start)!).Select(item => (item.Item2, item.Item3))];
        Require(Targets().All(item => item.Node != takes), "The other card of this test must be outside.");
        scroll.Offset = new Vector((takes.DisplayX + view.OriginX - 200) * view.DebugZoom, (takes.DisplayY + view.OriginY - 200) * view.DebugZoom);
        test.Pump();
        pin.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, pin, pointer, test.Window, place0 + new Vector(40, 40), 1, new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
        Require(Targets().Any(item => item.Node == takes), "A wire must reach the pins of a card that came into the window while it was pulled.");
        pointer.Capture(null);
        test.Pump();

        // A change while there are only small cards, and a search result.
        Zoom(.1);
        var wired = graph.Connections.First(wire => wire.Target.Definition.Kind.Value == "LengthVector3").Target;
        var high = wired.RenderedHeight;
        graph.DisconnectConnection(graph.Connections.First(wire => wire.Target == wired));
        test.Pump();
        Require(graph.GetNode(wired.Id).RenderedHeight > high, $"A small card must grow with the field of an input that lost its wire: {high}, {graph.GetNode(wired.Id).RenderedHeight}.");
        graph.NavigateToNode([test.Group], wired.Id);
        test.Pump();
        Require(view.DebugZoom > GraphCardLayer.WholeFrom && Whole().Any(card => card.DataContext is GraphNodeViewModel node && node.Id == wired.Id), "A search result must end at a whole card.");

        // A double click opens a group from a small card.
        var group = graph.CreateNode(GraphNodeKind.GraphGroup, 80, -600);
        graph.SelectNode(null);
        view.FrameAll();
        test.Pump();
        Require(view.DebugZoom < GraphCardLayer.SmallBelow && Whole().Length == 0, "To frame the whole graph must show small cards again.");
        Press(At(group), clicks: 2);
        test.Pump();
        Require(graph.Nodes.All(node => node.Id != group.Id), "A double click must open a group.");
    }

    private static bool Red(byte[] picture)
    {
        using var stream = new MemoryStream(picture);
        using var bitmap = Avalonia.Media.Imaging.WriteableBitmap.Decode(stream);
        using var pixels = bitmap.Lock();
        var line = new byte[pixels.RowBytes];
        for (var y = 0; y < pixels.Size.Height; y++)
        {
            System.Runtime.InteropServices.Marshal.Copy(pixels.Address + y * pixels.RowBytes, line, 0, line.Length);
            for (var x = 0; x + 3 < line.Length; x += 4)
                if (line[x + 1] < 70 && Math.Min(line[x], line[x + 2]) < 70 && Math.Max(line[x], line[x + 2]) > 130) return true;
        }
        return false;
    }

    private static void HiddenLevelsTakeNoPart()
    {
        using var test = new Fixture();
        var (graph, view, window) = (test.Graph, test.View, test.Window);
        graph.SelectNode(null);
        test.Pump();
        var before = GraphDebugTools.Capture(view);
        test.Enter();
        var inside = graph.Nodes.ToArray();
        var box = test.Shown().SelectMany(card => card.GetVisualDescendants().OfType<TextBox>()).First(item => item.Focusable && item.IsEffectivelyVisible);
        Require(box.Focus() && box.IsFocused, "The field of a card does not take the focus.");
        test.Back();
        Require(test.All().Length > test.Shown().Length, "The level must be kept.");
        Require(!box.IsFocused && !box.IsKeyboardFocusWithin, "A field of a hidden level must not keep the keyboard.");
        SamePicture(before, GraphDebugTools.Capture(view), "The picture of the graph must be as it was before the visit.");

        var seen = JsonSerializer.SerializeToElement(GraphDebugTools.Inspect(view)).GetProperty("nodes").EnumerateArray()
            .Select(node => node.GetProperty("id").GetGuid()).ToHashSet();
        Require(seen.SetEquals(graph.Nodes.Select(node => node.Id)), "Agents must be told of the open level only.");

        var canvas = view.FindControl<Grid>("GraphCanvas")!;
        foreach (var card in test.All().Except(test.Shown()))
        {
            var place = new Point(((GraphNodeViewModel)card.DataContext!).DisplayX + view.OriginX + 20, ((GraphNodeViewModel)card.DataContext!).DisplayY + view.OriginY + 20);
            var hit = window.InputHitTest(canvas.TranslatePoint(place, window)!.Value) as Visual;
            Require(hit is null || !hit.GetSelfAndVisualAncestors().Contains(card), "A click must not reach a hidden card.");
        }

        view.Focus();
        view.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.A, KeyModifiers = KeyModifiers.Control });
        Require(!graph.SelectedNodes.Intersect(inside).Any(), "Select all must leave out a hidden level.");
        graph.SelectNode(null);
        Marquee(test, new Point(20, 20), new Point(1100, 700));
        Require(graph.SelectedNodes.ToHashSet().SetEquals(graph.Nodes), $"The frame selected {graph.SelectedNodes.Count} nodes of {graph.Nodes.Count}.");
        Require(!inside.Any(node => node.IsSelected), "The frame must not select nodes of a hidden level.");

        // A wire that is pulled out of a pin.
        var number = graph.Nodes.Single(node => node.Id != test.Group);
        var source = test.Shown().Single(card => card.DataContext == number);
        var pin = source.GetVisualDescendants().OfType<Control>().First(control => control.Tag is GraphOutputPortDefinition or "OutputPort" && control.IsEffectivelyVisible);
        var pointer = new Avalonia.Input.Pointer(9364, PointerType.Mouse, true);
        var at = pin.TranslatePoint(new Point(pin.Bounds.Width / 2, pin.Bounds.Height / 2), window)!.Value;
        pin.RaiseEvent(new PointerPressedEventArgs(pin, pointer, window, at, 0,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        var targets = (ValueTuple<Button, GraphNodeViewModel, string?>[])typeof(GraphNodeView)
            .GetField("_connectionTargets", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(source)!;
        Require(targets.All(target => graph.Nodes.Contains(target.Item2)), "A wire must not reach a card of a hidden level.");
        pointer.Capture(null);
        Require(view.FindDropContainer(new Point(200, 200), []) is not { } container || graph.Nodes.Contains(container), "A card must not fall into a hidden group.");
        Require(graph.Connections.Count == 0, "The wires of a hidden level must not be in the open one.");
    }

    private static void Marquee(Fixture test, Point from, Point to)
    {
        var background = test.View.FindControl<Border>("GraphBackground")!;
        var canvas = test.View.FindControl<Grid>("GraphCanvas")!;
        Point At(Point place) => canvas.TranslatePoint(place + new Point(test.View.OriginX, test.View.OriginY), test.Window)!.Value;
        var pointer = new Avalonia.Input.Pointer(9365, PointerType.Mouse, true);
        background.RaiseEvent(new PointerPressedEventArgs(background, pointer, test.Window, At(from), 0,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        background.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, background, pointer, test.Window, At(to), 1,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
        background.RaiseEvent(new PointerReleasedEventArgs(background, pointer, test.Window, At(to), 2,
            new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
    }

    // Whatever happens while a level is hidden: when it opens again, it looks as in a window that opens now.
    private static void ChangesWhileHidden()
    {
        void Check(string what, Action<Fixture> change, NodeDefinitionCatalog? definitions = null)
        {
            using var test = new Fixture(definitions: definitions);
            test.Enter();
            test.Back();
            change(test);
            test.Pump();
            test.Enter();
            var (texts, picture) = (Texts(test.View), GraphDebugTools.Capture(test.View));
            var cards = test.Shown().Select(card => card.DataContext).ToHashSet();
            Require(cards.SetEquals(test.Graph.Nodes), $"After {what} the cards are of other nodes than the graph.");
            var fresh = Open(test.Graph);
            test.Window.Content = fresh;
            test.Pump();
            Require(texts.SequenceEqual(Texts(fresh)), $"After {what} a level that comes back shows other texts than a new window:\n" +
                string.Join(" | ", texts.Except(Texts(fresh))) + "\nand not\n" + string.Join(" | ", Texts(fresh).Except(texts)));
            SamePicture(GraphDebugTools.Capture(fresh), picture, $"After {what} a level that comes back does not look as in a new window.");
        }

        static JsonElement Number(double value) => JsonSerializer.SerializeToElement(value);
        static void SetInside(Fixture test, double value)
        {
            var inner = test.Graph.OpenInlineGraph(test.Graph.GetNode(test.Group));
            var node = inner.Nodes.First(item => item.Definition.Kind == GraphNodeKind.Float);
            inner.SetParameter(node, node.Definition.Parameters[0].Id, Number(value));
        }
        Check("nothing", _ => { });
        Check("an edit in another view of the group", test => SetInside(test, 7.25));
        Check("an edit and its undo", test => { SetInside(test, 7.25); test.Pump(); Require(test.Graph.History.Undo(), "Undo failed."); });
        Check("an edit, undo and redo", test =>
        {
            SetInside(test, 7.25);
            Require(test.Graph.History.Undo() && test.Graph.History.Redo(), "Undo and redo failed.");
        });
        Check("a new snapshot of the graph, as agents make it", test =>
        {
            var whole = test.Graph.CreateSnapshot();
            var group = whole.Nodes.Single(node => node.Id == test.Group);
            var child = group.ChildGraph! with { Nodes = [.. group.ChildGraph.Nodes.Select(node => node with { Name = "Named by an agent" })] };
            test.Graph.RestoreSnapshotForCommand(whole with { Nodes = [.. whole.Nodes.Select(node => node == group ? group with { ChildGraph = child } : node)] });
        });

        var localization = LocalizationService.Shared;
        var (language, nodeLanguage) = (localization.SelectedLanguage, localization.SelectedNodeLanguage);
        try
        {
            Check("another language", _ =>
            {
                var next = localization.Languages.First(item => item != localization.SelectedLanguage);
                (localization.SelectedLanguage, localization.SelectedNodeLanguage) = (next, next);
            });
        }
        finally { (localization.SelectedLanguage, localization.SelectedNodeLanguage) = (language, nodeLanguage); }

        var themes = new ThemeSettingsService();
        var theme = themes.Current;
        try { Check("another theme and font size", _ => themes.Apply(theme with { ColorScheme = theme.ColorScheme == ThemeSettingsService.Moonstone ? ThemeSettingsService.SmokyQuartz : ThemeSettingsService.Moonstone, FontSize = 18 })); }
        finally { themes.Apply(theme); }

        var precision = MathPrecision.Current;
        try
        {
            Check("another precision of the project", test =>
            {
                MathPrecision.Current = precision == MathPrecision.Exact ? MathPrecision.Fast : MathPrecision.Exact;
                test.Graph.RefreshMathPrecision();
            });
        }
        finally { MathPrecision.Current = precision; }

        using var definitions = new NodeDefinitionCatalog(new TeamProfilesService());
        Check("the node library was read again", _ => definitions.Refresh(), definitions);
    }

    private static void OldestLevelsGo()
    {
        using var test = new Fixture();
        test.Enter();
        test.Back();
        var kept = test.Cards.HiddenCards;
        Require(kept > 0, "The level must be kept.");
        test.Cards.MostHiddenCards = kept - 1;
        test.Enter();
        test.Back();
        Require(test.Cards.HiddenCards <= kept - 1 && test.Shown().Length == 2, $"{test.Cards.HiddenCards} hidden cards are kept, and the limit is {kept - 1}.");
        Require(!test.All().Except(test.Shown()).Any(card => card.DataContext is GraphNodeViewModel { IsComment: false }), "The cards of a level that is not kept must leave the window.");
        test.Enter();
        Require(test.Shown().Length == test.Graph.Nodes.Count, "A level that was not kept must open again.");
    }

    // Each control costs time and memory in each card of each graph. Who adds one here should know it.
    private static void SizeOfACard()
    {
        using var test = new Fixture();
        test.Enter();
        foreach (var (kind, most) in new[] { (GraphNodeKind.Float, 64), (GraphNodeKind.Add, 82), (GraphNodeKind.Comment, 52) })
        {
            var controls = Controls(test.Shown().First(card => ((GraphNodeViewModel)card.DataContext!).Definition.Kind == kind));
            Console.WriteLine($"  a card of {kind.Value} has {controls} controls");
            Require(controls <= most, $"A card of {kind.Value} has {controls} controls, more than {most}: a part that most cards do not show belongs into a LazyPart.");
        }
    }

    private static int Controls(GraphNodeView card) => card.GetVisualDescendants().Count();
    private static string[] Texts(GraphEditorView view) => [.. view.GetVisualDescendants().OfType<GraphNodeView>().Where(card => card.IsEffectivelyVisible)
        .SelectMany(card => card.GetVisualDescendants()).Where(part => part.IsEffectivelyVisible)
        .Select(part => part switch { TextBlock text => text.Text, TextBox box => box.Text, _ => null }).OfType<string>()];

    // Without scroll bars: the canvas grows with every level that was open, and their size tells it.
    private static GraphEditorView Open(GraphWorkspaceViewModel graph)
    {
        var view = new GraphEditorView { DataContext = graph };
        var scroll = view.FindControl<ScrollViewer>("GraphScrollViewer")!;
        scroll.HorizontalScrollBarVisibility = scroll.VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Hidden;
        return view;
    }

    private static void SamePicture(byte[] expected, byte[] picture, string message)
    {
        if (expected.SequenceEqual(picture)) return;
        var folder = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!;
        File.WriteAllBytes(Path.Combine(folder, "card-layer-expected.png"), expected);
        File.WriteAllBytes(Path.Combine(folder, "card-layer.png"), picture);
        throw new InvalidOperationException($"{message} See card-layer.png and card-layer-expected.png in {folder}.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
