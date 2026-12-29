using System.Buffers.Binary;
using System.Text;
using LiberaFx.Converter.Gpu;

// #589: the writer of a package's binary blocks. Core's reader has the same bytes in Core/tests/Package/PackageBlockTests.cpp, and that test
// writes blocks by the definition itself, so the two writers and the reader hold each other.
internal static class PackageBlockTests
{
    private const string Smallest = """{"version":1,"containers":["00112233-4455-6677-8899-aabbccddeeff"],"programs":[]}""";

    public static void Run()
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
        Refused(Smallest.Replace("\"programs\"", "\"extra\":1,\"programs\""), "extra");
        Refused(Smallest.Replace("\"version\":1", "\"version\":2"), "version");
        Refused(Smallest.Replace("ccddeeff", "ccddeefg"), "containers");
        Refused(Smallest.Replace("\"containers\"", "\"programs\":3,\"containers\"").Replace(",\"programs\":[]", ""), "programs");
        Refused("[]", "");
        Refused("{", "valid JSON");

        // Cut at each length, and each byte of the numbers changed: a refusal or a block, and never another exception.
        for (var length = 0; length < block.Length; length++) Damaged(block[..length]);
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
        Console.WriteLine("Package blocks: fixed bytes, back to JSON, and what is refused.");
    }

    private static byte[] Write(string json) => PackageBlock.Write(PackageBlocks.GpuBlock, Encoding.UTF8.GetBytes(json));

    private static void Refused(string json, string place)
    {
        try { Write(json); }
        catch (InvalidDataException error) { Check(error.Message.Contains(place, StringComparison.Ordinal), $"'{error.Message}' names '{place}'"); return; }
        throw new Exception("Accepted: " + json);
    }

    private static void Damaged(byte[] block)
    {
        try { PackageBlock.Read(PackageBlocks.GpuBlock, block); }
        catch (InvalidDataException) { return; }
        throw new Exception($"Accepted a block of {block.Length} bytes");
    }

    private static void Check(bool condition, string what)
    {
        if (!condition) throw new Exception("Package blocks: " + what);
    }
}
