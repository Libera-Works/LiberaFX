using System.ComponentModel;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Main;

// #179 the preview motion: the active document's saved motion drives the shared playback, and a change the user
// makes in the Preview motion panel is saved into the document (undoable). Dragging on the motion pad is live only.
public partial class MainViewModel
{
    private GraphWorkspaceViewModel? _motionDocument;
    private bool _previewMotionWired;

    private void ObservePreviewMotion(GraphWorkspaceViewModel? previous, GraphWorkspaceViewModel next)
    {
        if (!_previewMotionWired)
        {
            _previewMotionWired = true;
            Playback.UserMotionChanged += (_, motion) =>
            {
                if (_motionDocument is { } document && document.PreviewMotion != motion) document.SetRootPreviewMotion(motion);
            };
            Playback.MotionGraphRequested += (_, _) => _motionDocument?.EnterPreviewMotion();
            Playback.MotionProblemRequested += (_, problem) =>
            {
                if (_motionDocument is { } document && NodeAvailability.TryGetNode(problem, out var node, out var path))
                    document.ShowPreviewMotionNode(path, node);
            };
        }
        if (previous is not null)
        {
            previous.PropertyChanged -= OnMotionDocumentPropertyChanged;
            previous.History.StateChanged -= OnMotionDocumentHistoryChanged;
        }
        _motionDocument = next;
        next.PropertyChanged += OnMotionDocumentPropertyChanged;
        next.History.StateChanged += OnMotionDocumentHistoryChanged;
        ApplyDocumentMotion(next, otherDocument: true);
    }

    private void OnMotionDocumentPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.PreviewMotion) && sender is GraphWorkspaceViewModel document &&
            ReferenceEquals(document, _motionDocument))
            ApplyDocumentMotion(document);
    }

    // Undo/redo of a motion edit restores the snapshot without a property-level setter.
    private void OnMotionDocumentHistoryChanged(object? sender, EventArgs e)
    {
        if (_motionDocument is { } document) ApplyDocumentMotion(document);
    }

    private void ApplyDocumentMotion(GraphWorkspaceViewModel document, bool otherDocument = false)
    {
        try { Playback.ApplyDocumentMotion(document.PreviewMotion, document.MotionGraph, otherDocument); }
        catch (InvalidDataException) { Playback.ApplyDocumentMotion(null); }
    }
}
