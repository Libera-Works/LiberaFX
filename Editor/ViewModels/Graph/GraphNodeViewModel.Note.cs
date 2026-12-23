namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphNodeViewModel
{
    /// <summary>#285: what a user should know about a node that works (no problem, no red frame); empty = nothing.</summary>
    public string CardNote
    {
        get => _cardNote;
        internal set
        {
            if (SetProperty(ref _cardNote, value)) OnPropertyChanged(nameof(HasCardNote));
        }
    }
    public bool HasCardNote => _cardNote.Length != 0;
    private string _cardNote = string.Empty;

    /// <summary>#328: the node runs C++ of the game, which the editor does not have. The card says so in a line; CardNote has the details.</summary>
    public bool RunsGameCode
    {
        get => _runsGameCode;
        internal set => SetProperty(ref _runsGameCode, value);
    }
    private bool _runsGameCode;
}
