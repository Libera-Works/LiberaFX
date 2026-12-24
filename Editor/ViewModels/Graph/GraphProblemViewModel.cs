using CommunityToolkit.Mvvm.Input;

namespace LiberaFx.ViewModels.Graph;

public sealed class GraphProblemViewModel
{
    public GraphNodeViewModel Node { get; }
    public string Message { get; }
    public IRelayCommand SelectCommand { get; }

    internal GraphProblemViewModel(GraphNodeViewModel node, string message, Action? select = null)
    {
        Node = node;
        Message = message;
        SelectCommand = new RelayCommand(select ?? (() => node.Workspace.SelectNode(node)));
    }
}

/// <summary>#391: a node that a checked renderer does not draw. No problem of the graph, so it has a list of its own below the problems.</summary>
public sealed class GraphNotDrawnViewModel(string name, string text, Action select)
{
    public string Name { get; } = name;
    public string Text { get; } = text;
    public IRelayCommand SelectCommand { get; } = new RelayCommand(select);
}
