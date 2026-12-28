namespace LiberaFx.Models.Appearance;

public enum AccentPalette
{
    SchemeDefault,
    Blue,
    Purple,
    Teal,
    Orange,
    Pink
}

// FontFamily / CommentFontFamily: an installed font name, or empty for the default (comments: the UI font).
public sealed record ThemeSettings(string ColorScheme, AccentPalette AccentPalette,
    string FontFamily = "", double FontSize = ThemeSettings.DefaultFontSize,
    string CommentFontFamily = "", double CommentFontSize = ThemeSettings.DefaultCommentFontSize)
{
    public const double DefaultFontSize = 13;
    public const double DefaultCommentFontSize = 13;
    public const double LeastCaptionSize = 10;
    public const double MinimumFontSize = 9;
    public const double MaximumFontSize = 24;
    public const double MinimumCommentFontSize = 8;
    public const double MaximumCommentFontSize = 48;
}
