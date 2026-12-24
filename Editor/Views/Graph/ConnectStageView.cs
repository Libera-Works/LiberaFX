using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

/// <summary>
/// The stage Connect in the Flow of a CPU or a GPU particle (#469): its Topology and Constraint cards in the order they run,
/// "+" to add one, dragging or the context menu to move one. A Constraint whose links are not above it says why and has a
/// button for the way out. Every action is one undo step (GraphWorkspaceViewModel.Connect.cs); the Flow builds the view again.
/// </summary>
public sealed class ConnectStageView : Border
{
    private readonly GraphWorkspaceViewModel _document;
    private readonly IReadOnlyList<Guid> _parentPath;
    private readonly GraphNodeSnapshot _particle;
    private readonly StackPanel _list = new() { Spacing = 8 };
    private readonly List<Border> _cards = [];
    private readonly Action<Guid> _open;
    private Border? _dragged;
    private Point _start;
    private bool _dragging;

    /// <summary>What the view shows of a particle; the Flow of a GPU particle builds it again when this changes.</summary>
    internal static string Signature(GraphNodeSnapshot? particle) => particle is null ? "" : string.Join("|", ParticleConnect.Cards(particle).Select(card =>
        $"{card.Id}:{Detail(card)}:{(card.Kind == GraphLayers.ParticleConstraintKind ? ParticleConnect.Check(particle, card) : default)}"));

    /// <param name="open">Opens the graph of a card.</param>
    /// <param name="notDrawn">What a checked renderer does not draw inside a card (#391).</param>
    public ConnectStageView(GraphWorkspaceViewModel graph, IReadOnlyList<Guid> parentPath, Guid particleId, string title, Action<Guid> open,
        Func<GraphNodeSnapshot, (NotDrawnState? State, Action Open)>? notDrawn = null)
    {
        _document = graph.Document;
        _parentPath = parentPath;
        _open = open;
        Name = "ConnectStage";
        Classes.Add("flow-target-group");
        var text = LocalizationService.Shared;
        _particle = graph.ParticleAt(parentPath, particleId) ?? throw new ArgumentException("The particle is not in that graph.", nameof(particleId));
        var cards = ParticleConnect.Cards(_particle);
        var panel = new StackPanel { Spacing = 10 };
        panel.Children.Add(new StackPanel
        {
            Spacing = 6,
            Children =
            {
                new TextBlock { Text = title, FontWeight = FontWeight.SemiBold, FontSize = 16 },
                Muted(text.Get(cards.Count == 0 ? "Particle.Connect.Empty" : "Particle.Connect.Detail"))
            }
        });
        for (var index = 0; index < cards.Count; index++)
        {
            if (index > 0) _list.Children.Add(Arrow());
            var card = Card(cards[index], index, cards.Count, notDrawn?.Invoke(cards[index]) ?? default);
            _cards.Add(card);
            _list.Children.Add(card);
        }
        panel.Children.Add(_list);
        var add = new Button { Name = "AddConnectCard", Content = text.Get("Particle.Connect.Add"), IsEnabled = !_document.IsReadOnly, HorizontalAlignment = HorizontalAlignment.Left };
        add.Click += (_, _) =>
        {
            var menu = new MenuFlyout();
            foreach (var kind in new[] { GraphLayers.ParticleTopologyKind, GraphLayers.ParticleConstraintKind })
            {
                var item = new MenuItem { Header = text.Get(TitleKey(kind)), Tag = kind };
                item.Click += (_, _) => Run(() => _document.AddConnectCard(_parentPath, _particle.Id, kind));
                menu.Items.Add(item);
            }
            add.Flyout = menu;
            menu.ShowAt(add);
        };
        panel.Children.Add(add);
        Child = panel;
    }

    private static string TitleKey(GraphNodeKind kind) => kind == GraphLayers.ParticleTopologyKind ? "Particle.Topology.Title" : "Particle.Constraint.Title";

    private static string Detail(GraphNodeSnapshot card)
    {
        var text = LocalizationService.Shared;
        if (card.Kind == GraphLayers.ParticleTopologyKind)
        {
            var names = ParticleConnect.Names(card);
            if (names.Count > 0) return text.Get("Particle.Topology.Names", string.Join(", ", names.Select(name => "◆ " + name)));
            var rules = new[] { TopologyLayer.TrailKind, TopologyLayer.ChainKind, TopologyLayer.SpatialKind }.Select(kind => GraphNodeDefinition.Find(kind)!);
            return text.Get("Particle.Topology.Empty", string.Join(", ", rules.Select(rule => text.GetNodeLabel(rule.DisplayNameKey, rule.Name))));
        }
        if (ParticleConnect.Solver(card) is null) return text.Get("Particle.Constraint.Empty");
        var links = string.Join(", ", ParticleConnect.Links(card).Select(name => "◆ " + name));
        return text.Get("Particle.Constraint.Summary", links.Length > 0 ? links : "—",
            card.ChildGraph!.Nodes.Count(node => CpuParticleSchema.Name(node.Kind) == ParticleConnect.ShapeKind));
    }

    /// <summary>Who uses the ◆ of a Topology card, where a Constraint is in play.</summary>
    private string? Use(GraphNodeSnapshot topology, int index)
    {
        var cards = ParticleConnect.Cards(_particle);
        var names = ParticleConnect.Names(topology);
        var text = LocalizationService.Shared;
        if (cards.Skip(index + 1).Any(card => ParticleConnect.Links(card).Any(names.Contains))) return text.Get("Particle.Topology.UsedBelow");
        return names.Count > 0 && cards.Take(index).Any(card => card.Kind == GraphLayers.ParticleConstraintKind) ? text.Get("Particle.Topology.AfterConstraint") : null;
    }

    private Border Card(GraphNodeSnapshot card, int index, int count, (NotDrawnState? State, Action? Open) notDrawn)
    {
        var text = LocalizationService.Shared;
        var title = text.Get(TitleKey(card.Kind));
        var heading = new DockPanel();
        if (notDrawn.State is { IsNotDrawn: true } state)
        {
            var mark = new NotDrawnMark { State = state };
            mark.Open += (_, _) => notDrawn.Open?.Invoke();
            DockPanel.SetDock(mark, Avalonia.Controls.Dock.Left);
            heading.Children.Add(mark);
        }
        heading.Children.Add(new TextBlock { Text = title, FontWeight = FontWeight.SemiBold, FontSize = 16, VerticalAlignment = VerticalAlignment.Center });
        var content = new StackPanel { Spacing = 8, Children = { heading, new TextBlock { Text = Detail(card), TextWrapping = TextWrapping.Wrap } } };
        if (card.Kind == GraphLayers.ParticleTopologyKind && Use(card, index) is { } use) content.Children.Add(Muted(use));
        var actions = new WrapPanel { Orientation = Orientation.Horizontal };
        void Action(string name, string label, Action run)
        {
            var button = new Button { Name = name, Content = label, Tag = card.Id, Margin = new Thickness(0, 0, 8, 0) };
            AutomationProperties.SetName(button, $"{title}: {label}");
            button.Click += (_, _) => run();
            actions.Children.Add(button);
        }
        Action("OpenConnectCard", text.Get("Layers.EditGraph"), () => _open(card.Id));
        if (card.Kind == GraphLayers.ParticleConstraintKind && ParticleConnect.Check(_particle, card) is { Problem: not ParticleConnect.Problem.None } check)
        {
            var problem = new TextBlock { Name = "ConnectProblem", Text = text.Get("Particle.Connect.Problem." + check.Problem, "◆ " + check.Topology), TextWrapping = TextWrapping.Wrap };
            problem.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectErrorBrush"));
            content.Children.Add(problem);
            if (!_document.IsReadOnly && check.Problem is ParticleConnect.Problem.NoTopology or ParticleConnect.Problem.Below)
                Action("RepairConstraint", text.Get("Particle.Connect.Repair." + check.Problem), () => Run(() => _document.RepairConstraint(_parentPath, _particle.Id, card.Id)));
        }
        content.Children.Add(actions);
        var border = new Border { Child = content, Tag = card.Id };
        border.Classes.Add("flow-card");
        border.Classes.Add("clickable");
        if (notDrawn.State is { IsNotDrawn: true }) NotDrawnSurface.SetIsGrey(border, true);
        border.DoubleTapped += (_, e) => { if (!OnButton(e.Source)) { e.Handled = true; _open(card.Id); } };
        if (_document.IsReadOnly) return border;
        if (count > 1) ToolTip.SetTip(border, text.Get("Particle.Connect.DragTip"));
        border.ContextRequested += (_, e) =>
        {
            var menu = new ContextMenu();
            void Item(string label, bool enabled, Action run)
            {
                var item = new MenuItem { Header = label, IsEnabled = enabled };
                item.Click += (_, _) => Run(run);
                menu.Items.Add(item);
            }
            Item(text.Get("DrawOrder.MoveUp"), index > 0, () => Move(card.Id, index - 1));
            Item(text.Get("DrawOrder.MoveDown"), index + 1 < count, () => Move(card.Id, index + 1));
            menu.Items.Add(new Separator());
            Item(text.Get("Cpu.Flow.RemoveRenderer"), true, () => _document.RemoveConnectCard(_parentPath, _particle.Id, card.Id));
            border.ContextMenu = menu;
            menu.Open(border);
            e.Handled = true;
        };
        border.PointerPressed += (_, e) =>
        {
            if (count < 2 || !e.GetCurrentPoint(border).Properties.IsLeftButtonPressed || OnButton(e.Source)) return;
            (_dragged, _start, _dragging) = (border, e.GetPosition(_list), false);
        };
        border.PointerMoved += (_, e) =>
        {
            if (_dragged != border) return;
            if (!e.GetCurrentPoint(_list).Properties.IsLeftButtonPressed) { EndDrag(); return; }
            var at = e.GetPosition(_list);
            if (_dragging || Math.Abs(at.X - _start.X) <= 6 && Math.Abs(at.Y - _start.Y) <= 6) return;
            _dragging = true;
            CardDrag.Begin(border);
            e.Pointer.Capture(border);
        };
        border.PointerCaptureLost += (_, _) => EndDrag();
        border.PointerReleased += (_, e) =>
        {
            var moved = _dragging && _dragged == border;
            var y = e.GetPosition(_list).Y;
            EndDrag();
            if (!moved) return;
            e.Pointer.Capture(null);
            e.Handled = true;
            // The card whose lower edge the pointer has not passed takes the place; below all of them it is the last one.
            var target = _cards.FindIndex(item => y <= item.Bounds.Bottom);
            Run(() => Move(card.Id, target < 0 ? count - 1 : target));
        };
        return border;
    }

    private void Move(Guid card, int index) => _document.MoveConnectCard(_parentPath, _particle.Id, card, index);

    private void Run(Action action) => _document.RunAuthoringAction(action);

    private void EndDrag()
    {
        if (_dragging && _dragged is { } card) CardDrag.End(card);
        (_dragged, _dragging) = (null, false);
    }

    private static bool OnButton(object? source) => source is Visual visual && visual.GetSelfAndVisualAncestors().TakeWhile(item => item is not ConnectStageView).OfType<Button>().Any();

    private static TextBlock Muted(string value)
    {
        var block = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap };
        block.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        return block;
    }

    private static TextBlock Arrow()
    {
        var arrow = Muted("↓");
        arrow.FontSize = 20;
        arrow.HorizontalAlignment = HorizontalAlignment.Center;
        return arrow;
    }
}
