using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #356: an image node whose control edits several of its parameters at once.
public sealed partial class NodeParameterEditorViewModel
{
    /// <summary>The image node this parameter belongs to, or null for another node or one whose values cannot be read.</summary>
    internal ProceduralPixelOperation? PictureOperation
    {
        get
        {
            if (_exposed is not null) return null;
            try { return ProceduralPixelGraph.Operator(_node.BaseDefinition.Kind) is null ? null : ProceduralPixelGraph.ReadOperation(_graph.PictureNode(_node)); }
            catch (InvalidDataException) { return null; }
        }
    }

    internal void EditPicture(Func<ProceduralPixelOperation, ProceduralPixelOperation> edit)
    {
        if (_disposed || _hasInspectorTargetGuard && !IsCurrentInspectorTarget() || !CanEditValue || PictureOperation is not { } op) return;
        try
        {
            _graph.SetPictureOperation(_node, edit(op));
            Status = string.Empty;
            Refresh();
        }
        catch (Exception error) when (error is ArgumentException or InvalidOperationException or InvalidDataException) { Reject(MessageLocalization.Error(error.Message)); }
    }
}
