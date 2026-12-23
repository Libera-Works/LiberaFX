using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Automation;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Interactivity;
using Avalonia.Input;
using Avalonia.Platform.Storage;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views;

namespace LiberaFx.Views.Windows;

public partial class SettingsWindow : Window
{
    private bool _updatingProjects;
    private bool _updatingLanguage;
    private bool _updatingInspectorDefault;
    public SettingsWindow()
    {
        InitializeComponent();
        InitializeGlobalGameIo();
        InitializeSharedNames();
        DataContextChanged += (_, _) =>
        {
            ObserveNodePacks((DataContext as MainViewModel)?.NodeDefinitions);
            RefreshProjectSelection();
        };
        Opened += (_, _) => LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        Closed += (_, _) =>
        {
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
            DataContext = null;
        };
    }

    // The texts with a name or path in them, and the lists without fields. Everything else follows the language by itself.
    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        var project = model.TeamProfiles.Active;
        var text = LocalizationService.Shared;
        ShowProjectSettingsFile(model);
        RenderTargetsProject.Text = text.Get("RenderTarget.Settings.Project", project.Name);
        MaterialParametersProject.Text = text.Get("MaterialParameters.Settings.Project", project.Name);
        ShowMaterialParameterRows(project.Settings.EffectiveMaterialParameters);
        LoadGlobalGameIo(project);
        LoadSharedNames(project);
        QualityLevelsProject.Text = text.Get("QualityLod.Settings.Project", project.Name);
        ShowNodePacks(project);
        LoadTargetRenderers(project);
    }

    private void OnCloseClick(object? sender, RoutedEventArgs e)
    {
        Close();
    }

    private void OnResetFontsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel model) model.ResetFonts();
    }

    // Shows the categories whose name or any text on their page contains the query (like Rider's search).
    private void OnSettingsSearchChanged(object? sender, TextChangedEventArgs e)
    {
        var query = SettingsSearchBox.Text?.Trim() ?? "";
        var pages = SettingsTabs.Items.OfType<TabItem>().ToArray();
        foreach (var page in pages)
        {
            if (page.Classes.Contains("settings-group")) continue;
            page.IsVisible = query.Length == 0 || Matches(page.Header, query) ||
                page.Content is Avalonia.LogicalTree.ILogical content && content.GetSelfAndLogicalDescendants().Any(item => item switch
                {
                    TextBlock text => Matches(text.Text, query),
                    Avalonia.Controls.Primitives.HeaderedContentControl headered => Matches(headered.Header, query),
                    ContentControl control => control.Content is string label && Matches(label, query),
                    _ => false
                });
        }
        // A group label stays while one of its pages does.
        for (var i = 0; i < pages.Length; i++)
        {
            if (!pages[i].Classes.Contains("settings-group")) continue;
            var visible = false;
            for (var j = i + 1; j < pages.Length && pages[j].Classes.Contains("settings-child"); j++) visible |= pages[j].IsVisible;
            pages[i].IsVisible = visible;
        }
        if (SettingsTabs.SelectedItem is not TabItem { IsVisible: true })
            SettingsTabs.SelectedItem = pages.FirstOrDefault(page => page.IsVisible && page.IsEnabled);
    }

    private static bool Matches(object? text, string query) =>
        text?.ToString() is { } value && value.Contains(query, StringComparison.CurrentCultureIgnoreCase);

    private async Task RunSettingsActionAsync(Func<Task> action, string category = "Settings")
    {
        try { await action(); }
        catch (Exception ex) { HandlerFailure.Report(this, ex, category); }
    }

    private async void OnExtensionToggleClick(object? sender, RoutedEventArgs e) =>
        await RunSettingsActionAsync(async () =>
        {
            if (DataContext is not MainViewModel model || sender is not CheckBox { DataContext: EditorExtensionEntry entry } toggle)
            {
                return;
            }
            toggle.SetCurrentValue(CheckBox.IsCheckedProperty, entry.Enabled);
            if (entry.Enabled)
            {
                model.Extensions.SetEnabled(entry.Id, false, explicitlyTrusted: false);
                return;
            }
            var text = LocalizationService.Shared;
            var dialog = new Window
            {
                Title = text.Get("Extensions.Confirm"), Width = 480, SizeToContent = SizeToContent.Height,
                WindowStartupLocation = WindowStartupLocation.CenterOwner
            };
            var cancel = new Button { Content = text.Get("Extensions.Cancel"), IsCancel = true };
            var trust = new Button { Content = text.Get("Extensions.Enable") };
            cancel.Click += (_, _) => dialog.Close(false);
            trust.Click += (_, _) => dialog.Close(true);
            dialog.Content = new StackPanel
            {
                Margin = new Avalonia.Thickness(20), Spacing = 12,
                Children =
                {
                    new TextBlock { Text = $"{entry.Name} ({entry.Id}) {entry.Version}", TextWrapping = TextWrapping.Wrap },
                    new TextBlock { Text = text.Get("Extensions.Trust"), TextWrapping = TextWrapping.Wrap },
                    new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { cancel, trust } }
                }
            };
            if (await dialog.ShowDialog<bool>(this) && ReferenceEquals(DataContext, model))
            {
                model.Extensions.SetEnabled(entry.Id, true, explicitlyTrusted: true);
            }
        }, "Extensions");

    private async void OnExtensionRunClick(object? sender, RoutedEventArgs e) =>
        await RunSettingsActionAsync(async () =>
        {
            if (DataContext is MainViewModel model &&
                ExtensionCommandList.SelectedItem is RegisteredExtensionCommand command)
                await model.Extensions.ExecuteAsync(command.Id);
        }, "Extensions");

    private void OnLanguageSelected(object? sender, SelectionChangedEventArgs e)
    {
        if (_updatingLanguage || DataContext is not MainViewModel model ||
            LanguageList.SelectedItem is not EditorLanguage language) return;
        _updatingLanguage = true;
        try
        {
            model.Localization.SelectedLanguage = language;
            LanguageList.SetCurrentValue(ComboBox.SelectedItemProperty, model.Localization.SelectedLanguage);
        }
        finally { _updatingLanguage = false; }
    }

    private void OnNodeLanguageSelected(object? sender, SelectionChangedEventArgs e)
    {
        if (_updatingLanguage || DataContext is not MainViewModel model ||
            NodeLanguageList.SelectedItem is not EditorLanguage language)
        {
            return;
        }
        _updatingLanguage = true;
        try
        {
            model.Localization.SelectedNodeLanguage = language;
            NodeLanguageList.SetCurrentValue(ComboBox.SelectedItemProperty, model.Localization.SelectedNodeLanguage);
        }
        finally { _updatingLanguage = false; }
    }

    private void OnShortcutKeyDown(object? sender, KeyEventArgs e)
    {
        if (DataContext is not MainViewModel model || sender is not TextBox { Tag: string id }) return;
        e.Handled = true;
        if (e.Key != Key.Escape) model.Shortcuts.Assign(id, e.Key, e.KeyModifiers);
    }

    private void OnResetShortcutsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel model) model.Shortcuts.Reset();
    }

    private void OnSaveServersClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel model) model.ServerSettings.Save();
    }

    private void OnInspectorSearchChanged(object? sender, TextChangedEventArgs e)
    {
        if (DataContext is MainViewModel model) model.InspectorPlugins.FilterPlugins(InspectorSearchBox.Text);
    }

    private async void OnInspectorAddClick(object? sender, RoutedEventArgs e) =>
        await RunSettingsActionAsync(async () =>
        {
            if (DataContext is not MainViewModel model) return;
            var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            {
                Title = LocalizationService.Shared.Get("Editor.InspectorPickFolder"),
                AllowMultiple = false
            });
            if (folders.Count == 0) return;
            using var folder = folders[0];
            if (folder.TryGetLocalPath() is not { } path)
            {
                model.InspectorPlugins.SetOperationStatus(LocalizationService.Shared.Get("Editor.InspectorLocalFolderRequired"));
                return;
            }
            model.InspectorPlugins.TryInstallPluginFolder(path, out _);
        }, "Inspector");

    private async void OnInspectorToggleClick(object? sender, RoutedEventArgs e) =>
        await RunSettingsActionAsync(async () =>
        {
            if (DataContext is not MainViewModel model || sender is not CheckBox { DataContext: InspectorPluginEntry plugin } toggle)
            {
                return;
            }
            var service = model.InspectorPlugins;
            toggle.SetCurrentValue(CheckBox.IsCheckedProperty, plugin.IsEnabled);
            if (plugin.IsEnabled)
            {
                service.TrySetEnabled(plugin.Id, false, userConfirmed: false);
                return;
            }
            if (!plugin.IsCompatible)
            {
                service.SetOperationStatus(plugin.Status);
                return;
            }

            var dialog = new InspectorTrustDialog(plugin.Name, plugin.Version);
            if (await dialog.ShowDialog<bool>(this) && ReferenceEquals(DataContext, model))
            {
                service.TrySetEnabled(plugin.Id, true, userConfirmed: true);
            }
        }, "Inspector");

    private void OnInspectorDefaultSelected(object? sender, SelectionChangedEventArgs e)
    {
        if (_updatingInspectorDefault || sender is not ComboBox { DataContext: InspectorDefaultChoice choice } combo ||
            combo.SelectedItem is not InspectorDefaultOption selected) return;
        _updatingInspectorDefault = true;
        try
        {
            choice.Selected = selected;
            combo.SetCurrentValue(ComboBox.SelectedItemProperty, choice.Selected);
        }
        finally { _updatingInspectorDefault = false; }
    }

    private void RefreshProjectSelection()
    {
        if (DataContext is MainViewModel model)
        {
            ProjectList.SelectedItem = model.TeamProfiles.Active;
            ProjectNameBox.Text = model.TeamProfiles.Active.Name;
            GroupDirectoryBox.Text = model.TeamProfiles.Active.GroupDirectory;
            NodeDirectoryBox.Text = model.TeamProfiles.Active.NodeDirectory;
            ProjectSettingsFileBox.Text = model.TeamProfiles.Active.SettingsFile;
            ShowProjectSettingsFile(model);
            LoadRenderTargets(model.TeamProfiles.Active);
            LoadMaterialParameters(model.TeamProfiles.Active);
            LoadGlobalGameIo(model.TeamProfiles.Active);
            LoadSharedNames(model.TeamProfiles.Active);
            LoadNodePacks(model.TeamProfiles.Active);
            LoadTargetRenderers(model.TeamProfiles.Active);
            LoadQualityLevels(model.TeamProfiles.Active);
        }
    }

    private void OnProjectSelected(object? sender, SelectionChangedEventArgs e)
    {
        if (_updatingProjects || DataContext is not MainViewModel model || ProjectList.SelectedItem is not TeamProfile selected) return;
        _updatingProjects = true;
        try
        {
            model.TeamProfiles.Select(selected.Id);
            RefreshProjectSelection();
        }
        finally { _updatingProjects = false; }
    }

    private void OnSaveProjectProfileClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model || ProjectList.SelectedItem is not TeamProfile selected) return;
        _updatingProjects = true;
        try
        {
            // #216: a changed Project settings file reloads the lists from the new file.
            if (model.TeamProfiles.Save(selected.Id, ProjectNameBox.Text ?? "", GroupDirectoryBox.Text ?? "", NodeDirectoryBox.Text ?? "") &&
                (string.Equals(model.TeamProfiles.Active.SettingsFile, (ProjectSettingsFileBox.Text ?? "").Trim(), StringComparison.Ordinal) ||
                 model.TeamProfiles.SetProjectSettingsFile(selected.Id, ProjectSettingsFileBox.Text)))
                RefreshProjectSelection();
        }
        finally { _updatingProjects = false; }
    }

    // #216: where the slots and shared names are, and whether anyone else sees them.
    private void ShowProjectSettingsFile(MainViewModel model)
    {
        var profiles = model.TeamProfiles;
        var key = profiles.Active.SettingsFile.Length == 0 ? "Editor.ProjectSettingsFileLocal" : "Editor.ProjectSettingsFileShared";
        ProjectSettingsFileNote.Text = LocalizationService.Shared.Get(key, profiles.ProjectSettingsPath(profiles.Active));
    }

    private async void OnBrowseProjectSettingsFileClick(object? sender, RoutedEventArgs e) =>
        await RunSettingsActionAsync(async () =>
        {
            var file = await StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = LocalizationService.Shared.Get("Editor.BrowseProjectSettingsFile"),
                SuggestedFileName = ProjectSettingsFile.FileName,
                DefaultExtension = "lfxsettings",
                ShowOverwritePrompt = false
            });
            if (file?.TryGetLocalPath() is { } path) ProjectSettingsFileBox.Text = path;
            file?.Dispose();
        });

    private void OnAddProjectProfileClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        _updatingProjects = true;
        try
        {
            if (model.TeamProfiles.Save(null, ProjectNameBox.Text ?? "", GroupDirectoryBox.Text ?? "", NodeDirectoryBox.Text ?? ""))
                RefreshProjectSelection();
        }
        finally { _updatingProjects = false; }
    }

    private void OnRemoveProjectProfileClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model || ProjectList.SelectedItem is not TeamProfile selected) return;
        _updatingProjects = true;
        try
        {
            if (model.TeamProfiles.Remove(selected.Id)) RefreshProjectSelection();
        }
        finally { _updatingProjects = false; }
    }

    private async void OnBrowseGroupDirectoryClick(object? sender, RoutedEventArgs e)
        => await BrowseDirectoryAsync(GroupDirectoryBox);

    private async void OnBrowseNodeDirectoryClick(object? sender, RoutedEventArgs e)
        => await BrowseDirectoryAsync(NodeDirectoryBox);

    private async Task BrowseDirectoryAsync(TextBox target) =>
        await RunSettingsActionAsync(async () =>
        {
            var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            {
                Title = LocalizationService.Shared.Get("Editor.BrowseDirectory"),
                AllowMultiple = false
            });
            if (folders.Count == 0) return;
            using var folder = folders[0];
            if (folder.TryGetLocalPath() is { } path) target.Text = path;
        });

    private sealed class InspectorTrustDialog : Window
    {
        public InspectorTrustDialog(string name, string version)
        {
            var text = LocalizationService.Shared;
            var cancel = new Button
            {
                Content = text.Get("Editor.InspectorCancel"),
                IsCancel = true,
                Command = new CommunityToolkit.Mvvm.Input.RelayCommand(() => Close(false))
            };
            AutomationProperties.SetName(cancel, text.Get("Editor.InspectorCancel"));
            var trust = new Button
            {
                Content = text.Get("Editor.InspectorTrustConfirm"),
                IsDefault = true,
                Command = new CommunityToolkit.Mvvm.Input.RelayCommand(() => Close(true))
            };
            AutomationProperties.SetName(trust, text.Get("Editor.InspectorTrustConfirm"));
            Title = text.Get("Editor.InspectorTrustTitle");
            Width = 480;
            SizeToContent = SizeToContent.Height;
            MinHeight = 250;
            CanResize = false;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Content = new StackPanel
            {
                Margin = new Avalonia.Thickness(20),
                Spacing = 14,
                Children =
                {
                    new TextBlock
                    {
                        Text = text.Get("Editor.InspectorTrustPrompt", name, version),
                        TextWrapping = TextWrapping.Wrap,
                        FontWeight = FontWeight.SemiBold
                    },
                    new TextBlock
                    {
                        Text = text.Get("Editor.InspectorTrustWarning"),
                        TextWrapping = TextWrapping.Wrap
                    },
                    new StackPanel
                    {
                        Orientation = Orientation.Horizontal,
                        HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Right,
                        Spacing = 8,
                        Children = { cancel, trust }
                    }
                }
            };
        }
    }
}
