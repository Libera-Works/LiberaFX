using Avalonia;

namespace LiberaFx.Models.Appearance;

/// <summary>
/// The round frame of a card and of a comment. A band that fills the frame from side to side, like the header, has the radius of the
/// inner edge: with square corners of its own it covers the round ones (#598). The card is not clipped: that would cut its pins.
/// </summary>
public static class CardFrame
{
    public static readonly Thickness Border = new(2);
    public static readonly CornerRadius Radius = new(4);
    public static readonly CornerRadius CommentRadius = new(5);
    public static readonly CornerRadius HeaderRadius = Top(Radius);
    public static readonly CornerRadius CommentHeaderRadius = Top(CommentRadius);

    // A Border has its radius in the middle of its line.
    private static CornerRadius Top(CornerRadius outer) => new(outer.TopLeft - Border.Left / 2, outer.TopRight - Border.Right / 2, 0, 0);
}
