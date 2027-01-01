using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.ViewModels.Graph;

// #357: the pictures of this level, and of the graphs below it, that the compiler refuses because they are too large. The
// problem has the compiler's own words, and a click selects the node that should become a texture.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>A Procedural Texture or Material below this level. Path: the nodes from this level to its graph.</summary>
    private sealed record PictureAt(GraphNodeSnapshot Picture, IReadOnlyList<Guid> Path, IReadOnlyList<GraphConnectionSnapshot> Around, bool OnCanvas);
    /// <summary>Node: what should be changed in the picture, if the compiler names one.</summary>
    private sealed record PictureProblem(Guid Picture, string Name, IReadOnlyList<Guid> Path, bool OnCanvas, Guid? Node, string Message)
    {
        public bool Equals(PictureProblem? other) => other is not null && Picture == other.Picture && Name == other.Name && Path.SequenceEqual(other.Path) &&
            OnCanvas == other.OnCanvas && Node == other.Node && Message == other.Message;
        public override int GetHashCode() => HashCode.Combine(Picture, Node, Message);
    }

    private LatestWork<PictureAt[], (PictureProblem[] Problems, int Motion)>? _pictureWork;
    private PictureProblem[] _pictureProblems = [];
    private int _shownMotion;
    private bool _pictureProblemsQueued;
    // Used by one background run at a time.
    private Dictionary<Guid, (PictureAt At, PictureProblem? Problem)> _checkedPictures = [];

    /// <summary>Done when no check runs. For tests.</summary>
    internal Task PictureProblemsChecked { get; private set; } = Task.CompletedTask;

    private void QueuePictureProblems()
    {
        if (_pictureProblemsQueued) return;
        _pictureProblemsQueued = true;
        Dispatcher.UIThread.Post(() =>
        {
            _pictureProblemsQueued = false;
            // The node of an inline graph may be gone by now. Undo refreshes the graph, which asks again.
            if (GraphAt(_rootSnapshot, _graphPath) is null) return;
            var level = CreateCurrentSnapshot();
            var pictures = new List<PictureAt>();
            if (CanvasCardOwner is { } owner)
            {
                if (IsPicture(owner)) pictures.Add(new(owner with { ChildGraph = level }, [], CardPictureSource()!.Around, true));
            }
            else Collect(level, [], pictures);
            if (pictures.Count == 0 && _pictureProblems.Length == 0) return;
            _pictureWork ??= new(CheckPictures, (_, found) =>
            {
                if (found.Problems.SequenceEqual(_pictureProblems) && (RendererJudge is null || found.Motion == _shownMotion)) return;
                (_pictureProblems, _shownMotion) = found;
                RefreshTypeDiagnostics();
            });
            PictureProblemsChecked = _pictureWork.Ask([.. pictures]);
        }, DispatcherPriority.Background);
    }

    private static bool IsPicture(GraphNodeSnapshot node) => ProceduralResourceSchema.Name(node.Kind) is "ProceduralTexture" or "ProceduralMaterial";

    private static void Collect(GraphSnapshot graph, IReadOnlyList<Guid> path, List<PictureAt> pictures)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsPicture(node)) pictures.Add(new(node, path, graph.Connections, false));
            else if (node.ChildGraph is { } child) Collect(child, [.. path, node.Id], pictures);
        }
    }

    private (PictureProblem[] Problems, int Motion) CheckPictures(PictureAt[] pictures)
    {
        // #391: whether a texture moves matters only while the project checks a renderer.
        if (TargetRenderers.Current.Count > 0)
            foreach (var picture in pictures)
                if (ProceduralResourceSchema.Name(picture.Picture.Kind) == "ProceduralTexture") TextureMotion.Check(picture.Picture);
        var known = _checkedPictures;
        var now = new Dictionary<Guid, (PictureAt, PictureProblem?)>();
        var problems = new List<PictureProblem>();
        foreach (var picture in pictures)
        {
            // The graph of a picture that is closed stays the same object until it is edited.
            var problem = known.TryGetValue(picture.Picture.Id, out var before) && ReferenceEquals(before.At.Picture.ChildGraph, picture.Picture.ChildGraph) &&
                ReferenceEquals(before.At.Picture.Parameters, picture.Picture.Parameters) && before.At.OnCanvas == picture.OnCanvas && before.At.Picture.Name == picture.Picture.Name &&
                before.At.Path.SequenceEqual(picture.Path) && before.At.Around.SequenceEqual(picture.Around) ? before.Problem : Check(picture);
            now[picture.Picture.Id] = (picture, problem);
            if (problem is not null) problems.Add(problem);
        }
        _checkedPictures = now;
        return ([.. problems], TextureMotion.Version);
    }

    private static PictureProblem? Check(PictureAt at)
    {
        try
        {
            // How large a picture is does not depend on where its lines come from.
            var picture = PictureLineBinding.WithDrawnLines(at.Picture);
            if (PixelProgramCompiler.TooLarge(ProceduralResourceSchema.Name(picture.Kind)!, ProceduralResourceSchema.ReadEffective(picture), picture,
                    at.Around.ToLookup(edge => edge.TargetNodeId)) is not { } error) return null;
            PixelProgramCompiler.IsLimit(error, out var node);
            return new(at.Picture.Id, at.Picture.Name, at.Path, at.OnCanvas, node, error.Message);
        }
        // A graph that is not complete is told by the preview and by the compiler.
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException) { return null; }
    }

    private IEnumerable<GraphProblemViewModel> PictureProblems(IReadOnlyDictionary<Guid, GraphNodeViewModel> nodes)
    {
        foreach (var problem in _pictureProblems)
        {
            if (problem.OnCanvas)
            {
                // The picture's own graph is open.
                var shown = problem.Node is { } id ? nodes.GetValueOrDefault(id) : null;
                shown ??= nodes.Values.FirstOrDefault(node => ProceduralGraph.IsResult(node.BaseDefinition.Kind));
                if (shown is not null) yield return new(shown, problem.Message);
            }
            else if (nodes.GetValueOrDefault(problem.Path.Count > 0 ? problem.Path[0] : problem.Picture) is { } owner)
                yield return new(owner, $"{problem.Name}: {problem.Message}", () => OpenPicture(problem));
        }
    }

    private void OpenPicture(PictureProblem problem)
    {
        _document.NavigateToNode([.. _graphPath, .. problem.Path], problem.Picture, frameSelection: false);
        // A linked group that is locked does not open.
        if (_document.Nodes.FirstOrDefault(node => node.Id == problem.Picture) is not { } picture) return;
        _document.ShowCardGraph(picture, CardGraph.OpensAsNodes(picture.Parameters, picture.ChildGraph), problem.Node is { } node ? [node] : null);
    }
}
