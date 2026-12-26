using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;

namespace LiberaFx.ViewModels.Graph;

internal static class ObservableLists
{
    /// <summary>Makes <paramref name="shown"/> the same as <paramref name="items"/> and tells only what comes, goes or moves.</summary>
    internal static void Become<T>(this ObservableCollection<T> shown, IReadOnlyList<T> items) where T : notnull
    {
        var kept = items.ToHashSet();
        for (var index = shown.Count - 1; index >= 0; index--)
            if (!kept.Contains(shown[index])) shown.RemoveAt(index);
        for (var index = 0; index < items.Count; index++)
        {
            if (index < shown.Count && shown[index].Equals(items[index])) continue;
            var old = shown.IndexOf(items[index]);
            if (old < 0) shown.Insert(index, items[index]);
            else shown.Move(old, index);
        }
    }
}

public sealed class GraphItemCollection<T> : ObservableCollection<T>
{
    internal void ReplaceAll(IEnumerable<T> values)
    {
        var replacement = values.ToArray();
        CheckReentrancy();
        Items.Clear();
        foreach (var value in replacement) Items.Add(value);
        OnPropertyChanged(new PropertyChangedEventArgs(nameof(Count)));
        OnPropertyChanged(new PropertyChangedEventArgs("Item[]"));
        OnCollectionChanged(new NotifyCollectionChangedEventArgs(NotifyCollectionChangedAction.Reset));
    }
}
