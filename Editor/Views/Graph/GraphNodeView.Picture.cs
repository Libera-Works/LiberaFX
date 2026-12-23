using Avalonia.Controls;
using Avalonia.Input;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// The small picture of a node (#357): a click selects the node and switches the look of a single value, a drag moves the card as its header does.
public partial class GraphNodeView : UserControl
{
    private const double PictureDragDistance = 4;
    private bool _picturePressed;
    private bool _pictureDragged;

    private void OnPicturePointerPressed(object? sender, PointerPressedEventArgs e)
    {
        OnHeaderPointerPressed(sender, e);
        (_picturePressed, _pictureDragged) = (_dragNode is not null, false);
    }

    private void OnPicturePointerMoved(object? sender, PointerEventArgs e)
    {
        if (!_picturePressed || _dragEditor is null) return;
        var moved = e.GetPosition(_dragEditor) - _pointerStart;
        _pictureDragged |= Math.Abs(moved.X) + Math.Abs(moved.Y) > PictureDragDistance;
        if (_pictureDragged) OnHeaderPointerMoved(sender, e);
    }

    private void OnPicturePointerReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (!_picturePressed) return;
        _picturePressed = false;
        if (_pictureDragged)
        {
            OnHeaderPointerReleased(sender, e);
            return;
        }
        var clicked = _dragNode;
        ResetDrag();
        e.Pointer.Capture(null);
        e.Handled = true;
        if (clicked is null || !clicked.Workspace.Nodes.Contains(clicked)) return;
        clicked.Workspace.SelectNode(clicked);
        clicked.SwitchPicture();
    }

    private void OnPicturePointerCaptureLost(object? sender, PointerCaptureLostEventArgs e)
    {
        _picturePressed = false;
        OnHeaderPointerCaptureLost(sender, e);
    }
}
