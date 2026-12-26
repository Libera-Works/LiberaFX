using System.Runtime.CompilerServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;

namespace LiberaFx.Views.Controls;

/// <summary>What a ComboBox does not do by itself when the language changes.</summary>
/// <remarks>A closed ComboBox copies the text of the chosen ComboBoxItem once, so it went on in the old language while its list
/// followed. This copies it again when the text of the chosen item changes, in every ComboBox of the editor.</remarks>
internal static class ComboBoxTexts
{
    public static void Follow() => ContentControl.ContentProperty.Changed.AddClassHandler<ComboBoxItem>((item, change) =>
    {
        if (change.NewValue is string text && item.Parent is ComboBox box && ReferenceEquals(box.SelectedItem, item)) Set(box, text);
    });

    /// <summary>New texts in ItemsSource take the choice away, and a binding of SelectedIndex does not bring it back, for its value
    /// is the same as before. This does, after all the texts are new.</summary>
    public static void KeepChoice(ComboBox box, Func<int?> chosen) => LanguageTexts.Follow(box, () => Dispatcher.UIThread.Post(() =>
    {
        if (chosen() is { } index && index < box.ItemCount) box.SetCurrentValue(Avalonia.Controls.Primitives.SelectingItemsControl.SelectedIndexProperty, index);
    }));

    // The property has no public setter; choosing the item again would raise SelectionChanged.
    [UnsafeAccessor(UnsafeAccessorKind.Method, Name = "set_SelectionBoxItem")]
    private static extern void Set(ComboBox box, object? item);
}
