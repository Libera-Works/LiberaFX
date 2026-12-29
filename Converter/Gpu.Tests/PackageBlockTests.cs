using System.Buffers.Binary;
using System.Text;
using LiberaFx.Converter.Gpu;

// #589: the writer of a package's binary blocks. Core's reader has the same bytes in Core/tests/Package/PackageBlockTests.cpp, and that test
// writes blocks by the definition itself, so the two writers and the reader hold each other.
internal static class PackageBlockTests
{
    private const string Smallest = """{"version":1,"containers":["00112233-4455-6677-8899-aabbccddeeff"],"programs":[]}""";

    private const string Drawn = """{"type":"render_config","nodes":[],"sortGroups":[{"globalOrder":-5}]}""";

    public static void Run()
    {
        GpuWork();
        RenderConfiguration();
        Console.WriteLine("Package blocks: fixed bytes, back to JSON, and what is refused.");
    }

    private static void RenderConfiguration()
    {
        static byte[] Write(string json) => PackageBlock.Write(PackageBlocks.DrawBlock, Encoding.UTF8.GetBytes(json));
        var block = Write(Drawn);
        var scope = PackageBlocks.DrawBlock.Records[0].Size;
        var group = 64 + (scope + 15) / 16 * 16;
        Check(block.Length == group + 4 + 6 && block.AsSpan(0, 4).SequenceEqual("LFDR"u8) && block.AsSpan(group + 4).SequenceEqual("\0Game\0"u8), "the smallest render configuration has its view and its Sort Group");
        int[] words = [PackageBlocks.DrawBlock.Version, block.Length, 2, group + 4, 6, 0, 0, 0, scope, 1, 64, 1, 4, 1, group];
        for (var index = 0; index < words.Length; index++)
            Check(BinaryPrimitives.ReadInt32LittleEndian(block.AsSpan(4 + index * 4)) == words[index], $"word {index + 1} of the header and the directory");
        Check(BinaryPrimitives.ReadInt32LittleEndian(block.AsSpan(group)) == -5, "a number stands as it is");
        Check(Write(Encoding.UTF8.GetString(PackageBlock.Read(PackageBlocks.DrawBlock, block))).AsSpan().SequenceEqual(block), "a block becomes JSON that gives the block");

        foreach (var (json, place) in new[]
        {
            (Drawn.Replace("\"nodes\"", "\"extra\":1,\"nodes\""), "extra"), (Drawn.Replace("render_config", "scene"), "type"), (Drawn.Replace("-5", "1.5"), "globalOrder"),
            (Drawn.Replace("[]", "[{\"kind\":\"ribbon\"}]"), "nodes"), (Drawn.Replace("[]", "3"), "nodes"),
        })
            Refused(PackageBlocks.DrawBlock, json, place);
        for (var length = 0; length < block.Length; length++) Damaged(PackageBlocks.DrawBlock, block[..length]);
        for (var at = 0; at < block.Length; at++)
            foreach (var value in new byte[] { 0, 1, 0x7f, 0xff })
            {
                var changed = block.ToArray();
                changed[at] = value;
                try { PackageBlock.Read(PackageBlocks.DrawBlock, changed); }
                catch (InvalidDataException) { }
            }
        foreach (var (other, message) in new[] { (Encoding.UTF8.GetBytes(Drawn), "export the effect again"), (GpuBlock(), "LFDR") })
            try { PackageBlock.Read(PackageBlocks.DrawBlock, other); throw new Exception("Another form was read as a render configuration"); }
            catch (InvalidDataException error) { Check(error.Message.Contains(message, StringComparison.Ordinal), $"'{error.Message}' names '{message}'"); }
    }

    private static byte[] GpuBlock() => Write(Smallest);

    private static void GpuWork()
    {
        var block = Write(Smallest);
        var scope = PackageBlocks.GpuBlock.Records[0].Size;
        var container = 64 + (scope + 15) / 16 * 16;
        Check(block.Length == container + 16 + 1 && block.AsSpan(0, 4).SequenceEqual("LFGE"u8), "the smallest block has a header, two tables and the empty name");
        int[] words = [PackageBlocks.GpuBlock.Version, block.Length, 2, block.Length - 1, 1, 0, 0, 0, scope, 1, 64, 1, 16, 1, container];
        for (var index = 0; index < words.Length; index++)
            Check(BinaryPrimitives.ReadInt32LittleEndian(block.AsSpan(4 + index * 4)) == words[index], $"word {index + 1} of the header and the directory");
        Check(Convert.ToHexString(block.AsSpan(container, 16)) == "00112233445566778899AABBCCDDEEFF", "an id stands as it is written");
        Check(Write(Smallest).AsSpan().SequenceEqual(block), "the same JSON gives the same bytes");
        Check(Write(Encoding.UTF8.GetString(PackageBlock.Read(PackageBlocks.GpuBlock, block))).AsSpan().SequenceEqual(block), "a block becomes JSON that gives the block");

        // What the tables do not know, or know differently, is refused with its place: nothing is lost without a word.
        Refused(PackageBlocks.GpuBlock, Smallest.Replace("\"programs\"", "\"extra\":1,\"programs\""), "extra");
        Refused(PackageBlocks.GpuBlock, Smallest.Replace("\"version\":1", "\"version\":2"), "version");
        Refused(PackageBlocks.GpuBlock, Smallest.Replace("ccddeeff", "ccddeefg"), "containers");
        Refused(PackageBlocks.GpuBlock, Smallest.Replace("\"containers\"", "\"programs\":3,\"containers\"").Replace(",\"programs\":[]", ""), "programs");
        Refused(PackageBlocks.GpuBlock, "[]", "");
        Refused(PackageBlocks.GpuBlock, "{", "valid JSON");

        // Cut at each length, and each byte of the numbers changed: a refusal or a block, and never another exception.
        for (var length = 0; length < block.Length; length++) Damaged(PackageBlocks.GpuBlock, block[..length]);
        for (var at = 0; at < container; at++)
            foreach (var value in new byte[] { 0, 1, 0x7f, 0xff })
            {
                var changed = block.ToArray();
                changed[at] = value;
                try { PackageBlock.Read(PackageBlocks.GpuBlock, changed); }
                catch (InvalidDataException) { }
            }
        try { PackageBlock.Read(PackageBlocks.GpuBlock, "[]"u8.ToArray()); throw new Exception("JSON was read as a block"); }
        catch (InvalidDataException error) { Check(error.Message.Contains("export the effect again", StringComparison.Ordinal), "an older tool's JSON is named"); }
    }

    private static byte[] Write(string json) => PackageBlock.Write(PackageBlocks.GpuBlock, Encoding.UTF8.GetBytes(json));

    private static void Refused(PackageBlockInfo info, string json, string place)
    {
        try { PackageBlock.Write(info, Encoding.UTF8.GetBytes(json)); }
        catch (InvalidDataException error) { Check(error.Message.Contains(place, StringComparison.Ordinal), $"'{error.Message}' names '{place}'"); return; }
        throw new Exception("Accepted: " + json);
    }

    private static void Damaged(PackageBlockInfo info, byte[] block)
    {
        try { PackageBlock.Read(info, block); }
        catch (InvalidDataException) { return; }
        throw new Exception($"Accepted a block of {block.Length} bytes");
    }

    private static void Check(bool condition, string what)
    {
        if (!condition) throw new Exception("Package blocks: " + what);
    }
}
