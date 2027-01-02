using System.ComponentModel;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.PointSets;

/// <summary>The text of a Text card (#116) in the inspector and on the card: what it says, in which font, and the way to the dialog.</summary>
internal sealed class TextCardEditor : StackPanel
{
    private readonly GraphNodeViewModel _node;
    private readonly TextBlock _words = new() { TextWrapping = TextWrapping.Wrap, MaxLines = 3, TextTrimming = TextTrimming.CharacterEllipsis };
    private readonly TextBlock _font = new() { TextTrimming = TextTrimming.CharacterEllipsis };

    public TextCardEditor(GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        _node = node;
        Spacing = 3;
        var text = LocalizationService.Shared;
        _font.Bind(TextBlock.ForegroundProperty, this.GetResourceObservable("EffectMutedForegroundBrush"));
        var edit = new Button { Content = text.Get("Text.Edit"), Padding = new Thickness(8, 1), IsEnabled = !graph.IsReadOnly && !node.IsLocked, HorizontalAlignment = HorizontalAlignment.Left };
        edit.Click += (_, e) => { TextEditorWindow.Edit(this, graph, node); e.Handled = true; };
        Children.AddRange([_words, _font, edit]);
        Refresh();
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _node.PropertyChanged += OnNode;
        Refresh();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        _node.PropertyChanged -= OnNode;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnNode(object? sender, PropertyChangedEventArgs e) => Refresh();

    private void Refresh()
    {
        var choice = GraphWorkspaceViewModel.TextOf(_node);
        _words.Text = choice.Text;
        _font.Text = string.Join(" + ", new[] { choice.Font, choice.SecondFont }.Where((font, i) => i == 0 || font.Length > 0).Select(TextFonts.DisplayName)) + $" · {choice.Weight}" +
            (choice.Vertical ? $" · {LocalizationService.Shared.Get("Text.Vertical")}" : "");
    }
}
