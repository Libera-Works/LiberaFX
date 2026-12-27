using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Services.Native;

/// <summary>
/// "slots" (#589, docs/design/slot-list-binary.md): makes the block of a project's render target slots, which a game reads without JSON.
/// Core reads the list and writes the block. Exit codes: 0 written or up to date, 1 stale (--verify) or failed, 2 wrong arguments.
/// </summary>
internal static class SlotsCommand
{
    private const int BlockBytes = 808; // LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Convert(byte[] json, ulong byteCount, byte[] block, uint capacity, out uint size, byte[] message, ulong messageCapacity);

    public static int Run(IReadOnlyList<string> args)
    {
        try { return Write(args); }
        catch (Exception exception) when (exception is IOException or InvalidDataException or InvalidOperationException or UnauthorizedAccessException or
            ArgumentException or DllNotFoundException or EntryPointNotFoundException)
        {
            Console.Error.WriteLine(exception.Message);
            return 1;
        }
    }

    private static int Write(IReadOnlyList<string> args)
    {
        string? project = null, output = null;
        var verify = false;
        for (var index = 0; index < args.Count; index++)
        {
            var value = index + 1 < args.Count && !args[index + 1].StartsWith("--", StringComparison.Ordinal) ? args[index + 1] : null;
            switch (args[index])
            {
                case "--verify": verify = true; break;
                case "--project" when value is not null && project is null: project = Path.GetFullPath(value); index++; break;
                case "--output" when value is not null && output is null: output = Path.GetFullPath(value); index++; break;
                default: return Wrong($"Unknown, repeated or incomplete option '{args[index]}'.");
            }
        }
        if (project is null || output is null) return Wrong("--project and --output are required.");
        if (!File.Exists(project)) throw new FileNotFoundException($"The project settings file {project} does not exist.");
        var block = Block(File.ReadAllBytes(project), project);
        // A wrong path must not cost a file of something else.
        var present = File.Exists(output) ? File.ReadAllBytes(output) : null;
        if (present is { Length: > 0 } && !present.AsSpan().StartsWith("LFRS"u8))
            throw new InvalidDataException($"{output} is not a slot block; it is left as it is. Use another name or move the file.");
        var stale = present is null || !present.AsSpan().SequenceEqual(block);
        if (stale && !verify)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(output)!);
            // Written beside the target and moved, so an engine never reads half a file.
            File.WriteAllBytes(output + ".tmp", block);
            File.Move(output + ".tmp", output, true);
        }
        Console.WriteLine($"{output}: {(!stale ? "up to date" : verify ? "stale" : $"written ({block.Length} bytes)")}.");
        if (!stale || !verify) return 0;
        Console.Error.WriteLine("The slot block is out of date. Run the same command without --verify.");
        return 1;
    }

    private static byte[] Block(byte[] json, string project)
    {
        var block = new byte[BlockBytes];
        var message = new byte[512];
        var result = CoreLibrary.Function<Convert>("libera_render_target_slots_convert")(json, (ulong)json.Length, block, BlockBytes, out var size, message, (ulong)message.Length);
        if (result != 0) throw new InvalidDataException($"{project}: {Encoding.UTF8.GetString(message, 0, Array.IndexOf(message, (byte)0))}");
        return block[..(int)size];
    }

    private static int Wrong(string message)
    {
        Console.Error.WriteLine(message);
        Console.Error.WriteLine("Usage: LiberaFxConverter slots --project <project.lfxsettings> --output <file> [--verify]");
        return 2;
    }
}
