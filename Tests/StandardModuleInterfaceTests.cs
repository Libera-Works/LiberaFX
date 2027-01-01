using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

internal static class StandardModuleInterfaceTests
{
    public static void Run(string directory)
    {
        Directory.CreateDirectory(directory);
        _ = new ThemeSettingsService();
        var profiles = new TeamProfilesService(Path.Combine(directory, "profiles.json"));
        using var catalog = new GroupAssetCatalog(profiles);
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
        var active = new ActiveGraphProvider(workspace);
        var list = new NodeCatalogView { DataContext = new NodeCatalogViewModel(active, catalog) };
        var editor = new GraphEditorView { DataContext = workspace };
        var pane = new NodePropertiesPaneViewModel(active);
        var inspector = new NodePropertiesView { DataContext = pane };
        var blur = new Button { Content = "Commit" };
        var right = new Grid { RowDefinitions = new("*,Auto") };
        right.Children.Add(inspector);
        Grid.SetRow(blur, 1);
        right.Children.Add(blur);
        var content = new Grid { ColumnDefinitions = new("260,*,380") };
        content.Children.Add(list);
        Grid.SetColumn(editor, 1); content.Children.Add(editor);
        Grid.SetColumn(right, 2); content.Children.Add(right);
        var window = new Window { Width = 1500, Height = 920, Content = content };
        var text = LocalizationService.Shared;
        var language = text.SelectedLanguage;
        var nodeLanguage = text.SelectedNodeLanguage;
        window.Show();
        window.Activate();
        try
        {
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == "en");
            Pump(window);
            // The list is made anew whenever another graph allows other nodes: making every row took a second each time.
            var nodes = (NodeCatalogViewModel)list.DataContext!;
            var last = nodes.Groups[^1].Nodes[^1];
            int Made() => list.GetVisualDescendants().OfType<Border>().Count(control => control.DataContext is NodeCatalogEntryViewModel && control.Tag is string);
            Require(nodes.Rows.Count > 200 && Made() is > 5 and < 80, $"The node list must make only the rows in sight, not {Made()} of {nodes.Rows.Count}.");
            var scroll = list.GetVisualDescendants().OfType<ScrollViewer>().First(viewer => viewer.GetVisualDescendants().OfType<VirtualizingStackPanel>().Any());
            scroll.ScrollToEnd(); Pump(window); scroll.ScrollToEnd(); Pump(window);
            Require(list.GetVisualDescendants().OfType<Border>().Any(control => control.DataContext == last), "The end of the node list must be reached by scrolling.");
            // The unified Billboard: the Spherical and Tree Billboard modules are legacy and no longer creatable.
            list.GetVisualDescendants().OfType<TextBox>().Single().Text = "Billboard";
            Pump(window);
            var row = list.GetVisualDescendants().OfType<Border>().Single(control =>
                control.DataContext is NodeCatalogEntryViewModel { GroupAssetId: not null, CanCreate: true } &&
                control.Tag is string identifier && identifier.StartsWith(NodeCatalogEntryViewModel.GroupPrefix));
            Drag(window, row, editor);
            Pump(window);
            Require(workspace.Nodes.Count == 1, "Dragging the actual standard-library search row must insert one ordinary Group.");
            var group = workspace.Nodes.Single();
            var id = group.Id;
            var assetId = group.GroupAsset!.Id;
            workspace.SelectNode(group);
            Pump(window);
            Require(pane.IsStandardGroup && pane.Parameters.Count == 9 && !pane.CanCloneGroup,
                "A fresh project's actual inspector must show nine published fields and disable cloning without a project library.");
            var view = editor.GetVisualDescendants().OfType<GraphNodeView>().Single();
            Require(view.GetVisualDescendants().OfType<Border>().Count(border => border.Tag is GraphOutputPortDefinition) == 2,
                "World Matrix and Valid must be actual visible output pins.");
            var target = group.ChildGraph!.ExposedItems!.Single(item => item.Name == "Target");
            var metadata = catalog.Metadata(assetId)!.Parameters.Single(item => item.ItemId == target.Id);
            var parameter = pane.Parameters.Single(item => item.Description == text.Get(metadata.DescriptionKey));
            var host = inspector.GetVisualDescendants().OfType<ParameterEditorHost>()
                .Single(item => ReferenceEquals(item.DataContext, parameter));
            var box = host.GetVisualDescendants().OfType<TextBox>().First();
            Click(box, window);
            box.SelectAll();
            InProcessInput.TypeText(window, "2");
            Pump(window);
            Click(blur, window);
            Require(workspace.GetNode(id).GroupOverrides?.Single().Components.Single().Value?.EnumerateArray().First().GetDouble() == 2,
                "Editing the real locked standard-Group inspector must change its instance Target, not the shared asset.");
            Require(workspace.History.Undo() && workspace.History.Redo(), "Actual inspector edits must Undo/Redo.");
            Capture("standard-library-en.png");
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "ja");
            Pump(window);
            Require(pane.Parameters.Any(item => item.Description == text.Get(metadata.DescriptionKey)) &&
                list.GetVisualDescendants().OfType<TextBlock>().Any(item => item.Text == "Billboard"),
                "The module name must stay English while parameter descriptions switch to Japanese.");
            Capture("standard-library-ja.png");
            Require(profiles.Save(null, "Isolated module review", Path.Combine(directory, "project-library")), profiles.Status);
            Pump(window);
            var clone = inspector.GetVisualDescendants().OfType<Button>().Single(button =>
                ReferenceEquals(button.Command, pane.CloneGroupCommand) && button.IsEffectivelyVisible);
            new ButtonAutomationPeer(clone).GetProvider<IInvokeProvider>()!.Invoke();
            Pump(window);
            Require(workspace.GetNode(id).GroupAsset?.Id != assetId &&
                workspace.EnterGraph(workspace.GetNode(id)), "The actual Clone button must produce an editable independent project asset.");
            File.WriteAllText(Path.Combine(directory, "module-ui-observations.json"), JsonSerializer.Serialize(new
            {
                nativeSearchDragDrop = true, visibleMatrixAndValidPins = true, publishedFields = 9,
                lockedInstanceEditable = true, undoRedo = true, localizedSearchAndDescriptions = true,
                explicitClone = true
            }));
        }
        finally
        {
            text.SelectedNodeLanguage = nodeLanguage;
            text.SelectedLanguage = language;
            window.Close();
        }

        void Capture(string name)
        {
            Pump(window);
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
            bitmap.Render(window);
            bitmap.Save(Path.Combine(directory, name), PngBitmapEncoderOptions.Default);
        }
    }

    // Drags without the OS cursor: the row receives real Avalonia pointer events (press, move past the drag
    // threshold), whose DragStarter seam captures the DataTransfer the catalog would hand to the OS drag loop;
    // the editor then receives that transfer as DragOver and Drop events.
    private static void Drag(Window window, Control source, GraphEditorView target)
    {
        DataTransfer? sent = null;
        var previous = NodeCatalogView.DragStarter;
        NodeCatalogView.DragStarter = (_, transfer) => { sent = transfer; return Task.CompletedTask; };
        try
        {
            var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
            var from = source.TranslatePoint(new Point(source.Bounds.Width / 2, source.Bounds.Height / 2), window) ?? default;
            source.RaiseEvent(new PointerPressedEventArgs(source, pointer, window, from, 1,
                new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
            for (var step = 1; step <= 4; step++)
                source.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, source, pointer, window,
                    from + new Vector(step * 4, step * 2), (ulong)(1 + step),
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
            Require(sent is not null, "Moving the pressed catalog row past the threshold must start a drag.");
            Require(sent!.TryGetText() is { } text && text.StartsWith(NodeCatalogEntryViewModel.GroupPrefix),
                "The catalog row must drag its Group asset identifier.");
            source.RaiseEvent(new PointerReleasedEventArgs(source, pointer, window, from, 10,
                new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
        }
        finally { NodeCatalogView.DragStarter = previous; }

        var canvas = target.GetVisualDescendants().OfType<Control>().First(control => control.Name == "GraphCanvas");
        var drop = canvas.TranslatePoint(new Point(canvas.Bounds.Width * 0.4, canvas.Bounds.Height * 0.35), canvas) ?? default;
        var over = MakeDragEvent(DragDrop.DragOverEvent, canvas, sent!, drop);
        canvas.RaiseEvent(over);
        Require(over.DragEffects == DragDropEffects.Copy, "The editor must accept the dragged standard-library Group.");
        canvas.RaiseEvent(MakeDragEvent(DragDrop.DropEvent, canvas, sent!, drop));
    }

    // DragEventArgs has no public constructor: build it the way Avalonia's own drag manager does.
    private static DragEventArgs MakeDragEvent(RoutedEvent<DragEventArgs> routed, Interactive target, DataTransfer data, Point point)
    {
        var constructor = typeof(DragEventArgs).GetConstructors(System.Reflection.BindingFlags.Instance |
            System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.NonPublic).Single();
        var arguments = constructor.GetParameters().Select<System.Reflection.ParameterInfo, object>(parameter =>
            parameter.ParameterType == typeof(RoutedEvent) || parameter.ParameterType == typeof(RoutedEvent<DragEventArgs>) ? routed :
            parameter.ParameterType.IsAssignableFrom(typeof(DataTransfer)) ? data :
            parameter.ParameterType == typeof(Interactive) || parameter.ParameterType == typeof(object) ? target :
            parameter.ParameterType == typeof(Point) ? point :
            parameter.ParameterType == typeof(KeyModifiers) ? KeyModifiers.None :
            parameter.ParameterType == typeof(DragDropEffects) ? DragDropEffects.Copy :
            throw new InvalidOperationException("Unexpected DragEventArgs constructor parameter " + parameter)).ToArray();
        return (DragEventArgs)constructor.Invoke(arguments);
    }

    private static void Pump(Window window)
    {
        var frame = new DispatcherFrame();
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
        timer.Tick += (_, _) => { timer.Stop(); frame.Continue = false; };
        timer.Start();
        Dispatcher.UIThread.PushFrame(frame);
        window.UpdateLayout();
    }

    private static void Click(Control control, Window window) => InProcessInput.Click(control, window);
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
