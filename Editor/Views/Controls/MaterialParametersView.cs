using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input.Platform;
using Avalonia.Layout;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #300: the parameters an engine material can read per particle: LIBERA FX's own and the project's, each with its full name
/// (with a copy button), its meaning and what x, y, z and w hold. Settings adds Retire to the project's; the Inspector shows
/// the list for an Engine Material and, for a Render Output, adds or removes a name with a check box.
/// </summary>
public sealed class MaterialParametersView : UserControl
{
    private static string T(string key, params object[] values) => LocalizationService.Shared.Get("MaterialParameters." + key, values);

    /// <summary>The list of an Inspector: folded, with the names of a Render Output to pick.</summary>
    public static Control ForInspector(string note, IReadOnlyCollection<string>? passed = null, Action<string, bool>? pass = null, bool sprite = false) => new Expander
    {
        Header = T("Title"), HorizontalAlignment = HorizontalAlignment.Stretch, IsExpanded = pass is not null,
        Content = new MaterialParametersView(MaterialParameterList.Current, note, passed: passed, pass: pass, sprite: sprite)
    };

    public MaterialParametersView(MaterialParameterList project, string note = "", Action<string>? retire = null,
        IReadOnlyCollection<string>? passed = null, Action<string, bool>? pass = null, bool sprite = false)
    {
        var rows = new StackPanel { Spacing = 6 };
        if (note.Length > 0) rows.Children.Add(Text(note));
        rows.Children.Add(Text(project.Owner.Length == 0 ? T("NoOwner") : T("Project", project.Owner), "editor-label"));
        for (var index = 0; index < project.Parameters.Count; ++index)
        {
            var item = project.Parameters[index];
            if (item.Retired && retire is null) continue;
            var fullName = project.FullName(item);
            Control? action = pass is null ? null : Pass(fullName, passed, pass);
            if (retire is not null && !item.Retired)
            {
                var button = new Button { Content = T("Retire") };
                ToolTip.SetTip(button, T("RetireTip"));
                button.Click += (_, _) => retire(item.Name);
                action = button;
            }
            rows.Children.Add(Row(fullName, item, MaterialParameterList.Channel(index), action, item.Retired ? T("Retired") : ""));
        }
        if (!project.Parameters.Any(item => !item.Retired || retire is not null)) rows.Children.Add(Text(T("Empty")));
        rows.Children.Add(Text(T("Libera"), "editor-label"));
        foreach (var item in LiberaMaterialParameters.Items)
        {
            var always = sprite ? item.Sprite : item.Model;
            var fullName = LiberaMaterialParameters.List.FullName(item.Parameter);
            rows.Children.Add(Row(fullName, Localized(item.Parameter), item.Channel,
                pass is null || always || item.Fill is null ? null : Pass(fullName, passed, pass),
                pass is null ? T(item.Sprite && item.Model ? "PassedBoth" : item.Sprite ? "PassedSprite" : "PassedAsked")
                    : always ? T("Always") : item.Fill is null ? T("SpriteOnly") : ""));
        }
        Content = rows;
    }

    // LIBERA FX's own entries, in the editor's language ("|" between the lanes).
    private static MaterialParameter Localized(MaterialParameter item) =>
        item with { Meaning = T("Own." + item.Name), Lanes = T("Own." + item.Name + ".Lanes").Split('|') };

    private static CheckBox Pass(string fullName, IReadOnlyCollection<string>? passed, Action<string, bool> pass)
    {
        var box = new CheckBox { Content = T("Pass"), IsChecked = passed?.Contains(fullName) == true };
        box.IsCheckedChanged += (_, _) => pass(fullName, box.IsChecked == true);
        return box;
    }

    private static Border Row(string fullName, MaterialParameter item, int channel, Control? action, string note)
    {
        var copy = new IconButton { Icon = EditorIcon.Copy, Classes = { "editor-tool" } };
        ToolTip.SetTip(copy, T("Copy"));
        AutomationProperties.SetName(copy, T("Copy") + " " + fullName);
        copy.Click += async (_, _) =>
        {
            try
            {
                if (TopLevel.GetTopLevel(copy)?.Clipboard is { } clipboard) await clipboard.SetTextAsync(fullName);
            }
            catch (Exception ex) { HandlerFailure.Report(copy, ex, "Material parameters"); }
        };
        var header = new WrapPanel();
        foreach (var part in new Control?[] { new SelectableTextBlock { Text = fullName, FontWeight = Avalonia.Media.FontWeight.SemiBold }, copy, action, note.Length > 0 ? Text(note, "editor-label") : null })
        {
            if (part is null) continue;
            part.Margin = new Thickness(0, 0, 8, 0);
            part.VerticalAlignment = VerticalAlignment.Center;
            header.Children.Add(part);
        }
        var body = new StackPanel { Spacing = 2, Children = { header } };
        if (item.Meaning.Length > 0) body.Children.Add(Text(item.Meaning));
        string[] lanes = ["x", "y", "z", "w"];
        body.Children.Add(Text(string.Join("   ", lanes.Select((lane, index) =>
            lane + ": " + (item.Lanes?.ElementAtOrDefault(index) is { Length: > 0 } text ? text : "-")))));
        body.Children.Add(Text(T("Default", string.Join(", ", lanes.Select((_, index) =>
            item.DefaultLane(index).ToString(System.Globalization.CultureInfo.InvariantCulture)))), "editor-label"));
        var row = new Border { Child = body, Padding = new Thickness(0, 2), Opacity = item.Retired ? 0.6 : 1 };
        ToolTip.SetTip(row, T("Channels", channel, channel + MaterialParameterList.Lanes - 1));
        return row;
    }

    private static TextBlock Text(string value, string? style = null)
    {
        var text = new TextBlock { Text = value, TextWrapping = Avalonia.Media.TextWrapping.Wrap };
        if (style is not null) text.Classes.Add(style);
        return text;
    }
}
