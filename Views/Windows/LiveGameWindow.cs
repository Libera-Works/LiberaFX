using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Templates;
using Avalonia.Data;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Windows;

/// <summary>Actual game editing UI; never routes to PreviewHost or auto-discovers games.</summary>
public sealed class LiveGameWindow : UserControl, IDisposable
{
    private readonly LiveGameWindowViewModel model;
    private readonly Func<CancellationToken, Task<string?>> chooseDirectory;
    private readonly CancellationTokenSource lifetime = new();
    private readonly TextBlock explanation = new() { TextWrapping = TextWrapping.Wrap };
    private readonly TextBlock directoryLabel = new();
    private readonly TextBlock restartNotice = new() { TextWrapping = TextWrapping.Wrap };
    private readonly TextBlock targetLabel = new();
    private readonly TextBox directory = new() { Name = "LiveGameDirectory" };
    private readonly Button browse = new() { Name = "LiveGameBrowse" };
    private readonly CheckBox consent = new() { Name = "LiveGameConsent" };
    private readonly CheckBox includeDebugDraw = new() { Name = "LiveGameIncludeDebugDraw" };
    private readonly Button connect = new() { Name = "LiveGameConnect" };
    private readonly Button disconnect = new() { Name = "LiveGameDisconnect" };
    private readonly Button refresh = new() { Name = "LiveGameRefresh" };
    private readonly Button apply = new() { Name = "LiveGameApply" };
    private readonly Button cancel = new() { Name = "LiveGameCancel" };
    private readonly ListBox instances = new() { Name = "LiveGameInstances", MinHeight = 120 };
    // #141: transfer the open asset (the game plays it from the next instance), revoke overrides.
    private readonly TextBlock transferHeader = new() { FontWeight = FontWeight.SemiBold };
    private readonly TextBlock transferNotice = new() { TextWrapping = TextWrapping.Wrap };
    private readonly Button transfer = new() { Name = "LiveGameTransfer" };
    private readonly Button revoke = new() { Name = "LiveGameRevoke" };
    private readonly Button revokeAll = new() { Name = "LiveGameRevokeAll" };
    private readonly ListBox overrides = new() { Name = "LiveGameOverrides", MinHeight = 48 };
    public LiveGameWindowViewModel Model => model;

    public LiveGameWindow(LiveGameWindowViewModel model, Func<CancellationToken, Task<string?>>? chooseDirectory = null)
    {
        this.model = model;
        this.chooseDirectory = chooseDirectory ?? PickDirectoryAsync;
        DataContext = model;
        directory.Bind(TextBox.TextProperty, new Binding(nameof(model.EndpointDirectory)) { Mode = BindingMode.TwoWay });
        consent.Bind(CheckBox.IsCheckedProperty, new Binding(nameof(model.Consent)) { Mode = BindingMode.TwoWay });
        includeDebugDraw.Bind(CheckBox.IsCheckedProperty, new Binding(nameof(model.IncludeDebugDraw)) { Mode = BindingMode.TwoWay });
        includeDebugDraw.Bind(IsEnabledProperty, new Binding(nameof(model.CanIncludeDebugDraw)));
        instances.ItemsSource = model.Instances;
        instances.Bind(ListBox.SelectedItemProperty, new Binding(nameof(model.SelectedInstance)) { Mode = BindingMode.TwoWay });
        connect.Command = model.ConnectCommand; disconnect.Command = model.DisconnectCommand;
        refresh.Command = model.RefreshCommand; apply.Command = model.ApplyCommand; cancel.Command = model.CancelCommand;
        transfer.Command = model.TransferCommand; revoke.Command = model.RevokeCommand; revokeAll.Command = model.RevokeAllCommand;
        overrides.ItemsSource = model.Overrides;
        overrides.Bind(ListBox.SelectedItemProperty, new Binding(nameof(model.SelectedOverride)) { Mode = BindingMode.TwoWay });
        var destination = new TextBlock { Name = "LiveGameDestination", TextWrapping = TextWrapping.Wrap };
        destination.Bind(TextBlock.TextProperty, new Binding(nameof(model.Destination)));
        var status = new TextBox { Name = "LiveGameStatus", IsReadOnly = true, AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap, MinHeight = 64 };
        status.Bind(TextBox.TextProperty, new Binding(nameof(model.Status)));
        var path = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        path.Children.Add(directory); Grid.SetColumn(browse, 1); path.Children.Add(browse);
        var top = new StackPanel { Spacing = 8, Children =
        {
            explanation, directoryLabel, path, consent,
            new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { connect, disconnect, refresh } },
            destination, targetLabel
        } };
        var bottom = new StackPanel { Spacing = 8, Children =
        {
            restartNotice, includeDebugDraw,
            new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { apply, cancel } },
            transferHeader, transferNotice,
            new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { transfer, revoke, revokeAll } },
            overrides,
            status
        } };
        var content = new Grid { Margin = new Thickness(12), RowDefinitions = new RowDefinitions("Auto,*,Auto"), RowSpacing = 10 };
        content.Children.Add(top); Grid.SetRow(instances, 1); content.Children.Add(instances);
        Grid.SetRow(bottom, 2); content.Children.Add(bottom);
        Content = new ScrollViewer { Content = content };
        browse.Click += async (_, _) =>
        {
            if (model.Busy) return;
            try
            {
                var selected = await this.chooseDirectory(lifetime.Token);
                if (!lifetime.IsCancellationRequested && selected is not null) model.EndpointDirectory = selected;
            }
            catch (OperationCanceledException) { } // the window closed while the folder picker was open
            catch (Exception error) { model.ReportLocalFailure(error); }
        };
        model.PropertyChanged += ModelChanged;
        LocalizationService.Shared.LanguageChanged += LanguageChanged;
        RefreshLabels();
    }
    internal void EndSession() => model.Consent = false;

    public void Dispose()
    {
        if (DataContext is null)
        {
            return;
        }
        lifetime.Cancel();
        model.PropertyChanged -= ModelChanged;
        LocalizationService.Shared.LanguageChanged -= LanguageChanged;
        model.Dispose();
        lifetime.Dispose();
        DataContext = null;
    }

    private async Task<string?> PickDirectoryAsync(CancellationToken token)
    {
        if (TopLevel.GetTopLevel(this) is not { } host)
        {
            return null;
        }
        var folders = await host.StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions {
            Title = Text("ChooseDirectory"), AllowMultiple = false }).WaitAsync(token);
        return folders.Count == 1 ? folders[0].TryGetLocalPath() : null;
    }
    private void ModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs args)
    {
        if (args.PropertyName == nameof(model.Busy))
            directory.IsEnabled = browse.IsEnabled = consent.IsEnabled = instances.IsEnabled = overrides.IsEnabled = !model.Busy;
    }
    private void LanguageChanged(object? sender, EventArgs args) { RefreshLabels(); model.RefreshLocalizedText(); }
    private void RefreshLabels()
    {
        explanation.Text = Text("Explanation"); directoryLabel.Text = Text("Directory");
        restartNotice.Text = Text("RestartNotice"); targetLabel.Text = Text("Targets");
        browse.Content = Text("ChooseDirectory"); connect.Content = Text("Connect"); disconnect.Content = Text("Disconnect");
        refresh.Content = Text("Refresh"); apply.Content = Text("Apply"); cancel.Content = Text("Cancel");
        transferHeader.Text = Text("TransferHeader"); transferNotice.Text = Text("TransferNotice");
        transfer.Content = Text("Transfer"); revoke.Content = Text("Revoke"); revokeAll.Content = Text("RevokeAll");
        AutomationProperties.SetName(overrides, Text("Overrides"));
        overrides.ItemTemplate = new FuncDataTemplate<LiveGameAssetOverride>((item, _) => item is null ? null :
            new StackPanel { Margin = new Thickness(4), Spacing = 3, Children =
            {
                new TextBlock { Text = string.IsNullOrWhiteSpace(item.Label) ? item.Asset : item.Label },
                new TextBlock { Text = Text("OverrideState", item.Asset, item.Bytes) }
            } });
        consent.Content = new TextBlock { Text = Text("Consent"), TextWrapping = TextWrapping.Wrap };
        includeDebugDraw.Content = new TextBlock { Text = Text("IncludeDebugDraw"), TextWrapping = TextWrapping.Wrap };
        AutomationProperties.SetName(includeDebugDraw, Text("IncludeDebugDraw"));
        AutomationProperties.SetName(directory, Text("Directory"));
        AutomationProperties.SetName(instances, Text("Targets"));
        instances.ItemTemplate = new FuncDataTemplate<LiveGameInstance>((instance, _) => instance is null ? null :
            new StackPanel { Margin = new Thickness(4), Spacing = 3, Children =
            {
                new TextBlock { Text = instance.Label },
                new TextBlock { Text = instance.Target },
                new TextBlock { Text = Text("InstanceState", instance.RenderCount, Text(instance.Finished ? "Finished" : "Playing")) }
            } });
    }
    private static string Text(string key, params object?[] values) => LocalizationService.Shared.Get("LiveGame." + key, values);
}
