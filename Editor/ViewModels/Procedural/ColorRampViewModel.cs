using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>What a ramp does between two keys.</summary>
public enum ColorRampInterpolation { Linear, Smooth, Step }

public readonly record struct ColorRampKey(double Position, RgbaColor Color);

/// <summary>A colour ramp: keys in the order of their positions (0 to 1). Two keys at one position make a hard edge.</summary>
public sealed class ColorRampData : IEquatable<ColorRampData>
{
    public ColorRampData(IEnumerable<ColorRampKey> keys, ColorRampInterpolation interpolation = ColorRampInterpolation.Smooth)
    {
        Keys = keys.OrderBy(key => key.Position).ToArray();
        if (Keys.Count == 0) throw new ArgumentException("A colour ramp needs a key.", nameof(keys));
        Interpolation = interpolation;
    }

    public IReadOnlyList<ColorRampKey> Keys { get; }
    public ColorRampInterpolation Interpolation { get; }

    public static ColorRampData Default => new([new(0, new(0, 0, 0, 1)), new(1, new(1, 1, 1, 1))]);

    public ColorRampData With(ColorRampInterpolation interpolation) => new(Keys, interpolation);

    /// <summary>The colour at a position. Before the first key and after the last one, that key's colour holds.</summary>
    public RgbaColor Evaluate(double position)
    {
        // The last key at or before the position, found by halving as the shader does.
        var (low, high) = (0, Keys.Count);
        while (low < high)
        {
            var middle = (low + high) / 2;
            if (Keys[middle].Position <= position) low = middle + 1; else high = middle;
        }
        if (low == 0) return Keys[0].Color;
        var from = Keys[low - 1];
        if (low == Keys.Count || Interpolation == ColorRampInterpolation.Step) return from.Color;
        var to = Keys[low];
        var part = (position - from.Position) / (to.Position - from.Position);
        if (Interpolation == ColorRampInterpolation.Smooth) part = part * part * (3 - 2 * part);
        double Mix(double a, double b) => a + (b - a) * part;
        return new(Mix(from.Color.R, to.Color.R), Mix(from.Color.G, to.Color.G), Mix(from.Color.B, to.Color.B), Mix(from.Color.A, to.Color.A));
    }

    public bool Equals(ColorRampData? other) => other is not null && Interpolation == other.Interpolation && Keys.SequenceEqual(other.Keys);
    public override bool Equals(object? obj) => Equals(obj as ColorRampData);
    public override int GetHashCode() => Keys.Aggregate(HashCode.Combine(Interpolation), HashCode.Combine);
}

/// <summary>
/// #356: edits a colour ramp with any number of keys. <see cref="Changed"/> follows a drag for a live picture;
/// <see cref="Committed"/> comes once for each edit, so the owner makes one undo step of it. The view model has no
/// history of its own.
/// </summary>
public sealed class ColorRampViewModel : ViewModelBase
{
    private ColorRampData _value;
    private int _selectedIndex;
    private ColorRampData? _dragStart;
    private int _dragStartIndex;

    private readonly int _minimumKeys;

    /// <param name="minimumKeys">How many keys always stay.</param>
    public ColorRampViewModel(ColorRampData value, int minimumKeys = 1) => (_value, _minimumKeys) = (value, minimumKeys);

    /// <summary>The ramp now, also in the middle of a drag. Setting it is a change from outside, such as undo: it ends a drag without an edit.</summary>
    public ColorRampData Value
    {
        get => _value;
        set
        {
            _dragStart = null;
            if (_value.Equals(value)) return;
            _value = value;
            _selectedIndex = Math.Clamp(_selectedIndex, 0, value.Keys.Count - 1);
            Refresh();
        }
    }

    public int SelectedIndex
    {
        get => _selectedIndex;
        set
        {
            var index = Math.Clamp(value, 0, _value.Keys.Count - 1);
            if (index == _selectedIndex || IsDragging) return;
            _selectedIndex = index;
            Refresh();
        }
    }

    public ColorRampKey SelectedKey => _value.Keys[_selectedIndex];
    public bool CanRemove => _value.Keys.Count > _minimumKeys;
    public bool IsDragging => _dragStart is not null;

    public ColorRampInterpolation Interpolation
    {
        get => _value.Interpolation;
        set { if (value != _value.Interpolation) Edit(_value.With(value), _selectedIndex); }
    }

    /// <summary>The user changed the ramp; also raised for each move of a drag and when a drag is cancelled.</summary>
    public event Action<ColorRampData>? Changed;
    /// <summary>One finished edit by the user.</summary>
    public event Action<ColorRampData>? Committed;

    /// <summary>Adds a key with the colour that the ramp has there, so the picture does not jump, and selects it.</summary>
    public void Add(double position)
    {
        if (!double.IsFinite(position)) return;
        EndDrag();
        position = Place(position);
        var index = _value.Keys.Count(key => key.Position <= position);
        var keys = _value.Keys.ToList();
        keys.Insert(index, new(position, _value.Evaluate(position)));
        Edit(new(keys, _value.Interpolation), index);
    }

    /// <summary>Adds a key in the middle of the space after the selected key (before it for the last one).</summary>
    public void AddNextToSelected()
    {
        EndDrag();
        var keys = _value.Keys;
        var from = SelectedKey.Position;
        var to = _selectedIndex + 1 < keys.Count ? keys[_selectedIndex + 1].Position
            : from < 1 ? 1 : _selectedIndex > 0 ? keys[_selectedIndex - 1].Position : 0;
        Add((from + to) / 2);
    }

    /// <summary>Removes the selected key, unless no more may go.</summary>
    public void RemoveSelected()
    {
        EndDrag();
        if (!CanRemove) return;
        var keys = _value.Keys.ToList();
        keys.RemoveAt(_selectedIndex);
        Edit(new(keys, _value.Interpolation), Math.Min(_selectedIndex, keys.Count - 1));
    }

    public void SetPosition(double position)
    {
        if (!double.IsFinite(position)) return;
        EndDrag();
        var (moved, index) = Moved(_value, _selectedIndex, position);
        Edit(moved, index);
    }

    public void SetColor(RgbaColor color)
    {
        if (!color.IsValid) return;
        EndDrag();
        var keys = _value.Keys.ToArray();
        keys[_selectedIndex] = keys[_selectedIndex] with { Color = color };
        Edit(new(keys, _value.Interpolation), _selectedIndex);
    }

    /// <summary>Starts moving the selected key: with the pointer, or with an arrow key held down.</summary>
    public void BeginDrag()
    {
        if (IsDragging) return;
        _dragStart = _value;
        _dragStartIndex = _selectedIndex;
    }

    /// <summary>Moves the key. It may pass other keys, and they stay as they were when it goes back.</summary>
    public void DragTo(double position)
    {
        if (_dragStart is not { } start || !double.IsFinite(position)) return;
        var (moved, index) = Moved(start, _dragStartIndex, position);
        if (moved.Equals(_value)) return;
        (_value, _selectedIndex) = (moved, index);
        Refresh();
        Changed?.Invoke(moved);
    }

    /// <summary>Ends the drag as one edit; a key that came back to its place is no edit.</summary>
    public void EndDrag()
    {
        if (_dragStart is not { } start) return;
        _dragStart = null;
        if (!start.Equals(_value)) Committed?.Invoke(_value);
    }

    /// <summary>Puts the key back where the drag started.</summary>
    public void CancelDrag()
    {
        if (_dragStart is not { } start) return;
        _dragStart = null;
        var changed = !start.Equals(_value);
        (_value, _selectedIndex) = (start, _dragStartIndex);
        Refresh();
        if (changed) Changed?.Invoke(start);
    }

    private static double Place(double position) => Math.Round(Math.Clamp(position, 0, 1), 4);

    // Among keys at the same position, the moved one stays on the side it came from.
    private static (ColorRampData Ramp, int Index) Moved(ColorRampData ramp, int from, double position)
    {
        position = Place(position);
        var keys = ramp.Keys.ToList();
        var key = keys[from] with { Position = position };
        keys.RemoveAt(from);
        var index = 0;
        while (index < keys.Count && (keys[index].Position < position || keys[index].Position == position && index < from)) index++;
        keys.Insert(index, key);
        return (new(keys, ramp.Interpolation), index);
    }

    private void Edit(ColorRampData value, int selected)
    {
        EndDrag();
        var changed = !value.Equals(_value);
        (_value, _selectedIndex) = (value, selected);
        Refresh();
        if (!changed) return;
        Changed?.Invoke(value);
        Committed?.Invoke(value);
    }

    private void Refresh() => OnPropertyChanged(string.Empty);
}
