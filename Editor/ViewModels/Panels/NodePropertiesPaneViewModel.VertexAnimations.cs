using System.Text.Json;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #351 Vertex Animation: choose the file and its animation, read it again, and what the card has from it.
public sealed partial class NodePropertiesPaneViewModel
{
    public bool IsVertexAnimationCard => !IsPinned && _graph.CanReadVertexAnimation(_node);
    public string VertexAnimationStatus => IsVertexAnimationCard && _node is { } node ? _graph.VertexAnimationStatus(node) : string.Empty;
    public IReadOnlyList<string> VertexAnimationClips => IsVertexAnimationCard && _node is { } node ? _graph.VertexAnimationClips(node).Names : [];
    public bool HasVertexAnimationClips => VertexAnimationClips.Count > 1;
    public string? VertexAnimationClip
    {
        get => IsVertexAnimationCard && _node is { } node ? _graph.VertexAnimationClips(node).Chosen : null;
        set
        {
            // The list also reports the empty choice while it takes new items.
            if (value is null || value == VertexAnimationClip || !IsVertexAnimationCard || _node is not { } node) return;
            try { _graph.SetParameter(node, VertexAnimationCard.ClipParameter, JsonSerializer.SerializeToElement(value)); }
            catch (InvalidDataException exception) { _graph.ReportStatus(exception.Message); }
            RaiseVertexAnimationChanged();
        }
    }

    /// <summary>Reads <paramref name="path"/>, or the file that the card names again.</summary>
    public async Task ReadVertexAnimationAsync(string? path = null, IReadOnlyList<string>? textures = null)
    {
        if (_node is not { } node) return;
        var graph = _graph;
        try
        {
            await graph.ReadVertexAnimationAsync(node, path, textures);
            graph.ReportStatus(LocalizationService.Shared.Get("VertexAnimation.Done"));
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException or DllNotFoundException)
        {
            graph.ReportStatus(exception.Message);
        }
        RaiseVertexAnimationChanged();
    }

    private void RaiseVertexAnimationChanged()
    {
        OnPropertyChanged(nameof(IsVertexAnimationCard));
        OnPropertyChanged(nameof(VertexAnimationStatus));
        OnPropertyChanged(nameof(VertexAnimationClips));
        OnPropertyChanged(nameof(HasVertexAnimationClips));
        OnPropertyChanged(nameof(VertexAnimationClip));
    }
}
