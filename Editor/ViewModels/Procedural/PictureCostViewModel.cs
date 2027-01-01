using LiberaFx.Converter.Cpu;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>When a picture is calculated. A material always is for each pixel that it draws.</summary>
public enum PictureCalculated { ForEachPixel, EveryFrame, Once, WhenAValueChanges }

/// <summary>What one card costs: how often it runs, the calculations of all its runs together, and the names of the nodes that ask for more than one run.</summary>
public sealed record CardCost(long Runs, double Calculations, IReadOnlyList<string> AskedBy);

/// <summary>A node with a large part, 0 to 1, of a picture's calculations.</summary>
public sealed record PictureShare(Guid Node, string Name, double Part, long Runs);

/// <summary>
/// What a whole picture costs (#356). It counts what runs for one pixel, not the nodes on the screen. It says how many times a simple material that is, and never whether that is much:
/// that depends on the hardware, and the hardware of today is another one in a few years.
/// </summary>
/// <param name="TimesSimple">How many times the calculations of a material that only shows a texture.</param>
/// <param name="CanBecomeTexture">The picture has no particle values, so it could be made a texture once.</param>
/// <param name="Shares">The nodes with the largest parts, the largest first.</param>
/// <param name="NormalMap">The Normal Map whose height is most of the cost and could be a texture.</param>
/// <param name="ComputedAgain">The part, 0 to 1, that goes to values computed again: more are needed at one time than the shader holds.</param>
/// <param name="Texture">The node that saves the most of it as a texture.</param>
/// <param name="Resolution">The pixels of a texture along a side, 0 for a material.</param>
/// <param name="Moves">It changes with the time.</param>
public sealed record PictureCost(double Calculations, double TimesSimple, long Noises, long TextureReads, PictureCalculated Calculated, bool CanBecomeTexture,
    IReadOnlyDictionary<Guid, CardCost> Cards, IReadOnlyList<PictureShare> Shares, string? NormalMap = null, double ComputedAgain = 0, PictureTextureHint? Texture = null,
    PictureTextures? Textures = null, int Resolution = 0, bool Moves = false)
{
    public bool ComputesMuchAgain => ComputedAgain >= PixelProgramCost.ClearPart;
    /// <summary>As a texture, the material would have less to calculate than now.</summary>
    public bool GainsAsTexture => CanBecomeTexture && TimesSimple > 1;
}

/// <summary>The different textures that a material reads (#356). More than the maximum can be edited and saved, but not exported.</summary>
/// <param name="TooMany">What is above the maximum: the place in the count, and the nodes that read that texture.</param>
public sealed record PictureTextures(int Count, int Maximum, IReadOnlyList<(int Place, string Nodes)> TooMany);

/// <summary>A node that should become a texture, and the part of the picture's calculations, 0 to 1, that this saves.</summary>
public sealed record PictureTextureHint(string Node, double Saves);

/// <summary>Why a picture has no cost: the compiler refuses it.</summary>
/// <param name="TooLarge">It does not fit. Otherwise something in it is wrong.</param>
/// <param name="Node">The node to change, if the compiler knows one.</param>
public sealed record PictureRefusal(string Message, bool TooLarge, Guid? Node, bool CanBecomeTexture);

/// <summary>Gives the costs of the picture that is open. The compiler implements it.</summary>
public interface IPictureCostSource
{
    /// <summary>Null while the picture cannot be compiled: no card has a mark, and the owner shows the <see cref="Refusal"/>.</summary>
    PictureCost? Cost { get; }
    PictureRefusal? Refusal => null;
    /// <summary>Raised on the UI thread.</summary>
    event Action? CostChanged;
}

/// <summary>The owner's total and the marks of its cards. Dispose it to stop following the source.</summary>
public sealed class PictureCostViewModel : ViewModelBase, IDisposable
{
    private readonly IPictureCostSource _source;

    public PictureCostViewModel(IPictureCostSource source)
    {
        _source = source;
        _source.CostChanged += OnCostChanged;
    }

    public PictureCost? Cost => _source.Cost;
    public PictureRefusal? Refusal => _source.Refusal;
    /// <summary>The picture could be a texture, and that would take calculations away or make it fit.</summary>
    public bool OffersTexture => Refusal is { CanBecomeTexture: true } || Cost is { GainsAsTexture: true };

    /// <summary>The user asked for "Make this a texture". The owner does it, as one undo step.</summary>
    public event Action? TextureRequested;
    public void RequestTexture() { if (OffersTexture) TextureRequested?.Invoke(); }

    /// <summary>The user asked for a node by its part of the calculations.</summary>
    public event Action<Guid>? NodeRequested;
    public void RequestNode(Guid node) => NodeRequested?.Invoke(node);

    /// <summary>The mark of a card, or null for a card that runs once or not at all.</summary>
    public CardCost? CardMark(Guid card) => Cost is { } cost && cost.Cards.TryGetValue(card, out var found) && found.Runs > 1 ? found : null;

    private void OnCostChanged() => OnPropertyChanged(string.Empty);
    public void Dispose() => _source.CostChanged -= OnCostChanged;
}
