using System.Text.Json;

namespace LiberaFx.Models.Graph;

public enum FigureShape { Plot, Line, Points, Arrow, Text }

/// <summary>One thing in a figure. <paramref name="Text"/> is the formula of a plot, the words of a text, and else empty.</summary>
public sealed record FigureItem(FigureShape Shape, IReadOnlyList<(double X, double Y)> Places, string Text, string Label, string Color);

/// <summary>
/// #362: a figure in a comment, as data: what to draw, in numbers of its own axes. LIBERA FX draws it each time in the colours of the theme, so it stays sharp and can be changed.
/// A comment holds up to <see cref="MaximumFigures"/> of them, one below the other. Without <paramref name="X"/> or <paramref name="Y"/> the range is that of what is in it.
/// </summary>
public sealed record CommentFigure(string Title, (double From, double To)? X, (double From, double To)? Y, bool Axes, bool Equal, IReadOnlyList<FigureItem> Items)
{
    public const string ParameterId = "figure", Type = "commentFigure";
    public const int MaximumFigures = 4, MaximumItems = 32, MaximumPlaces = 512, MaximumText = 200, MaximumLength = 16384;
    public static readonly IReadOnlyList<string> Colors = ["accent", "red", "green", "blue", "grey"];
    private static readonly string[] Keys = ["title", "x", "y", "axes", "equal", "items"];

    /// <summary>The figures of a comment; none for an empty text. Throws <see cref="InvalidDataException"/> with a sentence that says what is wrong.</summary>
    public static IReadOnlyList<CommentFigure> Parse(string? text)
    {
        if (string.IsNullOrWhiteSpace(text)) return [];
        try
        {
            using var document = JsonDocument.Parse(text);
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Array) return [Figure(root)];
            if (root.GetArrayLength() > MaximumFigures) throw Wrong($"A comment has at most {MaximumFigures} figures.");
            return [.. root.EnumerateArray().Select(Figure)];
        }
        catch (JsonException error) { throw Wrong("A figure is JSON: " + error.Message); }
    }

    private static CommentFigure Figure(JsonElement value)
    {
        Only(value, Keys, "a figure");
        if (!value.TryGetProperty("items", out var list) || list.ValueKind != JsonValueKind.Array || list.GetArrayLength() is 0 or > MaximumItems)
            throw Wrong($"A figure needs \"items\", a list of 1 to {MaximumItems}.");
        var figure = new CommentFigure(Words(value, "title"), Range(value, "x"), Range(value, "y"), Switch(value, "axes", true), Switch(value, "equal", false), [.. list.EnumerateArray().Select(Item)]);
        if (figure.X is null && figure.Items.Any(item => item.Shape == FigureShape.Plot)) throw Wrong("A figure with a \"plot\" needs \"x\", such as [0, 1].");
        return figure;
    }

    private static FigureItem Item(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Object) throw Wrong("An item of a figure is an object, such as {\"plot\": \"sin(x)\"}.");
        var shapes = Enum.GetValues<FigureShape>().Where(shape => value.TryGetProperty(Key(shape), out _)).ToArray();
        if (shapes is not [var shape]) throw Wrong("An item of a figure has one of \"plot\", \"line\", \"points\", \"arrow\" and \"text\".");
        Only(value, shape == FigureShape.Text ? [Key(shape), "at", "color"] : [Key(shape), "label", "color"], $"a \"{Key(shape)}\"");
        var color = Words(value, "color");
        if (color.Length == 0) color = Colors[0];
        if (!Colors.Contains(color)) throw Wrong($"\"{color}\" is no colour of a figure. There are {string.Join(", ", Colors)}.");
        if (shape is FigureShape.Plot or FigureShape.Text)
        {
            var words = Words(value, Key(shape));
            if (words.Length == 0) throw Wrong($"A \"{Key(shape)}\" is not empty.");
            return new(shape, shape == FigureShape.Plot ? [] : [Place(value.TryGetProperty("at", out var at) ? at : default)], words, Words(value, "label"), color);
        }
        var places = value.GetProperty(Key(shape));
        var (least, most) = shape switch { FigureShape.Arrow => (2, 2), FigureShape.Line => (2, MaximumPlaces), _ => (1, MaximumPlaces) };
        if (places.ValueKind != JsonValueKind.Array || places.GetArrayLength() < least || places.GetArrayLength() > most)
            throw Wrong(shape == FigureShape.Arrow ? "An \"arrow\" has two places: [[0, 0], [1, 1]]." : $"A \"{Key(shape)}\" has {least} to {most} places: [[0, 0], [1, 1]].");
        return new(shape, [.. places.EnumerateArray().Select(Place)], "", Words(value, "label"), color);
    }

    private static string Key(FigureShape shape) => shape.ToString().ToLowerInvariant();

    private static (double, double) Place(JsonElement value) => Two(value) ?? throw Wrong("A place in a figure is two numbers, such as [0.5, 1].");

    private static (double From, double To)? Range(JsonElement figure, string key)
    {
        if (!figure.TryGetProperty(key, out var value)) return null;
        return Two(value) is { } range && range.Item1 < range.Item2 ? range : throw Wrong($"\"{key}\" is the range of an axis, the lower number first: [0, 1].");
    }

    private static (double, double)? Two(JsonElement value) => value.ValueKind == JsonValueKind.Array && value.GetArrayLength() == 2 && Number(value[0]) is { } x && Number(value[1]) is { } y ? (x, y) : null;

    private static double? Number(JsonElement value) => value.ValueKind == JsonValueKind.Number && value.TryGetDouble(out var number) && Math.Abs(number) <= 1e9 ? number : null;

    private static string Words(JsonElement value, string key)
    {
        if (!value.TryGetProperty(key, out var words)) return "";
        return words.ValueKind == JsonValueKind.String && words.GetString()!.Trim() is { Length: <= MaximumText } text ? text : throw Wrong($"\"{key}\" is a text of at most {MaximumText} letters.");
    }

    private static bool Switch(JsonElement value, string key, bool usual) => !value.TryGetProperty(key, out var found) ? usual
        : found.ValueKind is JsonValueKind.True or JsonValueKind.False ? found.GetBoolean() : throw Wrong($"\"{key}\" is true or false.");

    private static void Only(JsonElement value, string[] keys, string what)
    {
        if (value.ValueKind != JsonValueKind.Object) throw Wrong("A figure is an object with \"items\".");
        if (value.EnumerateObject().Select(item => item.Name).FirstOrDefault(name => !keys.Contains(name)) is { } other)
            throw Wrong($"\"{other}\" does not belong to {what}. There are {string.Join(", ", keys)}.");
    }

    private static InvalidDataException Wrong(string text) => new(text);

    /// <summary>The figures as the text that a comment keeps.</summary>
    public static string Write(IReadOnlyList<CommentFigure> figures)
    {
        object One(CommentFigure figure)
        {
            var value = new Dictionary<string, object>();
            if (figure.Title.Length > 0) value["title"] = figure.Title;
            if (figure.X is { } x) value["x"] = new[] { x.From, x.To };
            if (figure.Y is { } y) value["y"] = new[] { y.From, y.To };
            if (!figure.Axes) value["axes"] = false;
            if (figure.Equal) value["equal"] = true;
            value["items"] = figure.Items.Select(item =>
            {
                var part = new Dictionary<string, object>
                {
                    [Key(item.Shape)] = item.Shape is FigureShape.Plot or FigureShape.Text ? item.Text : item.Places.Select(place => new[] { place.X, place.Y })
                };
                if (item.Shape == FigureShape.Text) part["at"] = new[] { item.Places[0].X, item.Places[0].Y };
                if (item.Label.Length > 0) part["label"] = item.Label;
                if (item.Color != Colors[0]) part["color"] = item.Color;
                return part;
            });
            return value;
        }
        return figures.Count == 0 ? "" : JsonSerializer.Serialize(figures.Count == 1 ? One(figures[0]) : figures.Select(One), Plain);
    }

    /// <summary>The figures as the value of the comment; an error when they are more than a comment can keep.</summary>
    public static JsonElement ToValue(IReadOnlyList<CommentFigure> figures) => Write(figures) is { Length: <= MaximumLength } text ? JsonSerializer.SerializeToElement(text)
        : throw Wrong($"The figures are too long for a comment: {Write(figures).Length} characters of JSON, and {MaximumLength} are possible. Use fewer places, or a \"plot\" in place of a long \"line\".");

    private static readonly JsonSerializerOptions Plain = new() { Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping };
}
