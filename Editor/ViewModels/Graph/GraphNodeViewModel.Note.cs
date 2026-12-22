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
}
