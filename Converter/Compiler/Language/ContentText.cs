using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #648 (docs/design/carina-grammar.md): what the text of a content knows of its node. The content of a definition is the text of a Code node with three more forms: <c>Shape : setting</c> with
/// <c>Shape == .circle ? a : b</c>, <c>Value : input Any</c>, and an input that reads something while no wire is there. A pin is its id with a capital first letter, so a line can have the name of the id.
/// One of these is made for each reading, with the settings of one card.
/// </summary>
internal sealed class ContentText
{
    /// <summary>The types that <c>Any</c> can be: those of Add.</summary>
    public static readonly IReadOnlyList<string> Widths = ["Float", "FloatX2", "FloatX3", "FloatX4"];
    public const string Any = "Any", Setting = "setting";

    private readonly GraphNodeDefinition _node;
    private readonly IReadOnlyDictionary<string, JsonElement> _values;
    private readonly string _width;
    private readonly Dictionary<string, string> _inputs, _outputs;
    private readonly Dictionary<string, NodeParameterDefinition> _settings;
    private readonly HashSet<string> _declared = new(StringComparer.Ordinal);

    /// <param name="values">The settings of the card, by id. One that is not there has the value of the definition.</param>
    /// <param name="width">What <c>Any</c> is in this reading.</param>
    public ContentText(GraphNodeDefinition node, IReadOnlyDictionary<string, JsonElement> values, string width = "Float")
    {
        (_node, _values, _width) = (node, values, width);
        _inputs = Inputs(node).ToDictionary(Name, StringComparer.Ordinal);
        _outputs = Outputs(node).ToDictionary(Name, StringComparer.Ordinal);
        _settings = Settings(node).ToDictionary(item => Name(item.Id), StringComparer.Ordinal);
    }

    /// <summary>Whether it is a node of LIBERA FX, which may use internal nodes.</summary>
    public bool IsStandard => _node.Namespace == "LiberaFx";

    /// <summary>A pin or a value of the definition as the text has it.</summary>
    public static string Name(string id) => char.ToUpperInvariant(id[0]) + id[1..];

    /// <summary>The pins, and the numbers of the card that have none.</summary>
    public static IEnumerable<string> Inputs(GraphNodeDefinition node) =>
        (node.InputPorts ?? []).Select(port => port.Id).Union(node.Parameters.Where(item => !item.Hidden && PortType(item.Type) is not null).Select(item => item.Id));
    /// <summary>An output without an id is called Value, as on its card.</summary>
    public static IEnumerable<string> Outputs(GraphNodeDefinition node) => node.OutputPorts?.Select(port => port.Id) ?? ["value"];
    public static IEnumerable<NodeParameterDefinition> Settings(GraphNodeDefinition node) =>
        node.Parameters.Where(item => !item.Hidden && IsSetting(item.Type) && node.InputPorts?.Any(port => port.Id == item.Id) != true);

    /// <summary>The type of a pin with this box; null for a value that is no number. Bool and whole numbers without a pin are settings.</summary>
    public static string? PortType(string type) => type switch { "float" => "Float", "vector2" => "FloatX2", "vector3" => "FloatX3", "vector4" => "FloatX4", "color" => "Color", _ => null };
    private static bool IsSetting(string type) => type is "string" or "bool" or "int" || GraphEnumDefinition.TryGetTypeId(type, out _);

    /// <summary>The settings that the text asks: another value of one can give other lines.</summary>
    public HashSet<string> Asked { get; } = new(StringComparer.Ordinal);

    public void Begin() => _declared.Clear();

    /// <summary>The type of an input as the reader knows it. Throws when the definition says something else.</summary>
    public string Input(string name, int column, string type, int typeColumn, bool reads)
    {
        if (!_inputs.TryGetValue(name, out var id))
            throw LineParser.Error(column, _settings.ContainsKey(name) ? $"'{name}' is no number. Write '{name} : setting'." : Missing("input", name, _inputs.Keys));
        var port = _node.InputPorts?.FirstOrDefault(item => item.Id == id);
        var box = _node.Parameters.FirstOrDefault(item => item.Id == id);
        var wanted = port is null ? PortType(box!.Type)! : port.PortType ?? _node.PortType;
        var isAny = _node.AnyPins.Contains(id);
        if (isAny != (type == Any) || !isAny && EffectReader.InputDefinition("GroupInput", type)?.PortType is var said && said is not null && said != wanted)
            throw LineParser.Error(typeColumn, $"The definition gives '{id}' the type {(isAny ? Any : GraphNodeDefinition.DisplayPortType(wanted))}, not {type}.");
        if (reads && box is not null) throw LineParser.Error(typeColumn, $"'{name}' has a number on its card, which stands in the definition. Only a pin without one says here what it reads.");
        if (!reads && box is null) throw LineParser.Error(typeColumn, $"'{name}' has no number on its card. Write what it reads while no wire is there: '{name} : input {type} = …'.");
        return isAny ? GraphNodeDefinition.DisplayPortType(_width) : type;
    }

    public void Declare(string name, int column)
    {
        if (!_settings.ContainsKey(name))
            throw LineParser.Error(column, _inputs.ContainsKey(name) ? $"'{name}' is a number or a pin, and no setting. Write '{name} : input Type'." : Missing("setting", name, _settings.Keys));
        if (!_declared.Add(name)) throw LineParser.Error(column, $"The setting '{name}' stands here twice.");
    }

    public void Output(string name, int column)
    {
        if (!_outputs.ContainsKey(name)) throw LineParser.Error(column, Missing("output", name, _outputs.Keys));
    }

    /// <summary>A line cannot have the name of a pin or a setting.</summary>
    public void Line(string name, int column)
    {
        if (_inputs.ContainsKey(name) || _settings.ContainsKey(name)) throw LineParser.Error(column, $"'{name}' is {(_settings.ContainsKey(name) ? "a setting" : "an input")} of the node. Take another name.");
    }

    private string Missing(string what, string name, IEnumerable<string> known) =>
        _node.InputPorts?.Any(port => port.Id == name) == true || _node.Parameters.Any(item => item.Id == name) || _outputs.ContainsValue(name) && what == "output"
            ? $"'{name}' is written with a capital letter here: {Name(name)}." : $"The definition has no {what} '{name}'.{NearNames.Hint(name, known)} There are: {EffectReader.List(known)}.";

    /// <summary>The setting with this name, which a line declares; null for another name.</summary>
    public SettingOperand? Find(string name, int column) => _settings.TryGetValue(name, out var setting)
        ? new(name, setting, _values.TryGetValue(setting.Id, out var value) ? value : setting.DefaultValue, column) : null;

    /// <summary>What of the definition no line has: a pin that does nothing was forgotten.</summary>
    public IEnumerable<string> Forgotten(IReadOnlySet<string> inputs, IReadOnlySet<string> outputs)
    {
        foreach (var name in _inputs.Keys.Where(name => !inputs.Contains(name))) yield return $"No line has the input '{name}'. Write '{name} : input {TypeWord(_inputs[name])}'.";
        foreach (var name in _settings.Keys.Where(name => !_declared.Contains(name))) yield return $"No line has the setting '{name}'. Write '{name} : setting'.";
        foreach (var name in _outputs.Keys.Where(name => !outputs.Contains(name))) yield return $"Nothing gives the output '{name}'. Write 'output {name} = …'.";
        foreach (var item in _node.Parameters.Where(item => !item.Hidden && PortType(item.Type) is null && !IsSetting(item.Type)))
            yield return $"'{item.Id}' is of the kind {item.Type}, which a content cannot read.";
    }

    private string TypeWord(string id) => _node.AnyPins.Contains(id) ? Any
        : GraphNodeDefinition.DisplayPortType(_node.InputPorts?.Any(port => port.Id == id) == true ? _node.GetInputPortType(id)! : PortType(_node.Parameters.First(item => item.Id == id).Type)!);

    public string OutputId(string name) => _outputs[name];
    public string InputId(string name) => _inputs[name];
    /// <summary>What the definition says of an output, with the width of this reading.</summary>
    public string OutputType(string name) => _node.AnyPins.Contains(AnyOutput(_outputs[name])) ? _width : _node.OutputPorts is null ? _node.PortType : _node.GetOutputPortType(_outputs[name])!;

    /// <summary>An output that is as wide as the wires, in <see cref="GraphNodeDefinition.AnyPins"/>: an input can have the same id.</summary>
    public static string AnyOutput(string id) => "output " + id;
}

/// <summary>A setting of the node, which is known while the text is read.</summary>
internal sealed record SettingOperand(string Name, NodeParameterDefinition Parameter, JsonElement Value, int Column) : Operand(Column);

/// <summary>True or false, known while the text is read: a question about a setting.</summary>
internal sealed record KnownOperand(bool Value, int Column) : Operand(Column);

internal sealed partial class LineParser
{
    private ContentText? _content;

    /// <summary>An output is no name that a line can read, and an input may have the same one.</summary>
    internal static string OutputLine(string name) => "output " + name;
    /// <summary>What an input reads while it has no wire, as a line.</summary>
    internal static string DefaultLine(string input) => input + "#default";

    /// <summary><c>Name : setting</c> and <c>Name : input Type = calculation</c>.</summary>
    private void ContentPin(Func<string, int, string> part)
    {
        var name = Take();
        _at++;
        var word = Now;
        if (word.Kind == Kind.Word && word.Text == ContentText.Setting)
        {
            _at++;
            _content!.Declare(name.Text, name.Column);
            return;
        }
        if (word.Kind != Kind.Word || word.Text != "input") throw Wrong($"'input' or 'setting' is missing after ':'; here is {word}.");
        _at++;
        var type = Now;
        var said = Name("The type of the input");
        var reads = Now.Is('=');
        var input = new EffectLine(LineForm.Input, name.Text, _content!.Input(name.Text, name.Column, said, type.Column, reads), type.Column, []);
        if (reads)
        {
            _at++;
            (_own, _nameOf) = (name.Text, index => part(name.Text, index + 2));
            var at = Now.Column;
            var value = Plain(Whole());
            _lines.Add(new(value is LiteralOperand ? LineForm.Value : LineForm.Named, DefaultLine(name.Text), "", at, [new(null, value, at)]));
        }
        _lines.Add(input);
    }

    /// <summary>A question about a setting, or null when it is one that the effect asks while it plays.</summary>
    private KnownOperand? Asked(Operand left, Token sign, Operand right)
    {
        if (left is KnownOperand flag && right is LiteralOperand { Kind: LiteralKind.Bool } other && sign.Text is "==" or "!=") return new(flag.Value == (other.Json == "true") == (sign.Text == "=="), left.Column);
        if (left is not SettingOperand setting)
            return right is SettingOperand { Parameter.Type: not "int" } last ? throw Error(last.Column, $"The setting stands first: '{last.Name} {sign.Text} …'.") : null;
        _content!.Asked.Add(setting.Parameter.Id);
        var type = setting.Parameter.Type;
        if (type == "int")
        {
            if (right is not LiteralOperand { Kind: LiteralKind.Number } number) return null;
            var order = setting.Value.GetDouble().CompareTo(double.Parse(number.Json, CultureInfo.InvariantCulture));
            return new(sign.Text switch { "==" => order == 0, "!=" => order != 0, "<" => order < 0, "<=" => order <= 0, ">" => order > 0, _ => order >= 0 }, left.Column);
        }
        if (sign.Text is not ("==" or "!=")) throw Error(sign.Column, $"'{setting.Name}' is no number: only == and != can ask for it.");
        bool same;
        if (right is not LiteralOperand value || value.Kind is not (LiteralKind.Choice or LiteralKind.Text)) throw Error(right.Column, $"'{setting.Name}' is compared with a choice, such as '{setting.Name} == .{Choices(setting.Parameter).FirstOrDefault() ?? "name"}'.");
        if (GraphEnumDefinition.TryGetTypeId(type, out _))
        {
            if (value.Kind != LiteralKind.Choice) throw Error(value.Column, $"'{setting.Name}' is a choice: {EffectReader.List(Choices(setting.Parameter).Select(name => "." + name))}.");
            same = EffectReader.ReadChoice(setting.Parameter, value.Json, value.Column).Value.GetInt64() == setting.Value.GetInt64();
        }
        else
        {
            var known = Choices(setting.Parameter).ToArray();
            var text = value.Kind == LiteralKind.Choice ? value.Json : JsonSerializer.Deserialize<string>(value.Json)!;
            if (known.Length > 0 && !known.Contains(text)) throw Error(value.Column, $"'{setting.Name}' has no choice '{text}'.{NearNames.Hint(text, known)} There are: {EffectReader.List(known)}.");
            if (known.Length == 0 && value.Kind == LiteralKind.Choice) throw Error(value.Column, $"'{setting.Name}' is a text, which stands in quotes: {setting.Name} == '{text}'.");
            same = setting.Value.GetString() == text;
        }
        return new(same == (sign.Text == "=="), left.Column);
    }

    private KnownOperand Flag(SettingOperand setting)
    {
        _content!.Asked.Add(setting.Parameter.Id);
        return new(setting.Value.GetBoolean(), setting.Column);
    }

    internal static IEnumerable<string> Choices(NodeParameterDefinition setting) => GraphEnumDefinition.TryGetTypeId(setting.Type, out var id)
        ? GraphEnumDefinition.All.TryGetValue(id, out var values) ? values.Values.Select(item => item.Name) : []
        : setting.Editor?.Choices?.Select(choice => choice.Value) ?? [];

    /// <summary>What is known already as the number, or the true or false, that it is.</summary>
    private static Operand Plain(Operand value) => value switch
    {
        KnownOperand known => new LiteralOperand(LiteralKind.Bool, known.Value ? "true" : "false", 1, null, known.Column),
        SettingOperand { Parameter.Type: "int" } number => new LiteralOperand(LiteralKind.Number, number.Value.GetRawText(), 1, null, number.Column),
        SettingOperand setting => throw Error(setting.Column, $"'{setting.Name}' is no value to calculate with. Ask for it ('{setting.Name} == … ? a : b') or hand it on to a setting of a node."),
        _ => value
    };

    /// <summary>The settings among the arguments of a call become fixed values of the node.</summary>
    private static void HandOn(GraphNodeDefinition? definition, List<LineArgument> arguments)
    {
        for (var index = 0; index < arguments.Count; index++)
        {
            if (arguments[index].Value is not SettingOperand { Parameter.Type: not "int" } setting)
            {
                arguments[index] = arguments[index] with { Value = Plain(arguments[index].Value) };
                continue;
            }
            var pins = definition is null ? null : NodePins.Of(definition, null, static _ => null);
            var taken = (arguments[index].Pin ?? pins?.Positional(index)) is { } pin ? pins?.Value(pin) : null;
            // A name of a Point Set goes only to where one is asked for: who renames the Point Set looks for both.
            if (taken is not null && (taken.Type != setting.Parameter.Type || taken.Names != setting.Parameter.Names)) throw Error(setting.Column, $"'{setting.Name}' does not fit here: '{taken.Id}' takes another kind of setting.");
            arguments[index] = arguments[index] with
            {
                Value = setting.Parameter.Type == "string" ? new LiteralOperand(LiteralKind.Text, JsonSerializer.Serialize(setting.Value.GetString()), 1, null, setting.Column)
                    : new LiteralOperand(LiteralKind.Choice, "#" + setting.Value.GetRawText(), 1, null, setting.Column)
            };
        }
    }
}
