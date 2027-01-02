using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

// Settings ▸ Project ▸ Node Packs (#324, docs/design/node-pack-contract.md, U2): the packs in the active project's node folder, one checkbox
// each. The choice is in the project settings file, so the node lists, the command line and the team follow the same one.
public partial class SettingsWindow
{
    private NodeDefinitionCatalog? _nodePacksCatalog;
    // The last answer about a DLL that could not be saved; the page is built again at any time, so the card asks for it.
    private (string Pack, string Message)? _nodePackDllFailure;
    private string? _shaderCompilerFailure;

    // The page follows the folder: a pack that is added, repaired or removed shows at once.
    private void ObserveNodePacks(NodeDefinitionCatalog? catalog)
    {
        if (ReferenceEquals(catalog, _nodePacksCatalog)) return;
        if (_nodePacksCatalog is not null) _nodePacksCatalog.Changed -= OnNodePacksCatalogChanged;
        _nodePacksCatalog = catalog;
        if (catalog is not null) catalog.Changed += OnNodePacksCatalogChanged;
    }

    private void OnNodePacksCatalogChanged(object? sender, EventArgs e)
    {
        if (DataContext is MainViewModel model) LoadNodePacks(model.TeamProfiles.Active);
    }

    private void LoadNodePacks(TeamProfile profile)
    {
        NodePacksFolder.Text = profile.NodeDirectory;
        // What is being typed stays when only the folder changed.
        if (!NodePacksOwner.IsKeyboardFocusWithin) NodePacksOwner.Text = profile.Settings.Owner;
        NodePacksOwner.IsEnabled = SaveNodePacksOwnerButton.IsEnabled = TeamProfilesService.OwnerUsers(profile, profile.Settings).Count == 0;
        ShowNodePacks(profile);
    }

    private void ShowNodePacks(TeamProfile profile)
    {
        NodePacksProject.Text = LocalizationService.Shared.Get("NodePacks.Settings.Project", profile.Name);
        NodePackRows.Children.Clear();
        var functions = ProjectNodePacks.Interpreter();
        var problem = ProjectShaderCheck.Run(functions);
        foreach (var found in ProjectNodePacks.Found) NodePackRows.Children.Add(NodePackCard(found, problem));
        NodePacksNone.IsVisible = profile.NodeDirectory.Length > 0 && NodePackRows.Children.Count == 0;
        if (functions.Count > 0 || ShaderCheckCompiler.IsInstalled) NodePackRows.Children.Add(ShaderCompilerCard());
    }

    // #327: LIBERA FX does not ship the compiler that checks shader functions. The page says whether it is there, and one click opens the question.
    private Border ShaderCompilerCard()
    {
        var text = LocalizationService.Shared;
        var rows = new StackPanel { Spacing = 8 };
        var available = ProjectShaderCheck.IsAvailable;
        var state = new TextBlock { Name = "ShaderCompilerState", TextWrapping = TextWrapping.Wrap, Text = available ? text.Get("NodePacks.Compiler.Here", $"{ShaderCheckCompiler.Product} {ShaderCheckCompiler.Version}")
            : text.Get(ShaderCheckCompiler.IsSupported ? "NodePacks.Compiler.Missing" : "NodePacks.Compiler.NotSupported") };
        state.Classes.Add("editor-label");
        rows.Children.Add(state);
        if (_shaderCompilerFailure is { } failure)
            rows.Children.Add(new TextBlock { Text = failure, TextWrapping = TextWrapping.Wrap, Foreground = this.FindResource("EffectErrorBrush") as IBrush ?? Brushes.Red });
        if (ShaderCheckCompiler.IsSupported)
        {
            var button = new Button { Name = available ? "ShaderCompilerRemove" : "ShaderCompilerGet", Content = text.Get(available ? "NodePacks.Compiler.Remove" : "NodePacks.Compiler.Get") };
            button.Click += available ? OnRemoveShaderCompilerClick : OnGetShaderCompilerClick;
            rows.Children.Add(button);
        }
        var card = new Border { Padding = new Avalonia.Thickness(8), Child = rows };
        card.Classes.Add("editor-card");
        return card;
    }

    private async void OnGetShaderCompilerClick(object? sender, RoutedEventArgs e) =>
        await RunSettingsActionAsync(async () =>
        {
            _shaderCompilerFailure = null;
            await new ShaderCheckCompilerWindow().ShowDialog<bool>(this);
            if (DataContext is MainViewModel model) ShowNodePacks(model.TeamProfiles.Active);
        }, "Node packs");

    private void OnRemoveShaderCompilerClick(object? sender, RoutedEventArgs e)
    {
        _shaderCompilerFailure = null;
        try { ShaderCheckCompiler.Remove(); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { _shaderCompilerFailure = HandlerFailure.Report(this, error, "Node packs"); }
        if (DataContext is MainViewModel model) ShowNodePacks(model.TeamProfiles.Active);
    }

    private Border NodePackCard(FoundNodePack found, ProjectShaderProblem? problem)
    {
        var text = LocalizationService.Shared;
        var rows = new StackPanel { Spacing = 4 };
        void Label(string value, IBrush? brush = null)
        {
            var label = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap };
            if (brush is null) label.Classes.Add("editor-label"); else label.Foreground = brush;
            rows.Children.Add(label);
        }
        if (found.Pack is { } pack)
        {
            var used = new CheckBox { Content = pack.Id, IsChecked = ProjectNodePacks.IsUsed(pack.Id) };
            AutomationProperties.SetName(used, pack.Id);
            used.Click += (_, _) => UseNodePack(pack.Id, used.IsChecked == true);
            rows.Children.Add(used);
            if (pack.Comment.Length > 0) rows.Children.Add(new TextBlock { Text = pack.Comment, TextWrapping = TextWrapping.Wrap });
            Label(text.Get("NodePacks.Settings.Version", pack.Version));
            Label(text.Get("NodePacks.Settings.Nodes", string.Join(", ", pack.Operators.Select(item => item.Descriptor.DisplayName).Concat(pack.Nodes.Select(node => node.Name[(pack.Id.Length + 1)..])))));
            // #327: the pack is still used; the engine would refuse the effects that call the function.
            if (problem?.Pack == pack.Id)
                Label(problem.Function.Length > 0 ? text.Get("NodePacks.Shader.Error", problem.Function, problem.File, problem.Line, problem.Message)
                    : text.Get("NodePacks.Shader.FileError", problem.File, problem.Line, problem.Message), this.FindResource("EffectErrorBrush") as IBrush ?? Brushes.Red);
            if (pack.Assembly is { } dll && ProjectNodePacks.IsUsed(pack.Id)) AddDll(pack, dll);
        }
        else
        {
            var refused = new TextBlock { Text = text.Get("NodePacks.Settings.Refused") };
            refused.Classes.Add("editor-heading");
            rows.Children.Add(refused);
            Label(found.Error!, this.FindResource("EffectErrorBrush") as IBrush ?? Brushes.Red);
        }
        void AddDll(NodePackFile pack, NodePackAssembly dll)
        {
            var trusted = ProjectNodePacks.IsTrusted(pack);
            var allow = new CheckBox { Content = text.Get("NodePacks.Dll.Allow", dll.Name), IsChecked = trusted };
            AutomationProperties.SetName(allow, text.Get("NodePacks.Dll.Allow", dll.Name));
            allow.Click += OnAllowNodePackDllClick;
            allow.Tag = pack;
            rows.Children.Add(allow);
            var error = this.FindResource("EffectErrorBrush") as IBrush ?? Brushes.Red;
            if (_nodePackDllFailure is { } failure && failure.Pack == pack.Id) Label(failure.Message, error);
            if (!trusted)
            {
                if ((DataContext as MainViewModel)?.NodeDefinitions.Trust.Read().Any(item => item.Pack == pack.Id) == true) Label(text.Get("NodePacks.Dll.Changed"), error);
                Label(text.Get("NodePacks.Dll.Waiting", string.Join(", ", pack.Operators.Where(item => item.Handler).Select(item => item.Descriptor.DisplayName))));
            }
            else
            {
                if (ProjectNodePacks.DllError(pack.Id) is { } problem) Label(text.Get("NodePacks.Dll.Error", problem), error);
                Label(text.Get("NodePacks.Dll.TakeBack"));
            }
        }
        var card = new Border { Padding = new Avalonia.Thickness(8), Child = rows };
        card.Classes.Add("editor-card");
        return card;
    }

    private void UseNodePack(string id, bool used)
    {
        if (DataContext is not MainViewModel model) return;
        // Saved or not, the boxes show what the project uses now.
        model.TeamProfiles.SaveNodePack(model.TeamProfiles.Active.Id, id, used);
        LoadNodePacks(model.TeamProfiles.Active);
    }

    // #325: the only place in the editor that allows a DLL. The question shows the file and its content's hash, and the answer is for that hash:
    // a file that changes while the question is open stays forbidden.
    private async void OnAllowNodePackDllClick(object? sender, RoutedEventArgs e) =>
        await RunSettingsActionAsync(async () =>
        {
            if (DataContext is not MainViewModel model || sender is not CheckBox { Tag: NodePackFile { Assembly: { } dll } pack } box) return;
            _nodePackDllFailure = null;
            var allowed = box.IsChecked == true;
            box.IsChecked = !allowed; // until it is saved
            if (allowed && !await AskNodePackDllAsync(pack, dll) || !ReferenceEquals(DataContext, model)) return;
            try { model.NodeDefinitions.Trust.Set(pack.Id, dll.Hash, allowed); }
            catch (Exception problem) when (problem is IOException or UnauthorizedAccessException or InvalidDataException)
            {
                // Not saved, so nothing has changed; the page says why.
                _nodePackDllFailure = (pack.Id, HandlerFailure.Report(this, problem, "Node packs"));
                ShowNodePacks(model.TeamProfiles.Active);
                return;
            }
            model.NodeDefinitions.Refresh();
        }, "Node packs");

    private async Task<bool> AskNodePackDllAsync(NodePackFile pack, NodePackAssembly dll)
    {
        var text = LocalizationService.Shared;
        var dialog = new Window
        {
            Title = text.Get("NodePacks.Dll.Title"), Width = 560, SizeToContent = SizeToContent.Height,
            WindowStartupLocation = WindowStartupLocation.CenterOwner
        };
        var cancel = new Button { Name = "NodePackDllCancel", Content = text.Get("NodePacks.Dll.Cancel"), IsCancel = true, IsDefault = true };
        var allow = new Button { Name = "NodePackDllAllow", Content = text.Get("NodePacks.Dll.Confirm") };
        cancel.Click += (_, _) => dialog.Close(false);
        allow.Click += (_, _) => dialog.Close(true);
        dialog.Content = new StackPanel
        {
            Margin = new Avalonia.Thickness(20), Spacing = 12,
            Children =
            {
                new TextBlock { Text = $"{pack.Id} {pack.Version}", TextWrapping = TextWrapping.Wrap },
                new SelectableTextBlock { Text = $"{dll.Path}\nSHA-256: {dll.Hash}", TextWrapping = TextWrapping.Wrap },
                new TextBlock { Text = text.Get("NodePacks.Dll.Question"), TextWrapping = TextWrapping.Wrap },
                new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 8, Children = { cancel, allow } }
            }
        };
        return await dialog.ShowDialog<bool>(this);
    }

    private void OnSaveNodePacksOwnerClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        var owner = NodePacksOwner.Text?.Trim() ?? "";
        if (!model.TeamProfiles.SaveOwner(model.TeamProfiles.Active.Id, owner)) return;
        LoadNodePacks(model.TeamProfiles.Active);
        LoadMaterialParameters(model.TeamProfiles.Active);
    }
}
