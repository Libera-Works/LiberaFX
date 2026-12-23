using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

internal static partial class PreviewProtocolTests
{
    /// <summary>
    /// An edit of a number compiles again, goes to the place where a compile would put it, or names a place the program does not
    /// have: the engine refuses that one and asks for the program. Every card of the Effect Graph is tried with each number. A lowering that puts other nodes in place of a card has to be named in
    /// PackageParameterDelta, or this fails.
    /// </summary>
    private static void VerifyDeltaReachesProgram()
    {
        static GraphNodeSnapshot Card(GraphNodeDefinition definition, params NodeParameterSnapshot[] values) =>
            new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values);
        static GraphNodeDefinition Find(string kind) => GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
        var (sent, refused, wrong) = (0, 0, new List<string>());

        void Try(GraphNodeSnapshot card, IEnumerable<(string Id, string Type)> numbers, Func<GraphNodeSnapshot, GraphSnapshot> scene)
        {
            foreach (var parameter in numbers.Where(item => item.Type is "float" or "vector2" or "vector3" or "vector4" or "color"))
            {
                var width = parameter.Type switch { "float" => 1, "vector2" => 2, "vector3" => 3, _ => 4 };
                NodeParameterSnapshot Value(double value) => new(parameter.Id, parameter.Type,
                    width == 1 ? JsonSerializer.SerializeToElement(value) : JsonSerializer.SerializeToElement(Enumerable.Repeat(value, width)));
                GraphSnapshot With(double value) => scene(card with { Parameters = [.. (card.Parameters ?? []).Where(item => item.Id != parameter.Id), Value(value)] });
                var (before, after) = (With(0.25), With(0.75));
                byte[] program;
                try { program = SpawnableGroupPackage.Compile(after).ParentBytecode; }
                catch (Exception error) when (error is InvalidDataException or NotSupportedException) { continue; } // the card needs more than this graph has
                catch (Exception error) { throw new InvalidOperationException($"{card.Name} alone does not compile.", error); }
                if (!PackageParameterDelta.TryCreatePayload(before, after, 1, out var payload)) continue;
                sent++;
                using var delta = JsonDocument.Parse(payload.AsMemory(CompiledPreviewProtocol.HeaderSize));
                foreach (var update in delta.RootElement.GetProperty("updates").EnumerateArray())
                {
                    var node = LfxbReader.IndexOf(program, update.GetProperty("nodeId").GetGuid());
                    var (slot, lane) = (update.GetProperty("inputSlot").GetInt32(), update.GetProperty("component").GetInt32());
                    var place = node < 0 ? [] : LfxbReader.Parameters(program).Where(item => item.Node == node && item.Slot == slot).ToArray();
                    if (place.Length == 0 || lane >= VmOperations.TypeWords[(int)place[0].Type]) { refused++; break; }
                    if (LfxbReader.Constant(program, node, slot)[lane] == 0.75) continue;
                    wrong.Add($"{card.Name}.{parameter.Id}");
                    break;
                }
            }
        }

        foreach (var definition in GraphNodeDefinition.All.Where(item => item.Namespace == "LiberaFx" && !SelectSchema.IsRuntime(item.Kind) && NodeAvailability.IsUsable(item, NodePlace.Effect)))
            Try(Card(definition), definition.Parameters.Select(item => (item.Id, item.Type)), card => new([card], []));

        // A Select whose choice is wired, and a variable that is set and read.
        var clock = Card(Find("EffectAge"));
        Try(Card(Find(SelectSchema.Kind)), [("in0", "float"), ("in1", "float")], card => new([clock, card], [new(clock.Id, card.Id, SelectSchema.ChooserPort, "value")]));
        NodeParameterSnapshot Name(string id) => new(id, "string", JsonSerializer.SerializeToElement("kept"));
        var (start, variable, read) = (Card(Find("OnStart")), Card(Find("Variable"), Name("name")), Card(Find("ReadVariable"), Name("name")));
        Try(Card(Find("SetVariable"), Name("name")), [("value", "float")], card => new([start, variable, read, card], [new(start.Id, card.Id, "signal", "then")]));
        Try(variable, [("initial", "float")], card => new([start, card, read], []));
        if (wrong.Count > 0) throw new InvalidOperationException("The live preview would put these numbers in the wrong place: " + string.Join(", ", wrong.Distinct()));
        if (sent - refused < 20) throw new InvalidOperationException($"Only {sent - refused} numbers go to the running preview.");
        Console.WriteLine($"Live preview: {sent - refused} numbers of the Effect Graph's cards go where a compile puts them, the engine asks for the program for {refused}.");
    }
}
