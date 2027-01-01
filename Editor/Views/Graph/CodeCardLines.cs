using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Documents;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

/// <summary>#612: the first lines of a Code node on its card, and under them what is wrong with the text.</summary>
public sealed class CodeCardLines : Border
{
    private readonly StackPanel _rows = new() { Spacing = 2 };
    private GraphNodeViewModel? _node;
    private bool _attached;

    public CodeCardLines()
    {
        Name = "CodeCardLines";
        (Child, Padding, CornerRadius, BorderThickness, MaxWidth) = (_rows, new Thickness(8, 6), new CornerRadius(3), new Thickness(1), 440);
        Bind(BackgroundProperty, new DynamicResourceExtension("EditorGraphCanvasBrush"));
        Bind(BorderBrushProperty, new DynamicResourceExtension("EditorChromeDividerBrush"));
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        Follow();
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _attached = true;
        LocalizationService.Shared.LanguageChanged += OnLanguage;
        Follow();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        _attached = false;
        LocalizationService.Shared.LanguageChanged -= OnLanguage;
        Follow();
        base.OnDetachedFromVisualTree(e);
    }

    private void OnLanguage(object? sender, EventArgs e) => Show();

    private void Follow()
    {
        if (_node is not null) _node.CodeShownChanged -= Show;
        _node = _attached ? DataContext as GraphNodeViewModel : null;
        if (_node is not null) _node.CodeShownChanged += Show;
        Show();
    }

    private void Show()
    {
        if (_node is not { IsCode: true } node) return;
        _rows.Children.Clear();
        var (lines, more) = node.CodeShown;
        foreach (var line in lines)
        {
            var text = Row("CodeCardLine", "EffectForegroundBrush");
            text.FontFamily = FormulaInk.Code;
            FormulaInk.Write(text.Inlines ??= [], line, isCode: true);
            ToolTip.SetTip(text, line);
            _rows.Children.Add(text);
        }
        if (more is not null) Say("CodeCardMore", more, "EffectMutedForegroundBrush");
        if (node.CodeMistake is { } mistake) Say("CodeCardMistake", mistake, "FormulaMistakeBrush").TextWrapping = TextWrapping.Wrap;
        IsVisible = _rows.Children.Count > 0;
        AutomationProperties.SetName(this, string.Join(Environment.NewLine, lines));
    }

    private TextBlock Say(string name, string words, string brush)
    {
        var text = Row(name, brush);
        text.Text = words;
        _rows.Children.Add(text);
        return text;
    }

    private static TextBlock Row(string name, string brush)
    {
        var text = new TextBlock { Name = name, TextTrimming = TextTrimming.CharacterEllipsis };
        text.Bind(TextBlock.FontSizeProperty, new DynamicResourceExtension("EditorSmallFontSize"));
        text.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension(brush));
        return text;
    }
}
