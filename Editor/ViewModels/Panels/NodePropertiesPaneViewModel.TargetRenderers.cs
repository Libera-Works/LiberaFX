using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #391: the Target engines card says which renderers of the project this effect is checked for, and opens their settings page.
public sealed partial class NodePropertiesPaneViewModel
{
    private TeamProfilesService? _profiles;

    /// <summary>The project settings the card follows.</summary>
    public TeamProfilesService? Profiles
    {
        get => _profiles;
        init
        {
            _profiles = value;
            if (value is null) return;
            value.Changed += OnProfilesChanged;
            MessageLocalization.Observe(this, static pane => pane.OnPropertyChanged(nameof(TargetRenderersSummary)));
        }
    }

    public Action<string>? OpenSettings { get; init; }

    public bool CanChooseRenderers => OpenSettings is not null;
    public IRelayCommand ChooseRenderersCommand => _chooseRenderers ??= new RelayCommand(() => OpenSettings?.Invoke("TargetRenderersTab"));
    private IRelayCommand? _chooseRenderers;

    public string TargetRenderersSummary
    {
        get
        {
            var text = LocalizationService.Shared;
            if (TargetRenderers.Current.Count == 0) return text.Get("TargetRenderers.Card.None");
            var checkedFor = TargetRenderers.For(_graph.TargetEngines);
            return checkedFor.Count == 0 ? text.Get("TargetRenderers.Card.OtherEngines")
                : text.Get("TargetRenderers.Card.CheckedFor", string.Join(", ", checkedFor.Select(choice => choice.Name)));
        }
    }

    private void OnProfilesChanged(object? sender, EventArgs e) => OnPropertyChanged(nameof(TargetRenderersSummary));
}
