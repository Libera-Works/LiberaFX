using LiberaFx.Converter.Gpu;

// #323 (docs/design/node-pack-contract.md, section 1): the definition file of a project's pack is read whole or refused whole, and the
// project settings say which packs are used.
internal static partial class Program
{
    private const string PulsePack = """
        {
          "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.2.0", "comment": "effects",
          "operators": [
            { "id": "Pulse", "displayName": "Pulse wave", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "graph": "0.5 + 0.5 * sin(time)" },
            { "id": "Blend", "typePolicy": "FloatBroadcast", "minInputs": 2, "graph": "lerp(a, b, amount)",
              "inputs": [{ "id": "a", "type": "Float" }, { "id": "b", "type": "Float3", "default": [0, 1, 2] }, { "id": "amount", "type": "Float", "default": 0.5, "min": 0, "max": 1, "optional": true }] }
          ]
        }
        """;

    private static void VerifyNodePackFiles()
    {
        var root = Path.Combine(AppContext.BaseDirectory, "node-packs-" + Guid.NewGuid().ToString("N"));
        string Write(string folder, string text)
        {
            var file = Path.Combine(Directory.CreateDirectory(Path.Combine(root, folder)).FullName, NodePackFile.FileName);
            File.WriteAllText(file, text);
            return file;
        }
        void Refused(string from, string to, params string[] expected)
        {
            Check(PulsePack.Contains(from, StringComparison.Ordinal), "The test replaces nothing: " + from);
            var file = Write("bad", PulsePack.Replace(from, to, StringComparison.Ordinal));
            try { NodePackFile.Read(file, "studio"); }
            catch (InvalidDataException error)
            {
                foreach (var part in expected.Append(file)) Check(error.Message.Contains(part, StringComparison.Ordinal), $"'{part}' is not in: {error.Message}");
                return;
            }
            throw new InvalidOperationException($"A pack with {to} was accepted.");
        }
        try
        {
            var good = Write("fx", PulsePack);
            var pack = NodePackFile.Read(good, "studio");
            Check(pack is { Id: "studio.nodes.fx", Version: "1.2.0", Operators.Count: 2 } && pack.Operators[0].Descriptor is { FullName: "studio.nodes.fx/Pulse", DisplayName: "Pulse wave", MinInputs: 1, MaxInputs: 1 } &&
                pack.Operators[1].Descriptor is { DisplayName: "Blend", Policy: TypePolicy.FloatBroadcast, MinInputs: 2, MaxInputs: 3 } blend &&
                blend.Inputs[1].DefaultValue.SequenceEqual([0, 1, 2]) && blend.Inputs[2] is { OptionalInDsl: true, Minimum: 0, Maximum: 1 }, "A pack is read.");

            Refused("\"schemaVersion\": 1", "\"schemaVersion\": 2", "schemaVersion");
            Refused("\"comment\": \"effects\"", "\"autor\": \"me\"", "unknown field \"autor\"");
            Refused("\"version\": \"1.2.0\"", "\"version\": \"new\"", "version", "'new'");
            Refused("\"version\": \"1.2.0\"", "\"version\": 1", "\"version\" must be a text");
            Refused("\"version\": \"1.2.0\", ", "", "\"version\" is missing");
            Refused("studio.nodes.fx", "libera.nodes.fx", "LIBERA FX's own");
            Refused("studio.nodes.fx", "other.nodes.fx", "'other'", "owner is 'studio'");
            Refused("studio.nodes.fx", "studio.fx", "not a pack id");
            Refused("\"id\": \"Blend\"", "\"id\": \"Pulse\"", "two operators", "Pulse");
            Refused("\"id\": \"Blend\"", "\"id\": \"Bl end\"", "no valid \"id\"");
            Refused("\"graph\": \"lerp(a, b, amount)\"", "\"graph\": null", "'Blend'", "\"graph\" must be a text");
            Refused("\"graph\": \"lerp(a, b, amount)\"", "\"graph\": \"lerp(a, b, amount)\", \"handler\": \"X\"", "'Blend'", "\"handler\"");
            Refused("\"FloatUnary\"", "\"Scalability\"", "'Pulse'", "typePolicy");
            Refused("\"FloatUnary\"", "\"4\"", "'Pulse'", "typePolicy");
            Refused("\"FloatUnary\"", "\"Dot\"", "'Pulse'", "Dot takes 2 inputs, not 1");
            Refused("\"minInputs\": 2", "\"minInputs\": 4", "'Blend'", "minInputs");
            Refused("\"id\": \"b\"", "\"id\": \"a\"", "'Blend'", "two inputs");
            Refused("\"type\": \"Float3\"", "\"type\": \"Matrix\"", "input 'b'", "type");
            Refused("[0, 1, 2]", "[0, 1]", "input 'b'", "default");
            Refused("[0, 1, 2]", "\"x\"", "input 'b'", "default");
            Refused("\"default\": 0.5", "\"default\": 2", "input 'amount'", "outside");
            Refused("\"optional\": true", "\"optional\": 1", "input 'amount'", "optional");
            Refused("\"operators\": [", "\"operators\": 3, \"x\": [", "unknown field");
            Refused("\"id\": \"studio.nodes.fx\"", "\"id\": \"studio.nodes.fx\", \"id\": \"studio.nodes.b\"", "id");
            Refused("{", "", "");

            // What a node of a pack says in every state of the project.
            static string Problem(string name) { Check(!GpuOperatorNames.TryParse(name, out _, out var problem), name); return problem; }
            void Says(string name, params string[] parts)
            { foreach (var part in parts) Check(Problem(name).Contains(part, StringComparison.Ordinal), $"'{part}' is not in: {Problem(name)}"); }
            NodePackChoice[] chosen = [new("studio.nodes.fx", "1.2.0")];
            ProjectNodePacks.Use([root], "studio", chosen);
            Check(ProjectNodePacks.Found.Count == 2 && ProjectNodePacks.Found.Count(item => item.Error is null) == 1, "One good pack and one refused");
            Check(GpuOperatorNames.TryParse("studio.nodes.fx/Pulse", out var pulse, out _) && !GpuOperatorNames.IsMissing(pulse) && GpuOperatorNames.IsFromPack(pulse), "An installed and chosen operator is usable");
            Says("studio.nodes.fx/Puls", "is not an operator of pack 'studio.nodes.fx' 1.2.0");
            Says("studio.nodes.sky/Pulse", "needs node pack 'studio.nodes.sky', which is not installed", "refused", Path.Combine(root, "bad"));
            ProjectNodePacks.Use([root], "studio", null);
            Says("studio.nodes.fx/Pulse", "switched off in the project settings");
            Check(GpuOperatorNames.IsMissing(pulse) && GpuOperatorNames.FullName(pulse) == "studio.nodes.fx/Pulse", "The same operator is missing when its pack is switched off, and keeps its name");
            ProjectNodePacks.Use([root], null, null);
            Says("studio.nodes.fx/Pulse", "not installed", "needs the project's \"owner\"");
            Write("bad", PulsePack);
            ProjectNodePacks.Use([root], "studio", chosen);
            Check(ProjectNodePacks.Found.All(item => item.Pack is null && item.Error!.Contains("in two files")), "One id in two folders refuses both");
            ProjectNodePacks.Use([Path.Combine(root, "none")], "studio", chosen);
            Says("studio.nodes.fx/Pulse", "not installed");
        }
        finally
        {
            ProjectNodePacks.Use([], null, null);
            Directory.Delete(root, true);
        }
    }
}
