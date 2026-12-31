using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

public static partial class EffectReader
{
    private sealed partial class GraphReading
    {
        /// <summary>The lines that read a value of another card (<see cref="ParameterReads"/>). They look like a value with a name, until the pins of the other line are known.</summary>
        private void Readers()
        {
            foreach (var row in _rows)
            {
                row.Reads = null;
                if (row.Closed is not null || row.Line is not { Form: LineForm.Named } line || line.Arguments[0].Value is not WireOperand { Pin: { } pin } value ||
                    !_byName.TryGetValue(value.Name, out var source) || source == row || source.IsBlock || source.Closed is not null ||
                    source.Pins.Definition is not { } definition || source.Pins.Output(pin) is not null || ParameterReads.Find(definition, pin) is not { } parameter) continue;
                row.Reads = (source, parameter);
                row.Node = ParameterReads.Make(source.Node, parameter, row.Id, row.Name);
                row.Kind = row.Node.Kind;
                row.Pins = NodePins.Of(GraphNodeDefinition.Find(row.Kind), null, all.Name);
            }
        }

        /// <summary>The constant that the card of a line looks like while its number is a formula; null for another line.</summary>
        private static GraphNodeKind? ReadConstant(JsonObject? place) =>
            Text(place?[ParameterReads.ConstantKey]) is { } word && GraphNodeDefinition.Find(new(word)) is { InputPorts: null, Parameters: [{ Id: ParameterReads.Value }] } known ? known.Kind : null;
    }
}
