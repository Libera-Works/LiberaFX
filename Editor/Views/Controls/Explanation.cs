using Avalonia.Automation;
using Avalonia.Controls;

namespace LiberaFx.Views.Controls;

/// <summary>#628: what a screen, a heading or a row means is its tooltip, not a text that always stands there. A screen reader reads it as the help.</summary>
public static class Explanation
{
    public static T Explained<T>(this T control, string text) where T : Control
    {
        ToolTip.SetTip(control, text);
        AutomationProperties.SetHelpText(control, text);
        return control;
    }

    /// <summary>A row of a parameter: the whole name stays the first line of the tip.</summary>
    public static ParameterRow ExplainedRow(this ParameterRow row, string text)
    {
        foreach (var label in row.Body.Children.OfType<TextBlock>().Take(1))
            ToolTip.SetTip(label, (ToolTip.GetTip(label) as string ?? label.Text) + "\n" + text);
        foreach (var input in row.Body.Children.Where(child => child is not TextBlock).Take(1)) AutomationProperties.SetHelpText(input, text);
        return row;
    }
}
