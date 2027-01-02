using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Views.Procedural;

/// <summary>#357, #348: what the Noise, Tiles and Shape cards have besides their values: the presets, and notes on what it changes to tile. Stack and Nodes both show it.</summary>
internal sealed class NoiseCardTools : StackPanel
{
    private readonly Button? _presets;
    private readonly TextBlock _notes = new() { Name = "NoiseNotes", FontSize = 11.5, TextWrapping = TextWrapping.Wrap };
    private IReadOnlyList<(string Key, object[] Numbers)> _shown = [];

    /// <param name="preset">Puts a preset on the card; null: this node has none (all but Noise), or it cannot be edited.</param>
    public NoiseCardTools(Action<string>? preset)
    {
        Spacing = 6;
        if (preset is not null)
        {
            var menu = new MenuFlyout { Placement = PlacementMode.BottomEdgeAlignedLeft };
            _presets = new Button { Name = "NoisePresets", Flyout = menu };
            _presets.Classes.Add("editor-action");
            PictureNodeText.Follow(this, () =>
            {
                _presets.Content = PictureNodeText.Get("Presets");
                PictureNodeText.Describe(_presets, PictureNodeText.Get("Presets"), PictureNodeText.Get("PresetsHelp"));
                menu.Items.Clear();
                foreach (var id in NoisePresets.Ids)
                {
                    var name = LocalizationService.Shared.Get(NoisePresets.NameKey(id));
                    var item = new MenuItem { Header = NoisePresets.AddsNodes(id) ? PictureNodeText.Get("PresetNodes", name) : name };
                    item.Click += (_, _) => preset(id);
                    menu.Items.Add(item);
                }
            });
            Children.Add(_presets);
        }
        _notes.Bind(TextBlock.ForegroundProperty, _notes.GetResourceObservable("EffectMutedForegroundBrush"));
        AutomationProperties.SetLiveSetting(_notes, AutomationLiveSetting.Polite);
        Children.Add(_notes);
        PictureNodeText.Follow(this, ShowNotes);
    }

    public void Show(ProceduralPixelOperation op, int? resolution)
    {
        _shown = PictureCards.Notes(op, resolution).ToArray();
        ShowNotes();
    }

    private void ShowNotes()
    {
        _notes.Text = string.Join("\n", _shown.Select(note => PictureNodeText.Get(note.Key, note.Numbers)));
        _notes.IsVisible = _shown.Count > 0;
    }

    /// <summary>The list of the kinds with their pictures.</summary>
    public static PictureChoiceView KindList(uint kind, string selected, Action<string> chosen)
    {
        var model = new PictureChoiceViewModel(PictureKindOptions.Create(kind), selected);
        NoiseKindPictures.Fill(kind, model.Options);
        model.Chosen += chosen;
        return new PictureChoiceView(model, PictureKindOptions.LabelKey(kind)) { Name = PictureKindOptions.ListName(kind) };
    }

    /// <summary>The same list for the node's value on the canvas and in the Inspector; it follows undo.</summary>
    public static Control KindEditor(NodeParameterEditorViewModel parameter)
    {
        var kind = PictureKindOptions.KindOf(parameter.Id);
        var model = new PictureChoiceViewModel(PictureKindOptions.Create(kind), parameter.StringChoice);
        NoiseKindPictures.Fill(kind, model.Options);
        model.Chosen += id => parameter.StringChoice = id;
        var view = new PictureChoiceView(model, PictureKindOptions.LabelKey(kind)) { Name = PictureKindOptions.ListName(kind) };
        void Follow(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
        {
            if (e.PropertyName == nameof(parameter.StringChoice)) model.SelectedId = parameter.StringChoice;
        }
        view.AttachedToVisualTree += (_, _) => { model.SelectedId = parameter.StringChoice; parameter.PropertyChanged += Follow; };
        view.DetachedFromVisualTree += (_, _) => parameter.PropertyChanged -= Follow;
        return view;
    }

    /// <summary>The tools of the card that is selected on the canvas; they follow its values.</summary>
    public static Control ForNode(GraphWorkspaceViewModel workspace, GraphNodeViewModel node)
    {
        var tools = new NoiseCardTools(ProceduralPixelGraph.Operator(node.BaseDefinition.Kind) == ProceduralResourceSchema.NoiseKind && !workspace.IsReadOnly && !node.IsLocked
            ? preset => workspace.RunAuthoringAction(() => workspace.ApplyNoisePreset(node, preset)) : null);
        void Refresh()
        {
            if (workspace.PictureCardOnCanvas(node) is { } shown) tools.Show(shown.Card, shown.Resolution);
        }
        void Changed(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
        {
            if (e.PropertyName == nameof(GraphNodeViewModel.Parameters)) Refresh();
        }
        tools.AttachedToVisualTree += (_, _) => { node.PropertyChanged += Changed; Refresh(); };
        tools.DetachedFromVisualTree += (_, _) => node.PropertyChanged -= Changed;
        return tools;
    }
}
