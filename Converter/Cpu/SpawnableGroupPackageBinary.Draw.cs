using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Converter.Cpu;

// #589 (docs/design/effect-ir.md 4.3): the render configuration of a scope is one LFDR block in the package. The compiler works on the
// JSON of RenderProgramBindings; here it becomes the block, and the block becomes JSON again for the tools.
public static partial class SpawnableGroupPackageBinary
{
    private const int LevelTiers = 5, LevelWords = LevelTiers * 2;

    /// <summary>A scope's render configuration as an engine gives it to Core (LIBERA_SPAWNABLE_RENDER_CONFIGURATION); empty when it has none.
    /// A sprite timeline has its numbers in place, and a Vertex Animation (#351) is the key of its library entry.</summary>
    public static byte[] DrawBlock(byte[] renderConfiguration) => DrawBlock(renderConfiguration, null);

    private static byte[] DrawBlock(byte[] renderConfiguration, LibraryCollector? libraries)
    {
        ArgumentNullException.ThrowIfNull(renderConfiguration);
        if (renderConfiguration.Length == 0) return [];
        JsonObject root;
        try { root = JsonNode.Parse(StrictUtf8.GetString(renderConfiguration), null, new() { MaxDepth = 256 })!.AsObject(); }
        catch (Exception error) when (error is JsonException or DecoderFallbackException or InvalidOperationException or NullReferenceException)
        {
            throw new InvalidDataException("Invalid render configuration.", error);
        }
        if (root[DrawLevelsLowering.Property] is JsonObject levels) PackLevels(levels);
        foreach (var resource in root["proceduralResources"] as JsonArray ?? [])
            if (resource?["animationFrames"] is JsonObject frames) resource["animationFrames"] = FramesKey(frames, libraries);
        return PackageBlock.Write(PackageBlocks.DrawBlock, JsonSerializer.SerializeToUtf8Bytes(root),
            libraries is null ? null : values => libraries.Add(LibrarySpriteValues, values));
    }

    private static byte[] ReadDrawBlock(byte[] block, PackageBlock.Load sprites, PackageBlock.Load frames)
    {
        if (block.Length == 0) return [];
        var root = JsonNode.Parse(PackageBlock.Read(PackageBlocks.DrawBlock, block, sprites))!.AsObject();
        if (root[DrawLevelsLowering.Property] is JsonObject levels) UnpackLevels(levels);
        foreach (var resource in root["proceduralResources"] as JsonArray ?? [])
            if (resource!["animationFrames"] is { } key)
                resource["animationFrames"] = new JsonObject { ["base64"] = Convert.ToBase64String(frames(key.GetValue<Guid>().ToByteArray(bigEndian: true))) };
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }

    // #351: the frames go to the library; an effect has their key.
    private static string FramesKey(JsonObject frames, LibraryCollector? libraries)
    {
        byte[] payload;
        try { payload = Convert.FromBase64String(frames["base64"]!.GetValue<string>()); }
        catch (Exception error) when (error is FormatException or InvalidOperationException or NullReferenceException) { throw new InvalidDataException("A Vertex Animation has no frames.", error); }
        if (payload.Length > MaximumLibraryPayloadBytes)
            throw new InvalidDataException($"A Vertex Animation has more than {MaximumLibraryPayloadBytes >> 20} MB. Use fewer frames a second or a simpler model.");
        return new Guid(libraries?.Add(LibraryVertexAnimation, payload) ?? LibraryKey(LibraryVertexAnimation, payload), bigEndian: true).ToString("D");
    }

    // An entry of the compiler has true, false or a list of bands for each tier; the block has bits (DrawLevelEntry in Blocks.json).
    private static void PackLevels(JsonObject levels)
    {
        var offAt = levels[DrawLevelsLowering.OffAtProperty] as JsonArray;
        levels.Remove(DrawLevelsLowering.OffAtProperty);
        if (levels["entries"] is not JsonArray entries) return;
        if (offAt is not null && offAt.Count != entries.Count) throw new InvalidDataException("drawLevels.offAt needs a value for each entry.");
        for (var index = 0; index < entries.Count; index++)
        {
            if (entries[index] is not JsonArray { Count: LevelTiers } tiers) throw new InvalidDataException("An entry of drawLevels lists 5 tiers.");
            var all = 0u;
            var bands = new uint[LevelWords];
            for (var tier = 0; tier < LevelTiers; tier++)
            {
                if (tiers[tier] is JsonArray list)
                    foreach (var item in list)
                    {
                        var band = item!.GetValue<int>();
                        if (band is < 0 or > 63) throw new InvalidDataException("An entry of drawLevels names a band past the 64th.");
                        bands[tier * 2 + band / 32] |= 1u << band % 32;
                    }
                else if (tiers[tier] is JsonValue value && value.TryGetValue<bool>(out var every)) all |= every ? 1u << tier : 0;
                else throw new InvalidDataException("A tier of drawLevels is true, false or a list of bands.");
            }
            entries[index] = new JsonObject { ["all"] = all, ["bands"] = new JsonArray([.. bands.Select(word => JsonValue.Create(word))]), ["offAt"] = offAt?[index]?.DeepClone() };
        }
    }

    private static void UnpackLevels(JsonObject levels)
    {
        if (levels["entries"] is not JsonArray entries) return;
        var offAt = entries.Select(entry => entry!["offAt"]?.GetValue<int>() ?? 0).ToArray();
        for (var index = 0; index < entries.Count; index++)
        {
            var all = entries[index]!["all"]!.GetValue<uint>();
            var bands = entries[index]!["bands"]!.AsArray().Select(word => word!.GetValue<uint>()).ToArray();
            entries[index] = new JsonArray([.. Enumerable.Range(0, LevelTiers).Select(tier =>
            {
                if ((all >> tier & 1) != 0) return JsonValue.Create(true);
                var list = Enumerable.Range(0, 64).Where(band => (bands[tier * 2 + band / 32] >> band % 32 & 1) != 0).ToArray();
                return list.Length == 0 ? JsonValue.Create(false) : (JsonNode)new JsonArray([.. list.Select(band => JsonValue.Create(band))]);
            })]);
        }
        if (offAt.Any(mask => mask != 0)) levels[DrawLevelsLowering.OffAtProperty] = new JsonArray([.. offAt.Select(mask => JsonValue.Create(mask))]);
    }
}
