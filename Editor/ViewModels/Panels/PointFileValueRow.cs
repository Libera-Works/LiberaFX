using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Panels;

/// <summary>#115: a value of a point file in Node Properties. Ticked, it is an attribute of the points under the name beside it.</summary>
public sealed class PointFileValueRow(NodePropertiesPaneViewModel pane, string value, int width, string? attribute, bool canEdit)
{
    public string Value => value;
    public string Type => PointAttributeColumns.Types[width - 1];
    public int Width => width;
    public string? Attribute => attribute;
    public bool CanEdit => canEdit;
    public bool CanRename => canEdit && attribute is not null;

    public bool IsRead
    {
        get => attribute is not null;
        set { if (value != IsRead) _ = pane.ChoosePointFileValueAsync(this, value ? "" : null); }
    }

    /// <summary>Gives the attribute another name; an empty one is the name it starts with.</summary>
    public Task RenameAsync(string? name) =>
        !CanRename || (name = name?.Trim() ?? "") == attribute ? Task.CompletedTask : pane.ChoosePointFileValueAsync(this, name);
}
