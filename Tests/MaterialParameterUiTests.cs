using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

// #300: the material parameter lists of the editor. Settings adds and retires (--material-parameters-ui [capture folder]);
// the Inspector shows the list for an Engine Material, picks names on a Render Output and says which renderers cannot pass any.
internal static class MaterialParameterUiTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Material parameter editor: " + message);
    }

    public static void Run(string? captureDirectory)
    {
        Inspector(captureDirectory);
        Settings(captureDirectory);
        Console.WriteLine("PASS material parameter lists of the editor");
    }

    // #367: Settings ▸ Project ▸ Shared Names adds a name and says which attributes are converted.
    private static void SharedNames(SettingsWindow settings, MainViewModel model, string? captureDirectory)
    {
        settings.FindControl<TabControl>("SettingsTabs")!.SelectedItem = settings.FindControl<TabItem>("SharedNamesTab");
        void Add(string name, string attributes)
        {
            settings.FindControl<TextBox>("SharedNameName")!.Text = name;
            settings.FindControl<TextBox>("SharedNameAttributes")!.Text = attributes;
            settings.FindControl<Button>("AddSharedNameButton")!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
        }
        IReadOnlyList<SharedPointName> List() => model.TeamProfiles.Active.EffectiveSharedPointNames;
        string? Told() => settings.FindControl<TextBlock>("SharedNameError")!.Text;
        Add("Hero/Arrows", "Velocity:Float");
        Require(List().Count == 0 && Told()!.Contains("'Velocity'"), "a converted name with another type is refused: " + Told());
        Add("Hero/Arrows", "Velocity, Heat:Float");
        Require(List() is [{ Name: "Hero/Arrows", Attributes: [{ Type: "Float3" }, _] }] && SharedPointNames.Current.Count == 1 && Told() == "", "the name is added, and the compiler has it: " + Told());
        settings.UpdateLayout();
        Require(settings.FindControl<StackPanel>("SharedNameRows")!.GetVisualDescendants().OfType<TextBlock>().Any(item => item.Text == "Velocity:Float3, Heat:Float"), "the row lists the attributes");
        Require(settings.FindControl<TextBlock>("SharedNamesFixed")!.Text!.Contains("Velocity"), "the page says which names are converted");
        Capture(settings, captureDirectory, "settings-shared-names");
    }

    private static string[] Names(Control view) => view.GetVisualDescendants().OfType<SelectableTextBlock>().Select(item => item.Text ?? "").ToArray();

    private static void Inspector(string? captureDirectory) => MaterialParameterFixtures.With(MaterialParameterFixtures.Project, () =>
    {
        Show(RenderGraph("CpuParticleSpriteDraw"), RenderGraphSchema.OutputKind, (graph, node, view, window) =>
        {
            var list = view.GetVisualDescendants().OfType<MaterialParametersView>().Single();
            var names = Names(list);
            Require(names.Contains("libera.params/Color") && names.Contains("studio.params/Glow") && names.Contains("studio.params/Rim"),
                "both lists show on a Render Output: " + string.Join(", ", names));
            var boxes = list.GetVisualDescendants().OfType<CheckBox>().ToArray();
            Require(boxes.Length == 5, "a Sprite Renderer picks from the two world ports and the project's three; LIBERA FX's others are always passed (" + boxes.Length + ")");
            boxes[1].IsChecked = true;
            Dispatcher.UIThread.RunJobs();
            Require(MaterialParameterPins.Text(node().Parameters) == "studio.params/Glow", "the box writes the name: " + MaterialParameterPins.Text(node().Parameters));
            Require(node().Definition.InputPorts!.Any(port => port.Id == MaterialParameterPins.PinId("studio.params/Glow")), "the name has a pin");
            Capture(window, captureDirectory, "render-output-parameters");
            graph.History.Undo();
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            Require(MaterialParameterPins.Text(node().Parameters) == "" && view.GetVisualDescendants().OfType<MaterialParametersView>().Single()
                .GetVisualDescendants().OfType<CheckBox>().All(box => box.IsChecked != true), "Undo clears the box");
        });
        Show(RenderGraph("CpuParticleModelDraw"), RenderGraphSchema.OutputKind, (_, _, view, _) =>
            Require(view.GetVisualDescendants().OfType<CheckBox>().Count(box => Equals(box.Content, LocalizationService.Shared.Get("MaterialParameters.Pass"))) == 6,
                "a Model Renderer picks from the project's three, ParticleTime and the two world ports"));
        Show(RenderGraph("CpuParticleMetaballRenderer"), RenderGraphSchema.OutputKind, (_, _, view, _) =>
            Require(!view.GetVisualDescendants().OfType<MaterialParametersView>().Any() && view.GetVisualDescendants().OfType<TextBlock>()
                .Any(text => text.Text == LocalizationService.Shared.Get("MaterialParameters.CannotCarry")), "a Metaball Renderer says it cannot pass any"));
        foreach (var item in LiberaMaterialParameters.Items)
            Require(LocalizationService.Shared.Get("MaterialParameters.Own." + item.Parameter.Name + ".Lanes").Split('|').Length == 4,
                "libera.params/" + item.Parameter.Name + " has its meaning and four lanes in the translations");
        var material = new GraphSnapshot([Node("EngineMaterial")], []);
        Show(material, "EngineMaterial", (_, _, view, window) =>
        {
            var expander = view.GetVisualDescendants().OfType<Expander>().Single(item => item.Content is MaterialParametersView);
            expander.IsExpanded = true;
            window.UpdateLayout();
            Require(Names(view).Length == LiberaMaterialParameters.Items.Count + 3 &&
                !view.GetVisualDescendants().OfType<CheckBox>().Any(box => Equals(box.Content, LocalizationService.Shared.Get("MaterialParameters.Pass"))),
                "an Engine Material shows both lists read-only");
            Require(view.GetVisualDescendants().OfType<IconButton>().Any(button => Equals(ToolTip.GetTip(button), LocalizationService.Shared.Get("MaterialParameters.Copy"))),
                "each name can be copied");
            Capture(window, captureDirectory, "engine-material-parameters");
        });
        return 0;
    });

    private static void Settings(string? captureDirectory)
    {
        var before = MaterialParameterList.Current;
        var model = new MainViewModel();
        var project = Path.Combine(Path.GetTempPath(), "libera-material-parameters-" + Guid.NewGuid().ToString("N") + ".lfxsettings");
        var original = model.TeamProfiles.Active.Id;
        SettingsWindow? settings = null;
        Guid? mine = null;
        try
        {
            Require(model.TeamProfiles.Save(null, "Material parameters", string.Empty), "a project: " + model.TeamProfiles.Status);
            mine = model.TeamProfiles.Active.Id;
            Require(model.TeamProfiles.SetProjectSettingsFile(mine.Value, project), "its settings file: " + model.TeamProfiles.Status);
            settings = new SettingsWindow { DataContext = model };
            settings.Show();
            settings.FindControl<TabControl>("SettingsTabs")!.SelectedItem = settings.FindControl<TabItem>("MaterialParametersTab");
            Dispatcher.UIThread.RunJobs();
            T Find<T>(string name) where T : Control => settings.FindControl<T>(name) ?? throw new InvalidOperationException(name);
            void Add(string owner, string name, string lanes = "", string defaults = "")
            {
                if (Find<TextBox>("MaterialParameterOwner").IsEnabled) Find<TextBox>("MaterialParameterOwner").Text = owner;
                Find<TextBox>("MaterialParameterName").Text = name;
                Find<TextBox>("MaterialParameterMeaning").Text = "For the test";
                Find<TextBox>("MaterialParameterLanes").Text = lanes;
                Find<TextBox>("MaterialParameterDefault").Text = defaults;
                Find<Button>("AddMaterialParameterButton").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Dispatcher.UIThread.RunJobs();
            }
            string Told() => Find<TextBlock>("MaterialParameterError").Text + " " + model.TeamProfiles.Status;
            MaterialParameterList List() => model.TeamProfiles.Active.Settings.EffectiveMaterialParameters;

            Add("libera", "Glow");
            Require(List().Parameters.Count == 0, "the owner 'libera' is refused");
            Add("studio", "Glow", "red, green, blue, strength", "0, 0, 0, 1");
            Require(List() is { Owner: "studio", Parameters: [{ Name: "Glow", Lanes: ["red", "green", "blue", "strength"], Default: [0, 0, 0, 1] }] }, "Glow is added: " + Told());
            Require(!Find<TextBox>("MaterialParameterOwner").IsEnabled, "the owner is fixed from then on");
            Add("studio", "Glow");
            Require(List().Parameters.Count == 1 && Told().Contains("Glow"), "a used name is refused by name: " + Told());
            Add("studio", "Heat", "", "1, x");
            Require(List().Parameters.Count == 1 && Told().Contains("Heat"), "a default that is not a number is refused: " + Told());
            Add("studio", "Heat");
            Require(Names(settings).Contains("studio.params/Glow") && Names(settings).Contains("studio.params/Heat"), "the rows show both");
            Capture(settings, captureDirectory, "settings-material-parameters");
            settings.GetVisualDescendants().OfType<Button>().First(button => Equals(button.Content, LocalizationService.Shared.Get("MaterialParameters.Retire")))
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(List() is { Parameters: [{ Name: "Glow", Retired: true }, { Name: "Heat", Retired: false }] }, "Retire keeps the entry: " + Told());
            SharedNames(settings, model, captureDirectory);
        }
        finally
        {
            settings?.Close();
            model.TeamProfiles.Select(original);
            if (mine is { } id) model.TeamProfiles.Remove(id);
            model.DisposeStorageFiles();
            MaterialParameterList.Current = before;
            File.Delete(project);
        }
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);

    private static GraphNodeSnapshot Node(string name)
    {
        var definition = Definition(name);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }

    private static GraphSnapshot RenderGraph(string renderer) => RenderGraphSchema.WithDefault(Node(renderer)).ChildGraph!;

    private static void Show(GraphSnapshot snapshot, string kind, Action<GraphWorkspaceViewModel, Func<GraphNodeViewModel>, NodePropertiesView, Window> check)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(snapshot);
        GraphNodeViewModel Selected() => graph.Nodes.Single(node => node.Definition.Kind.Value == kind || node.Definition.TypeName == kind);
        graph.SelectNode(Selected());
        using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var view = new NodePropertiesView { DataContext = pane };
        var window = new Window { Content = view, Width = 460, Height = 900 };
        try
        {
            window.Show();
            window.UpdateLayout();
            Dispatcher.UIThread.RunJobs();
            check(graph, Selected, view, window);
        }
        finally { window.Close(); }
    }

    private static void Capture(Window window, string? directory, string name)
    {
        if (directory is null) return;
        Directory.CreateDirectory(directory);
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
        bitmap.Render(window);
        bitmap.Save(Path.Combine(directory, name + ".png"), PngBitmapEncoderOptions.Default);
    }
}
