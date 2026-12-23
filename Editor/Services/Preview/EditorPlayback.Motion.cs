using System.Globalization;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #179 the preview motion: how the preview moves the effect's owner. The settings are document state
/// (<see cref="PreviewMotion"/>, saved in the .lfxproj): a change the user makes raises <see cref="UserMotionChanged"/>
/// for the owner of the document, which calls <see cref="ApplyDocumentMotion"/> on load, undo and redo. The place the
/// user drags on the motion pad is live state only.
/// </summary>
public sealed partial class EditorPlayback
{
    private PreviewMotion _motionSettings = new();
    private PreviewPoint? _dragPosition;
    private bool _dragging;
    private GraphSnapshot? _documentGraph; // as the document has it
    private GraphSnapshot? _motionGraph; // the last one that could run
    private Exception? _motionProblem;
    private IRelayCommand? _editMotionGraphCommand;
    private IRelayCommand? _showMotionProblemCommand;
    private IRelayCommand? _addPathPointCommand;
    private IRelayCommand? _clearPathCommand;

    /// <summary>Raised when the user changes the motion (null = the default Stationary); not raised by
    /// <see cref="ApplyDocumentMotion"/> or by dragging.</summary>
    public event EventHandler<PreviewMotion?>? UserMotionChanged;

    /// <summary>#187: the user wants to see the Motion graph (Edit Graph, Edit as graph).</summary>
    public event EventHandler? MotionGraphRequested;

    /// <summary>#187: the user wants to see the node that keeps the Motion graph from running.</summary>
    public event EventHandler<Exception>? MotionProblemRequested;

    public PreviewMotion MotionSettings => _motionSettings;

    public IReadOnlyList<string> MotionOptions => Enum.GetNames<PreviewMotionKind>()
        .Select(name => LocalizationService.Shared.Get("Timeline.Motion" + name)).ToArray();
    public IReadOnlyList<string> DragReleaseOptions => Enum.GetNames<PreviewDragRelease>()
        .Select(name => LocalizationService.Shared.Get("Timeline.MotionRelease" + name)).ToArray();
    public IReadOnlyList<string> PathEndOptions => Enum.GetNames<PreviewPathEnd>()
        .Select(name => LocalizationService.Shared.Get("Timeline.MotionPathEnd" + name)).ToArray();

    public int Motion
    {
        get => (int)_motionSettings.Kind;
        set { if (Enum.IsDefined((PreviewMotionKind)value)) SetUserMotion(_motionSettings with { Kind = (PreviewMotionKind)value }); }
    }
    public bool IsOrbitMotion => _motionSettings.Kind is PreviewMotionKind.Circle or PreviewMotionKind.Sphere;
    public bool IsDragMotion => _motionSettings.Kind == PreviewMotionKind.Drag;
    public bool IsPathMotion => _motionSettings.Kind == PreviewMotionKind.Path;
    public bool IsScatterMotion => _motionSettings.Kind == PreviewMotionKind.Scatter;
    public bool IsGraphMotion => _motionSettings.Kind == PreviewMotionKind.Graph;
    /// <summary>The choice is a ready-made graph that the author can take over and change.</summary>
    public bool IsReadyMadeMotion => _motionSettings.Kind is PreviewMotionKind.Circle or PreviewMotionKind.Sphere or PreviewMotionKind.Scatter;
    public bool PlaysCopies => IsScatterMotion || IsGraphMotion;
    /// <summary>Why the Motion graph cannot run; the copies then keep the last one that could.</summary>
    public string? MotionProblem => IsGraphMotion ? _motionProblem?.Message : null;
    public bool HasMotionProblem => MotionProblem is not null;
    public bool HasMotionProblemNode => HasMotionProblem && NodeAvailability.TryGetNode(_motionProblem!, out _, out _);
    public IRelayCommand EditMotionGraphCommand => _editMotionGraphCommand ??= new RelayCommand(() => MotionGraphRequested?.Invoke(this, EventArgs.Empty));
    public IRelayCommand ShowMotionProblemCommand => _showMotionProblemCommand ??= new RelayCommand(() =>
    {
        if (_motionProblem is { } problem) MotionProblemRequested?.Invoke(this, problem);
    });
    public bool PathOrient
    {
        get => _motionSettings.PathOrient;
        set => SetUserMotion(_motionSettings with { PathOrient = value });
    }
    public string ScatterCountText
    {
        get => _motionSettings.ScatterCount.ToString(CultureInfo.CurrentCulture);
        set
        {
            if (int.TryParse(value, NumberStyles.Integer, CultureInfo.CurrentCulture, out var count) && count is >= 1 and <= PreviewMotion.MaxInstances)
                SetUserMotion(_motionSettings with { ScatterCount = count });
            else OnPropertyChanged(nameof(ScatterCountText));
        }
    }
    public string ScatterSizeText
    {
        get => FormatPoints([_motionSettings.ScatterSize]);
        set
        {
            if (TryParsePoints(value, out var points) && points.Count == 1 && points[0].X >= 0 && points[0].Y >= 0 && points[0].Z >= 0)
                SetUserMotion(_motionSettings with { ScatterSize = points[0] });
            else OnPropertyChanged(nameof(ScatterSizeText));
        }
    }
    public bool ScatterRandomYaw
    {
        get => _motionSettings.ScatterRandomYaw;
        set => SetUserMotion(_motionSettings with { ScatterRandomYaw = value });
    }
    public string ScatterSeedText
    {
        get => _motionSettings.ScatterSeed.ToString(CultureInfo.InvariantCulture);
        set
        {
            if (int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var seed))
                SetUserMotion(_motionSettings with { ScatterSeed = seed });
            else OnPropertyChanged(nameof(ScatterSeedText));
        }
    }
    /// <summary>The motion pad shows a place to drag (Drag) or the path and a place to add points (Path).</summary>
    public bool ShowMotionPad => IsDragMotion || IsPathMotion || PlaysCopies;

    public string MotionRadiusText
    {
        get => Number(_motionSettings.Radius);
        set => ParseMotion(value, 0, PreviewMotion.PositionLimit, radius => _motionSettings with { Radius = radius }, nameof(MotionRadiusText));
    }
    public string MotionSpeedText
    {
        get => Number(_motionSettings.Speed);
        set => ParseMotion(value, 0, 100, speed => _motionSettings with { Speed = speed }, nameof(MotionSpeedText));
    }
    public int DragRelease
    {
        get => (int)_motionSettings.DragRelease;
        set { if (Enum.IsDefined((PreviewDragRelease)value)) SetUserMotion(_motionSettings with { DragRelease = (PreviewDragRelease)value }); }
    }
    public string PathSpeedText
    {
        get => Number(_motionSettings.PathSpeed);
        set => ParseMotion(value, 0, 1000, speed => _motionSettings with { PathSpeed = speed }, nameof(PathSpeedText));
    }
    public int PathEnd
    {
        get => (int)_motionSettings.PathEnd;
        set { if (Enum.IsDefined((PreviewPathEnd)value)) SetUserMotion(_motionSettings with { PathEnd = (PreviewPathEnd)value }); }
    }
    /// <summary>One point per line, "x, y, z" in metres (invariant numbers).</summary>
    public string PathPointsText
    {
        get => FormatPoints(_motionSettings.PathPoints);
        set
        {
            if (TryParsePoints(value, out var points)) SetUserMotion(_motionSettings with { PathPoints = points });
            else OnPropertyChanged(nameof(PathPointsText));
        }
    }
    public string PathLengthText => Number(PreviewMotionEvaluator.PathLength(_motionSettings)) + " m";

    private double _motionPadExtent = 5;

    /// <summary>The motion pad shows ±this many metres (view state, not saved).</summary>
    public double MotionPadExtent => _motionPadExtent;
    public string MotionPadExtentText
    {
        get => Number(_motionPadExtent);
        set
        {
            if (double.TryParse(value, NumberStyles.Float, CultureInfo.CurrentCulture, out var extent) &&
                double.IsFinite(extent) && extent is > 0 and <= PreviewMotion.PositionLimit && SetProperty(ref _motionPadExtent, extent, nameof(MotionPadExtent)))
                OnPropertyChanged(nameof(MotionPadExtentText));
            else OnPropertyChanged(nameof(MotionPadExtentText));
        }
    }

    /// <summary>The motion pad's height (effect-space Y, metres): moves the dragged place up or down.</summary>
    public string DragHeightText
    {
        get => Number(_dragPosition?.Y ?? 0);
        set
        {
            if (double.TryParse(value, NumberStyles.Float, CultureInfo.CurrentCulture, out var height) && PreviewMotion.InRange(height))
            {
                PlaceDrag((_dragPosition ?? default) with { Y = height });
            }
            else OnPropertyChanged(nameof(DragHeightText));
        }
    }

    /// <summary>The place on the motion pad (effect space, metres); null until the user drags.</summary>
    public PreviewPoint? DragPosition => _dragPosition;
    public bool IsDragging => _dragging;

    /// <summary>Moves the owner while dragging on the motion pad. Not a document edit.</summary>
    public void DragTo(PreviewPoint point)
    {
        point = new(Clamp(point.X), Clamp(point.Y), Clamp(point.Z));
        _dragging = true;
        if (_dragPosition == point) return;
        _dragPosition = point;
        OnPropertyChanged(nameof(DragPosition));
        OnPropertyChanged(nameof(DragHeightText));
        StateChanged?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>Puts the dragged place somewhere without a drag in progress (the height box, MCP).</summary>
    public void PlaceDrag(PreviewPoint point)
    {
        DragTo(point);
        _dragging = false;
    }

    /// <summary>Ends a drag: Stay keeps the owner where it was let go, Return takes it back to the origin.</summary>
    public void EndDrag()
    {
        _dragging = false;
        if (_motionSettings.Kind == PreviewMotionKind.Drag && _motionSettings.DragRelease == PreviewDragRelease.Return &&
            _dragPosition is not null)
        {
            _dragPosition = null;
            OnPropertyChanged(nameof(DragPosition));
            OnPropertyChanged(nameof(DragHeightText));
            StateChanged?.Invoke(this, EventArgs.Empty);
        }
    }

    /// <summary>Path: adds the motion pad's place (or the origin) as the next point.</summary>
    public IRelayCommand AddPathPointCommand => _addPathPointCommand ??= new RelayCommand(() =>
    {
        if (_motionSettings.PathPoints.Count >= PreviewMotion.MaxPathPoints) return;
        SetUserMotion(_motionSettings with { PathPoints = [.. _motionSettings.PathPoints, _dragPosition ?? default] });
    });

    public IRelayCommand ClearPathCommand => _clearPathCommand ??= new RelayCommand(() =>
    {
        if (_motionSettings.PathPoints.Count > 0) SetUserMotion(_motionSettings with { PathPoints = [] });
    });

    /// <summary>The document's motion (null = Stationary) and Motion graph, applied without raising <see cref="UserMotionChanged"/>.
    /// A graph that cannot run leaves the last one that could, but not the one of another document.</summary>
    public void ApplyDocumentMotion(PreviewMotion? motion, GraphSnapshot? graph = null, bool otherDocument = false)
    {
        PreviewMotion.Validate(motion);
        motion ??= new PreviewMotion();
        var sameGraph = ReferenceEquals(graph, _documentGraph) && !otherDocument;
        if (!sameGraph)
        {
            _documentGraph = graph;
            _motionProblem = null;
            if (otherDocument) _motionGraph = null;
            try
            {
                if (graph is not null) PreviewMotionPlayer.Require(graph);
                _motionGraph = graph;
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or NotSupportedException or KeyNotFoundException)
            {
                _motionProblem = ex;
            }
        }
        if (motion == _motionSettings && sameGraph) return;
        _motionSettings = motion;
        NotifyMotion();
    }

    /// <summary>The owner matrices of every preview instance for a playback state (what the engines are sent).</summary>
    public static double[][] PreviewInstances(PreviewPlaybackState state) =>
        PreviewMotionEvaluator.Instances(state.MotionSettings, state.Frame / state.FramesPerSecond, state.LoopCount, state.DragPosition, state.MotionGraph);

    /// <summary>The owner offset (effect space, metres) for a playback state.</summary>
    public static double[] PreviewOffset(PreviewPlaybackState state) =>
        PreviewMotionEvaluator.Offset(state.MotionSettings, state.Frame / state.FramesPerSecond, state.DragPosition, state.MotionGraph);

    private void SetUserMotion(PreviewMotion motion)
    {
        try { PreviewMotion.Validate(motion); }
        catch (InvalidDataException) { NotifyMotion(); return; }
        if (motion == _motionSettings) return;
        _motionSettings = motion;
        NotifyMotion();
        UserMotionChanged?.Invoke(this, PreviewMotion.Normalize(motion));
    }

    private void ParseMotion(string? text, double min, double max, Func<double, PreviewMotion> apply, string property)
    {
        if (double.TryParse(text, NumberStyles.Float, CultureInfo.CurrentCulture, out var value) && double.IsFinite(value) &&
            value >= min && value <= max)
            SetUserMotion(apply(value));
        else OnPropertyChanged(property);
    }

    private void NotifyMotion()
    {
        OnPropertyChanged(nameof(Motion));
        OnPropertyChanged(nameof(IsOrbitMotion));
        OnPropertyChanged(nameof(IsDragMotion));
        OnPropertyChanged(nameof(IsPathMotion));
        OnPropertyChanged(nameof(IsScatterMotion));
        OnPropertyChanged(nameof(IsGraphMotion));
        OnPropertyChanged(nameof(IsReadyMadeMotion));
        OnPropertyChanged(nameof(PlaysCopies));
        OnPropertyChanged(nameof(MotionProblem));
        OnPropertyChanged(nameof(HasMotionProblem));
        OnPropertyChanged(nameof(HasMotionProblemNode));
        OnPropertyChanged(nameof(PathOrient));
        OnPropertyChanged(nameof(ScatterCountText));
        OnPropertyChanged(nameof(ScatterSizeText));
        OnPropertyChanged(nameof(ScatterRandomYaw));
        OnPropertyChanged(nameof(ScatterSeedText));
        OnPropertyChanged(nameof(ShowMotionPad));
        OnPropertyChanged(nameof(MotionRadiusText));
        OnPropertyChanged(nameof(MotionSpeedText));
        OnPropertyChanged(nameof(DragRelease));
        OnPropertyChanged(nameof(PathSpeedText));
        OnPropertyChanged(nameof(PathEnd));
        OnPropertyChanged(nameof(PathPointsText));
        OnPropertyChanged(nameof(PathLengthText));
        OnPropertyChanged(nameof(MotionSettings));
        StateChanged?.Invoke(this, EventArgs.Empty);
    }

    private void NotifyMotionLocalization()
    {
        OnPropertyChanged(nameof(MotionOptions));
        OnPropertyChanged(nameof(DragReleaseOptions));
        OnPropertyChanged(nameof(PathEndOptions));
    }

    private static double Clamp(double value) =>
        double.IsFinite(value) ? Math.Clamp(value, -PreviewMotion.PositionLimit, PreviewMotion.PositionLimit) : 0;

    public static string FormatPoints(IReadOnlyList<PreviewPoint> points) => string.Join("\n", points.Select(point =>
        string.Join(", ", new[] { point.X, point.Y, point.Z }.Select(lane => lane.ToString("0.###", CultureInfo.InvariantCulture)))));

    public static bool TryParsePoints(string? text, out IReadOnlyList<PreviewPoint> points)
    {
        var result = new List<PreviewPoint>();
        points = result;
        foreach (var raw in (text ?? "").Split('\n'))
        {
            var line = raw.Trim();
            if (line.Length == 0) continue;
            var lanes = line.Split([',', ' ', '\t', ';'], StringSplitOptions.RemoveEmptyEntries);
            if (lanes.Length != 3) return false;
            var values = new double[3];
            for (var lane = 0; lane < 3; lane++)
            {
                if (!double.TryParse(lanes[lane], NumberStyles.Float, CultureInfo.InvariantCulture, out values[lane]) ||
                    !PreviewMotion.InRange(values[lane]))
                    return false;
            }
            result.Add(new(values[0], values[1], values[2]));
            if (result.Count > PreviewMotion.MaxPathPoints) return false;
        }
        return true;
    }
}
