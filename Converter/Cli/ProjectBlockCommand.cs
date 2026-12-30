using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Services.Native;

/// <summary>
/// "slots" and "globals-list" (#589, docs/design/slot-list-binary.md): make the block of a project's render target slots or of its global game I/O,
/// which a game reads without JSON. Core reads the project settings and writes the block. Exit codes: 0 written or up to date, 1 stale (--verify) or failed, 2 wrong arguments.
/// </summary>
internal static class ProjectBlockCommand
{
    private const int SlotBytes = 808; // LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ConvertSlots(byte[] json, ulong byteCount, byte[] block, uint capacity, out uint size, byte[] message, ulong messageCapacity);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ConvertGlobals(byte[] json, ulong byteCount, byte[]? block, ulong capacity, out ulong size, byte[] message, ulong messageCapacity);

    /// <summary>command: "slots" or "globals-list".</summary>
    public static int Run(string command, IReadOnlyList<string> args)
    {
        try { return Write(command, args); }
        catch (Exception exception) when (exception is IOException or InvalidDataException or InvalidOperationException or UnauthorizedAccessException or
            ArgumentException or DllNotFoundException or EntryPointNotFoundException)
        {
            Console.Error.WriteLine(exception.Message);
            return 1;
        }
    }

    private static int Write(string command, IReadOnlyList<string> args)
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
                default: return Wrong(command, $"Unknown, repeated or incomplete option '{args[index]}'.");
            }
        }
        if (project is null || output is null) return Wrong(command, "--project and --output are required.");
        if (!File.Exists(project)) throw new FileNotFoundException($"The project settings file {project} does not exist.");
        var block = command == "slots" ? Slots(File.ReadAllBytes(project), project) : Globals(File.ReadAllBytes(project), project);
        // A wrong path must not cost a file of something else.
        var present = File.Exists(output) ? File.ReadAllBytes(output) : null;
        if (present is { Length: > 0 } && !present.AsSpan().StartsWith(block.AsSpan(0, 4)))
            throw new InvalidDataException($"{output} is not a file of \"LiberaFxConverter {command}\"; it is left as it is. Use another name or move the file.");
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
        Console.Error.WriteLine($"The file of \"{command}\" is out of date. Run the same command without --verify.");
        return 1;
    }

    private static byte[] Slots(byte[] json, string project)
    {
        var block = new byte[SlotBytes];
        var message = new byte[512];
        var result = CoreLibrary.Function<ConvertSlots>("libera_render_target_slots_convert")(json, (ulong)json.Length, block, SlotBytes, out var size, message, (ulong)message.Length);
        if (result != 0) throw Refused(project, message);
        return block[..(int)size];
    }

    private static byte[] Globals(byte[] json, string project)
    {
        var message = new byte[512];
        var convert = CoreLibrary.Function<ConvertGlobals>("libera_global_io_convert_list");
        convert(json, (ulong)json.Length, null, 0, out var size, message, (ulong)message.Length); // the size
        var block = new byte[size];
        if (size == 0 || convert(json, (ulong)json.Length, block, size, out _, message, (ulong)message.Length) != 0) throw Refused(project, message);
        return block;
    }

    private static InvalidDataException Refused(string project, byte[] message) =>
        new($"{project}: {Encoding.UTF8.GetString(message, 0, Array.IndexOf(message, (byte)0))}");

    private static int Wrong(string command, string message)
    {
        Console.Error.WriteLine(message);
        Console.Error.WriteLine($"Usage: LiberaFxConverter {command} --project <project.lfxsettings> --output <file> [--verify]");
        return 2;
    }
}
