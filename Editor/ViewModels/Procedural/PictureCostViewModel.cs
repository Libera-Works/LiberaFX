using LiberaFx.ViewModels.Main;

namespace LiberaFx.ViewModels.Procedural;

/// <summary>How heavy a picture is. It is told, never enforced: nothing in the editor stops because of it.</summary>
public enum PictureCostLevel { Normal, Heavy, VeryHeavy }

/// <summary>Where yellow and red begin, in weight (one Perlin noise is 1).</summary>
public readonly record struct PictureCostBorders(double Heavy, double VeryHeavy)
{
    // Made-up numbers: stage A replaces them by measured times (docs/design/procedural-textures-2.md, section 1).
    public static PictureCostBorders EveryPixel => new(12, 40);
    /// <summary>A texture that is baked once may cost more.</summary>
    public static PictureCostBorders BakedOnce => new(100, 400);

    public PictureCostLevel Of(double weight) =>
        weight >= VeryHeavy ? PictureCostLevel.VeryHeavy : weight >= Heavy ? PictureCostLevel.Heavy : PictureCostLevel.Normal;
}

/// <summary>What one card costs: how often it runs, the weight of all its runs together, and the names of the nodes that ask for more than one run.</summary>
public sealed record CardCost(long Runs, double Weight, IReadOnlyList<string> AskedBy);

/// <summary>What a whole picture costs. It counts what runs, not the nodes on the screen.</summary>
/// <param name="CanBecomeTexture">The picture has no particle values, so it could be made a texture once.</param>
/// <param name="NormalMap">The Normal Map whose height is most of the cost and could be a texture.</param>
/// <param name="ComputedAgain">The part of the weight, 0 to 1, that goes to values computed again: more are needed at one time than the shader holds.</param>
/// <param name="Texture">The node that saves the most of it as a texture.</param>
public sealed record PictureCost(long Steps, long Noises, double Weight, PictureCostBorders Borders, bool CanBecomeTexture,
    IReadOnlyDictionary<Guid, CardCost> Cards, string? NormalMap = null, double ComputedAgain = 0, PictureTextureHint? Texture = null, PictureTextures? Textures = null)
{
    /// <summary>From here on the author is told. Below it is the normal work of the compiler.</summary>
    public const double ClearPart = .25;
    public bool ComputesMuchAgain => ComputedAgain >= ClearPart;
}

/// <summary>The different textures that a material reads (#356). More than the maximum can be edited and saved, but not exported.</summary>
/// <param name="TooMany">What is above the maximum: the place in the count, and the nodes that read that texture.</param>
public sealed record PictureTextures(int Count, int Maximum, IReadOnlyList<(int Place, string Nodes)> TooMany)
{
    public PictureCostLevel Level => Count > Maximum ? PictureCostLevel.VeryHeavy : Count >= Maximum - 2 ? PictureCostLevel.Heavy : PictureCostLevel.Normal;
}

/// <summary>A node that should become a texture, and the part of the picture's weight, 0 to 1, that this saves.</summary>
public sealed record PictureTextureHint(string Node, double Saves);

/// <summary>Why a picture has no cost: the compiler refuses it.</summary>
/// <param name="TooLarge">It does not fit. Otherwise something in it is wrong.</param>
/// <param name="Node">The node to change, if the compiler knows one.</param>
public sealed record PictureRefusal(string Message, bool TooLarge, Guid? Node, bool CanBecomeTexture);

/// <summary>Gives the costs of the picture that is open. The compiler implements it.</summary>
public interface IPictureCostSource
{
    /// <summary>Null while the picture cannot be compiled: no card has a mark, and the total shows the <see cref="Refusal"/>.</summary>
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
    /// <summary>What the mark of the whole picture shows: its cost, or how near its textures are to the maximum.</summary>
    public PictureCostLevel MarkLevel => Cost?.Textures is { } textures && textures.Level > Level ? textures.Level : Level;
    public PictureCostLevel Level => Cost is { } cost ? cost.Borders.Of(cost.Weight) : PictureCostLevel.Normal;
    /// <summary>A picture that is heavy, computes much again or does not fit, and that could be a texture.</summary>
    public bool OffersTexture => Refusal is { CanBecomeTexture: true } ||
        Cost is { CanBecomeTexture: true } cost && (Level != PictureCostLevel.Normal || cost.ComputesMuchAgain);

    /// <summary>The user asked for "Make this a texture". The owner does it, as one undo step.</summary>
    public event Action? TextureRequested;
    public void RequestTexture() { if (OffersTexture) TextureRequested?.Invoke(); }

    /// <summary>The mark of a card, or null for a card that runs once or not at all.</summary>
    public (CardCost Cost, PictureCostLevel Level)? CardMark(Guid card) =>
        Cost is { } cost && cost.Cards.TryGetValue(card, out var found) && found.Runs > 1 ? (found, cost.Borders.Of(found.Weight)) : null;

    private void OnCostChanged() => OnPropertyChanged(string.Empty);
    public void Dispose() => _source.CostChanged -= OnCostChanged;
}
