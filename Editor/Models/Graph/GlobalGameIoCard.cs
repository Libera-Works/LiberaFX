using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #290: what a Game I/O card with scope Global stores: the id of the project's entry, and the entry's name, type and
/// initial value as last seen, so the effect opens, plays and exports without the list. An empty id is a provisional name:
/// one that is not in the list yet.
/// </summary>
public sealed record GlobalGameIoCard(string Kind, Guid Id, string Name, int? Type, IReadOnlyList<double> Initial)
{
    public const string ScopeParameter = "scope";
    public const string IdParameter = "globalId";
    public const string InitialParameter = "globalInitial";
    public const string GlobalScope = "Global";
    public const string EffectScope = "Effect";
    /// <summary>The names of the ports in the program; the package's globals say what they are.</summary>
    public const string ReservedPrefix = "__LFX_GLOBAL_";
    private const string NameParameter = "name";
    private const string TypeParameter = "valueType";
    private const string PropertyTypeEnum = "enum:1e309707-1fa0-4d38-aed9-42d000000001";
    private const string SignalTypeEnum = "enum:1e309707-1fa0-4d38-aed9-42d000000002";

    public bool IsOutput => Kind == GlobalGameIo.OutputSignal;
    public bool IsProvisional => Id == Guid.Empty;
    /// <summary>The id the package uses: the entry's, or the one a provisional name has.</summary>
    public Guid EffectiveId => IsProvisional ? GlobalGameIo.ProvisionalId(IsOutput, Name) : Id;
    public string PortName => $"{ReservedPrefix}{(IsOutput ? "OUT" : "IN")}/{EffectiveId:D}";
    /// <summary>The entry the project's list has for the card: by id, else by name (a list that was written again).</summary>
    public GlobalGameIoEntry? Entry => GlobalGameIo.Find(Id) is { } found && found.Kind == Kind ? found
        : GlobalGameIo.FindName(IsOutput, Name) is { } named && named.Id != Guid.Empty && named.Kind == Kind && named.TypeIndex == Type ? named : null;

    /// <summary>The list's kind for a card that can be global, else null (Output Property and instance cards cannot).</summary>
    public static string? KindOf(GraphNodeKind kind) => kind.Value switch
    {
        "InputProperty" => GlobalGameIo.InputProperty,
        "InputSignal" => GlobalGameIo.InputSignal,
        "OutputSignal" => GlobalGameIo.OutputSignal,
        _ => null
    };

    public static bool IsGlobal(GraphNodeKind kind, IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        KindOf(kind) is not null && Text(parameters, ScopeParameter) == GlobalScope;
    public static bool IsGlobal(GraphNodeSnapshot node) => IsGlobal(node.Kind, node.Parameters);

    public static GlobalGameIoCard? Read(GraphNodeSnapshot node) => Read(node.Kind, node.Parameters);

    /// <summary>The card, or null when it is not global. Throws when what it stores cannot be read.</summary>
    public static GlobalGameIoCard? Read(GraphNodeKind kind, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (!IsGlobal(kind, parameters)) return null;
        var listKind = KindOf(kind)!;
        var idText = Text(parameters, IdParameter);
        var id = Guid.Empty;
        if (idText.Length != 0 && !Guid.TryParse(idText, out id)) throw new InvalidDataException("A global card has an invalid id.");
        var selected = parameters?.FirstOrDefault(item => item.Id == TypeParameter)?.Value is { ValueKind: JsonValueKind.Number } value &&
            value.TryGetInt32(out var number) ? number : 0;
        // A Signal's list of types starts with "none" and has no Bool.
        int? type = listKind == GlobalGameIo.InputProperty ? selected : selected switch { 0 => null, <= 6 => selected - 1, _ => selected };
        if (type is < 0 or > GlobalGameIo.WorldPositionType) throw new InvalidDataException("A global card has an invalid value type.");
        var initial = Text(parameters, InitialParameter);
        IReadOnlyList<double> lanes = [];
        if (listKind == GlobalGameIo.InputProperty)
        {
            try { lanes = GlobalGameIo.Lanes(type!.Value, initial.Length == 0 ? null : JsonSerializer.Deserialize<JsonElement>(initial)); }
            catch (Exception ex) when (ex is JsonException or InvalidDataException) { lanes = GlobalGameIo.Lanes(type!.Value, null); } // another type's value: the list or the default gives it
        }
        return new(listKind, id, Text(parameters, NameParameter), type, lanes);
    }

    /// <summary>The parameters of a card that uses <paramref name="entry"/>.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> Use(IReadOnlyList<NodeParameterSnapshot>? parameters, GlobalGameIoEntry entry) =>
        Write(parameters, new(entry.Kind, entry.Id, entry.Name, entry.TypeIndex, entry.InitialLanes()));

    /// <summary>The parameters with a name that is not in the list; the type stays the card's own.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> UseName(GraphNodeKind kind, IReadOnlyList<NodeParameterSnapshot>? parameters, string name)
    {
        var list = With(parameters, ScopeParameter, "string", GlobalScope);
        var card = Read(kind, list)!;
        return Write(list, card with { Id = Guid.Empty, Name = name, Initial = card.Type is { } type && !IsSignal(card.Kind) ? GlobalGameIo.Lanes(type, null) : [] });
    }

    /// <summary>
    /// The parameters after the user changed one of them (<paramref name="changed"/>), so a card is always a whole one: scope
    /// Global keeps the name if it can (what no name allows becomes '_'), a name that is in the list is that entry, and scope
    /// Effect forgets the id.
    /// </summary>
    public static IReadOnlyList<NodeParameterSnapshot> Edited(GraphNodeKind kind, IReadOnlyList<NodeParameterSnapshot> parameters, string changed)
    {
        if (KindOf(kind) is not { } listKind || changed is not (ScopeParameter or NameParameter or TypeParameter)) return parameters;
        if (!IsGlobal(kind, parameters))
            return changed == ScopeParameter ? parameters.Where(item => item.Id is not (IdParameter or InitialParameter)).ToArray() : parameters;
        var card = Read(kind, parameters)!;
        if (changed == TypeParameter)
            return card.IsProvisional ? UseName(kind, parameters, card.Name) // the initial value of the new type
                : throw new InvalidDataException($"The type of global '{card.Name}' is set in the project's list.");
        var name = card.Name.Trim();
        if (changed == ScopeParameter) name = Suggest(name);
        else if (name.Length > 0) GlobalGameIo.RequireName(name);
        return GlobalGameIo.FindName(listKind == GlobalGameIo.OutputSignal, name) is { } entry && entry.Kind == listKind && entry.Id != Guid.Empty &&
            (changed == NameParameter || entry.TypeIndex == card.Type) ? Use(parameters, entry) : UseName(kind, parameters, name);
    }

    /// <summary>"Wind Direction" as a name that a global can have: "Wind_Direction"; empty when nothing is left.</summary>
    public static string Suggest(string name)
    {
        var text = new string(name.Trim().Select(letter => char.IsAsciiLetterOrDigit(letter) ? letter : '_').ToArray()).TrimStart('_', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9').TrimEnd('_');
        if (text.Length > GlobalGameIo.MaximumNameLength) text = text[..GlobalGameIo.MaximumNameLength];
        return GlobalGameIo.IsValidName(text) ? text : "";
    }

    internal static IReadOnlyList<NodeParameterSnapshot> Write(IReadOnlyList<NodeParameterSnapshot>? parameters, GlobalGameIoCard card)
    {
        var signal = IsSignal(card.Kind);
        var type = signal ? card.Type switch { null => 0, GlobalGameIo.WorldPositionType => 7, { } index => index + 1 } : card.Type ?? 0;
        var list = With(parameters, ScopeParameter, "string", GlobalScope);
        list = With(list, IdParameter, "string", card.IsProvisional ? "" : card.Id.ToString("D"));
        list = With(list, NameParameter, "string", card.Name);
        list = With(list, TypeParameter, signal ? SignalTypeEnum : PropertyTypeEnum, type);
        return signal ? list : With(list, InitialParameter, "string", GlobalGameIo.Value(type, card.Initial).GetRawText());
    }

    private static bool IsSignal(string kind) => kind != GlobalGameIo.InputProperty;

    private static IReadOnlyList<NodeParameterSnapshot> With<T>(IReadOnlyList<NodeParameterSnapshot>? parameters, string id, string type, T value)
    {
        var list = parameters?.ToList() ?? [];
        var index = list.FindIndex(item => item.Id == id);
        var item = new NodeParameterSnapshot(id, type, JsonSerializer.SerializeToElement(value));
        if (index < 0) list.Add(item);
        else if (list[index].Type != type || !NodeParameter.ValuesEqual(list[index].Value, item.Value)) list[index] = item;
        else return parameters!;
        return list.AsReadOnly();
    }

    private static string Text(IReadOnlyList<NodeParameterSnapshot>? parameters, string id) =>
        parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()! : "";
}
