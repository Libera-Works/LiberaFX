using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #621: the formulas of one row: the field for the whole value in the place of its boxes, "=" typed in one box, the fx button, and below the field the value now with its curve.
/// </summary>
internal static class FormulaField
{
    private const int WholePart = -1;
    private static readonly TimeSpan Pause = TimeSpan.FromMilliseconds(120);

    /// <summary>The input of a value that can be a formula: its boxes, or one field in their place.</summary>
    public static Control Wrap(NodeParameterEditorViewModel parameter, Control numbers)
    {
        var both = new Panel { Name = "FormulaInput" };
        numbers.Bind(Visual.IsVisibleProperty, new Binding(nameof(parameter.IsNotWholeFormula)));
        var boxes = numbers as TextBox is { } single ? [single] : Boxes(numbers);
        for (var index = 0; index < boxes.Length; index++)
            Prepare(parameter, boxes[index], boxes.Length == 1 && parameter.Type is "float" or "int" ? null : index);
        var field = new ContentControl { Name = "FormulaHost", HorizontalContentAlignment = HorizontalAlignment.Stretch, VerticalAlignment = VerticalAlignment.Center };
        field.Bind(Visual.IsVisibleProperty, new Binding(nameof(parameter.IsWholeFormula)));
        field.Bind(InputElement.IsEnabledProperty, new Binding(nameof(parameter.CanEditFormula)));
        // Most values are numbers, and their rows make no field.
        void Fill()
        {
            if (parameter.IsWholeFormula && field.Content is null) field.Content = Whole(parameter);
        }
        Fill();
        parameter.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName != nameof(parameter.IsWholeFormula)) return;
            Fill();
            Focus();
        };
        both.Children.AddRange([numbers, field]);
        both.AttachedToVisualTree += (_, _) => Focus();
        return both;

        // The caret goes where it was, or into the field that has just been made.
        void Focus() => Dispatcher.UIThread.Post(() =>
        {
            if (!both.IsAttachedToVisualTree() || parameter.TakeCaret() is not { } caret) return;
            Fill();
            var box = caret.Part == WholePart ? (field.Content as Control)?.GetVisualDescendants().OfType<TextBox>().FirstOrDefault() ?? field.Content as TextBox : boxes.ElementAtOrDefault(caret.Part);
            if (box is null) { both.UpdateLayout(); box = field.GetVisualDescendants().OfType<TextBox>().FirstOrDefault(); }
            if (box is null) return;
            box.SetCurrentValue(TextBox.TextProperty, caret.Text);
            box.Focus();
            box.CaretIndex = box.SelectionStart = box.SelectionEnd = Math.Min(caret.Caret, caret.Text.Length);
        }, DispatcherPriority.Loaded);
    }

    // The boxes of a vector in their order; the first one of a slider.
    private static TextBox[] Boxes(Control numbers) => numbers is not Grid grid ? []
        : [.. grid.Children.SelectMany(child => child is TextBox box ? [box] : child is Grid cell ? cell.Children.OfType<TextBox>() : [])];

    private static Control Whole(NodeParameterEditorViewModel parameter)
    {
        var box = new TextBox { Name = "FormulaBox", MinWidth = 0, CornerRadius = new CornerRadius(2), FontFamily = FormulaInk.Code };
        box.Resources["TextControlThemeMinWidth"] = 0.0;
        box.Classes.Add("formula");
        box.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.Name)) { StringFormat = "{0} fx" });
        box.Bind(AutomationProperties.HelpTextProperty, new Binding(nameof(parameter.FormulaMistake)));
        box.Bind(TextBox.TextProperty, new Binding(nameof(parameter.FormulaText)) { Mode = BindingMode.OneWay });
        box.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.FormulaText)));
        return Dress(parameter, box, WholePart, static _ => true);
    }

    // One of the number boxes: "=" makes a formula of its number, and of a value that has only this one the whole field.
    private static void Prepare(NodeParameterEditorViewModel parameter, TextBox box, int? part)
    {
        box.PropertyChanged += (_, e) =>
        {
            if (e.Property != TextBox.TextProperty) return;
            var text = box.Text ?? "";
            var formula = IsFormula(text);
            if (part is null)
            {
                if (formula && box.IsFocused) parameter.StartFormula(text.TrimStart()[1..]);
                return;
            }
            box.Classes.Set("formula", formula);
            if (formula && box.Parent is Grid cell && !cell.Children.OfType<FormulaInk>().Any()) DressCell(parameter, box, cell, part.Value);
        };
        if (part is { } index && IsFormula(box.Text ?? "") && box.Parent is Grid own)
        {
            box.Classes.Add("formula");
            DressCell(parameter, box, own, index);
        }
    }

    private static bool IsFormula(string text) => text.TrimStart().StartsWith('=');

    private static void DressCell(NodeParameterEditorViewModel parameter, TextBox box, Grid cell, int part)
    {
        cell.Children.Insert(cell.Children.IndexOf(box) + 1, new Border { ClipToBounds = true, IsHitTestVisible = false, Child = new FormulaInk(box, IsFormula) });
        cell.Children.Add(Typing(parameter, box, part));
    }

    private static Grid Dress(NodeParameterEditorViewModel parameter, TextBox box, int part, Func<string, bool> isFormula) => new()
    {
        Children = { box, new Border { ClipToBounds = true, IsHitTestVisible = false, Child = new FormulaInk(box, isFormula) }, Typing(parameter, box, part) }
    };

    // What happens while somebody types: the words to choose from, and the effect, a moment after the last letter.
    private static CompletionPopup Typing(NodeParameterEditorViewModel parameter, TextBox box, int part)
    {
        var popup = new CompletionPopup(box, () => parameter.CanHaveFormula ? new Shifted(parameter.Completion(part), part == WholePart) : null);
        var timer = new DispatcherTimer { Interval = Pause };
        var shown = box.Text;
        void Send()
        {
            timer.Stop();
            if (!box.IsFocused || box.Text is not { } text || text == shown) return;
            shown = text;
            parameter.TypeFormula(part, text, box.CaretIndex);
        }
        timer.Tick += (_, _) => Send();
        box.PropertyChanged += (_, e) =>
        {
            if (e.Property == TextBox.TextProperty) Mark();
            if (e.Property != TextBox.TextProperty || !box.IsFocused || box.Text == shown || part != WholePart && !IsFormula(box.Text ?? "")) return;
            timer.Stop();
            timer.Start();
        };
        popup.Taken += Send;
        box.GotFocus += (_, _) => shown = box.Text;
        // Before the binding of the box, which reads the text when the keyboard has gone.
        box.AddHandler(InputElement.KeyDownEvent, (_, e) =>
        {
            if (e.Key is not (Key.Enter or Key.Escape) || e.Handled || part != WholePart && !IsFormula(box.Text ?? "")) return;
            Send();
            TopLevel.GetTopLevel(box)?.FocusManager?.Focus(null);
            e.Handled = true;
        }, RoutingStrategies.Bubble);
        box.LostFocus += (_, _) =>
        {
            timer.Stop();
            if (box.Text is { } text && text != shown && (part == WholePart || IsFormula(text)))
            {
                shown = text;
                parameter.TypeFormula(part, text, box.CaretIndex);
            }
            Dispatcher.UIThread.Post(parameter.EndTyping);
        };
        box.DetachedFromVisualTree += (_, _) => timer.Stop();
        parameter.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(parameter.HasFormulaMistake)) Mark(); };
        Mark();
        return popup;

        void Mark() => box.Classes.Set("mistake", parameter.HasMistakeIn(part));
    }

    // In one box the formula stands behind its "=".
    private sealed class Shifted(Services.Language.ICompletionSource source, bool whole) : Services.Language.ICompletionSource
    {
        private int At(string text) => whole ? 0 : text.IndexOf('=') + 1;
        public Services.Language.CompletionOffer? Offer(string text, int caret, bool asked) => At(text) is var at && caret < at ? null
            : source.Offer(text[at..], caret - at, asked) is { } offer ? offer with { Start = offer.Start + at } : null;
        public Services.Language.CallHint? Hint(string text, int caret) => At(text) is var at && caret < at ? null : source.Hint(text[at..], caret - at);
    }

    /// <summary>The one button of the row. A right click has what is needed less often.</summary>
    public static Button CreateButton(NodeParameterEditorViewModel parameter)
    {
        var button = new Button
        {
            Name = "FormulaButton", Content = "fx", Width = InputSize.Height, Height = InputSize.Height, MinWidth = InputSize.Height, MinHeight = InputSize.Height, Padding = new Thickness(0),
            FontFamily = new FontFamily("Georgia,Times New Roman,serif"), FontStyle = FontStyle.Italic, BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(3),
            HorizontalContentAlignment = HorizontalAlignment.Center, VerticalContentAlignment = VerticalAlignment.Center
        };
        button.Classes.Add("fx");
        button.Bind(Visual.IsVisibleProperty, new Binding(nameof(parameter.CanHaveFormula)));
        button.Bind(Button.CommandProperty, new Binding(nameof(parameter.FormulaCommand)));
        button.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.FormulaHint)));
        button.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.FormulaHint)));
        button.Bind(ParameterEditorHost.IsOnProperty, new Binding(nameof(parameter.IsWholeFormula)));
        void Mark() => button.Classes.Set("pressed", parameter.IsWholeFormula);
        Mark();
        parameter.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(parameter.IsWholeFormula)) Mark(); };
        button.ContextRequested += (_, e) =>
        {
            if (!parameter.IsFormula) return;
            var text = LiberaFx.Services.Settings.LocalizationService.Shared;
            var expand = new MenuItem { Header = text.Get("Formula.Expand"), Command = parameter.ExpandFormulaCommand };
            ToolTip.SetTip(expand, text.Get("Formula.ExpandHelp"));
            var menu = new MenuFlyout { Items = { expand } };
            if (parameter.ShowPartsCommand.CanExecute(null)) menu.Items.Add(new MenuItem { Header = text.Get("Formula.AsParts"), Command = parameter.ShowPartsCommand });
            menu.ShowAt(button);
            e.Handled = true;
        };
        return button;
    }
}
