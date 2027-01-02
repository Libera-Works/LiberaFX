using System.Buffers.Binary;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;

/// <summary>
/// #589: render configurations that engine tests need and no graph makes: only the converter writes the blocks that Core reads, so the
/// engine tests read these files.
/// </summary>
internal static class RenderBlockFixtures
{
    private static byte[] Block(object configuration) => SpawnableGroupPackageBinary.DrawBlock(JsonSerializer.SerializeToUtf8Bytes(configuration));

    private static object Input(string id, params double[] defaults) => new { id, width = defaults.Length, sourceComponent = 0, defaults };

    // A ribbon through two points, in the root scope beside the Direct Draws or in their place.
    private static object Ribbon(JsonNode material, bool camera, double[][] points, double width, double[][] colors)
    {
        const string node = "0e438f2e-41c5-4321-9e03-29e7b895b93d";
        return new
        {
            nodeId = node, kind = "ribbon", assetPath = "builtin:procedural-material", proceduralMaterial = material, materials = Array.Empty<object>(), textures = Array.Empty<object>(),
            ribbon = new
            {
                version = 1, capacity = 0, sourceKind = "list", sourceNodeId = "81beac2d-d75a-43d2-8e02-4f032c2e83a6",
                facing = camera ? "camera" : "fixedUp", uvMode = "stretch", maxAge = 0, repeatLength = 1, headLength = 0, tailLength = 0,
                headRatio = 0, tailRatio = 0, headU = 0, tailU = 0, up = new[] { 0, 0, 1 },
                points = points.Zip(colors, (position, color) => new { position, width, color })
            },
            inputs = new[] { Input("width", 1), Input("tint", 1, 1, 1, 1), Input("position0", points[0]), Input("position1", points[1]) }
        };
    }

    /// <summary>The adapter package with a ribbon from red to green in its root (.ribbon.lfxp), the same turned to the camera beside the
    /// Direct Draw model (.camera-failure-plane.lfxp).</summary>
    public static void WriteRibbons(string outputPath, SpawnableGroupPackage adapter)
    {
        // The plain material, as the converter gives it to a ribbon without one.
        var compiled = JsonNode.Parse(SpawnableGroupPackage.Compile(LiberaFx.Tests.MaterialParameterFixtures.CpuRibbon()).RootRenderConfiguration)!;
        var ribbon = compiled["cpuParticles"]!.AsArray().Single(draw => draw!["kind"]?.GetValue<string>() == "ribbon")!;
        var plain = compiled["proceduralResources"]!.AsArray().Single(resource => resource!["nodeId"]!.GetValue<string>() == ribbon["proceduralMaterial"]!.GetValue<string>())!;
        byte[] With(bool camera, bool models)
        {
            var root = JsonNode.Parse(adapter.RootRenderConfiguration)!.AsObject();
            var draws = models && root["cpuParticles"] is JsonArray all ? new JsonArray([.. all.Select(draw => draw!.DeepClone())]) : [];
            draws.Add(JsonSerializer.SerializeToNode(Ribbon(plain["nodeId"]!.DeepClone(), camera, [[0, 0, 0], [2, 0, 0]], .5, [[1, 0, 0, 1], [0, 1, 0, 1]])));
            root["nodes"] = new JsonArray();
            root["cpuParticles"] = draws;
            root["proceduralResources"] = new JsonArray([.. (root["proceduralResources"] as JsonArray ?? []).Append(plain).Select(resource => resource!.DeepClone())]);
            return SpawnableGroupPackageBinary.Serialize(adapter with { RootRenderConfiguration = JsonSerializer.SerializeToUtf8Bytes(root) });
        }
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".ribbon.lfxp"), With(camera: false, models: false));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".camera-failure-plane.lfxp"), With(camera: true, models: true));
    }

    /// <summary>quality-lod-bands.lfdr: one card in band 0 of a tier with one border, 20 m at Low and 40 m at High (#571).</summary>
    public static void WriteBands(string directory) => File.WriteAllBytes(Path.Combine(directory, "quality-lod-bands.lfdr"), Block(new
    {
        type = "render_config", nodes = Array.Empty<object>(),
        drawLevels = new { hysteresis = .1, tiers = new double[][] { [20], [], [40], [], [] }, entries = new object[] { new object[] { new[] { 0 }, true, new[] { 0 }, true, true } } }
    }));

    /// <summary>The smallest procedural resources, for the engine's cache: cache-*.lfdr. Again is the same picture under another node.</summary>
    public static void WriteProceduralCache(string directory)
    {
        const uint colour = 0, time = 1025, sample = 1038; // the operations of a pixel program (LbPixelProgram.h)
        void Write(string name, params object[] resources) => File.WriteAllBytes(Path.Combine(directory, name + ".lfdr"),
            Block(new { type = "render_config", nodes = Array.Empty<object>(), proceduralResources = resources }));
        static object Resource(Guid node, uint kind, uint operation, float red, params object[] textures) => new
        {
            nodeId = node, kind = kind == 1 ? "ProceduralTexture" : "ProceduralMaterial", definition = Definition(kind, operation, [red, .5f, .25f, 1]),
            inputs = Array.Empty<object>(), textures
        };
        foreach (var (name, operation, red) in new[] { ("cache-red", colour, 1f), ("cache-red-again", colour, 1f), ("cache-orange", colour, .75f), ("cache-dark", colour, .125f), ("cache-time", time, 1f), ("cache-time-again", time, 1f) })
            Write(name, Resource(Guid.NewGuid(), 1, operation, red));
        var texture = Guid.NewGuid();
        Write("cache-sampled", Resource(texture, 1, colour, 1), Resource(Guid.NewGuid(), 2, sample, 0, new { slot = 0, producerNodeId = texture }));
    }

    // Kind 1 is a texture, 2 a material. The program has one colour, the time, or a texture.
    private static byte[] Definition(uint kind, uint operation, float[] colour)
    {
        const float none = 8388607;
        var steps = operation == 0 ? 0 : 1;
        var bytes = new byte[48 + steps * 32 + 16];
        void Word(int offset, uint value) => BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset), value);
        void Row(int row, float[] values)
        {
            for (var lane = 0; lane < 4; ++lane) BinaryPrimitives.WriteSingleLittleEndian(bytes.AsSpan(48 + row * 16 + lane * 4), values[lane]);
        }
        Word(0, 0x31584650u); Word(4, 1); Word(8, kind); Word(12, 16); Word(20, 1); // PFX1, version, kind, 16 x 16, two-sided
        BinaryPrimitives.WriteSingleLittleEndian(bytes.AsSpan(24), 1); // emission
        Word(32, (uint)steps); Word(36, 1); // steps, constant rows
        Word(40, steps == 0 ? uint.MaxValue : 1); Word(44, (uint)steps + 1); // the result: constant row 0 or register 1; registers
        if (steps != 0)
        {
            // A sample reads the UV (register 0), and its slot from the constant row.
            var sample = operation == 1038;
            Row(0, [operation, 1, sample ? 0 : none, sample ? -1 : none]);
            Row(1, [none, none, 0, 0]);
        }
        Row(steps * 2, operation == 1038 ? [colour[0], 0, 0, 0] : colour); // of a sample: its slot, and how the picture is read (#423)
        return bytes;
    }
}
