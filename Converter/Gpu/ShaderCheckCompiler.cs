using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;

namespace LiberaFx.Converter.Gpu;

/// <summary>What the publisher offers, and by which hashes (SHA-256) the file is known here.</summary>
public sealed record ShaderCheckCompilerFile(Uri Address, long Size, string Hash, long LibrarySize, string LibraryHash);

/// <summary>
/// #327: the compiler of <see cref="ProjectShaderCheck"/>: dxcompiler.dll of the DirectX Shader Compiler. LIBERA FX does not ship it. The user gets it from its
/// publisher through the editor, and it is kept in the user's data folder, where the editor and the converter both look. Until both hashes match, the
/// file is data that nobody trusts: nothing of it is loaded, and only the named files are taken out of it.
/// </summary>
public static class ShaderCheckCompiler
{
    public const string Version = "1.10.2611";
    public const string Product = "DirectX Shader Compiler (DXC)";
    public const string Publisher = "Microsoft";
    /// <summary>The publisher's table that says which licence is for which file.</summary>
    public const string LicenseAddress = "https://github.com/microsoft/DirectXShaderCompiler/blob/v1.10.2611/docs/ReleaseNotes.md#licenses";
    public const string LibraryName = "dxcompiler.dll";

    // The publisher's zip has its paths with backslashes.
    private const string LibraryEntry = @"bin\x64\" + LibraryName;
    private const long LargestText = 1 << 20;
    internal static readonly string[] Texts = ["LICENSE-LLVM.txt", "LICENSE-MS.txt", "LICENCE-MIT.txt"];

    /// <summary>The release of the publisher; tests put a local stand-in here.</summary>
    public static ShaderCheckCompilerFile File { get; internal set; } = new(
        new("https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip"), 32_522_444,
        "c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113", 22_462_304, "518cca724267f5d89e1ab5610b70cdcb29311ed65bb9f20ce956f451e7245238");

    /// <summary>Whether this computer can use the compiler at all.</summary>
    public static bool IsSupported => OperatingSystem.IsWindows() && RuntimeInformation.ProcessArchitecture == Architecture.X64;

    // The same root as the editor's other data (AppDataDirectory).
    private static string Root => Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is { Length: > 0 } root ? root
        : Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "LiberaFx", "ShaderCompiler");

    /// <summary>Where this version is kept.</summary>
    public static string Folder => Path.Combine(Root, Version);

    public static bool IsInstalled => System.IO.File.Exists(Path.Combine(Folder, LibraryName));

    /// <summary>A new file for the download, in the user's data folder.</summary>
    public static FileStream CreateDownload()
    {
        Directory.CreateDirectory(Root);
        return new(Path.Combine(Root, Guid.NewGuid().ToString("N") + ".download"), FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None, 1 << 16, FileOptions.DeleteOnClose);
    }

    /// <summary>Takes the compiler out of the publisher's zip. Throws InvalidDataException when it is not exactly the file that is expected; nothing is kept then.</summary>
    public static void Install(Stream zip)
    {
        // The stream stays open from the check to the last read, so what is unpacked is what was checked.
        zip.Position = 0;
        if (zip.Length != File.Size || Hash(zip) != File.Hash) throw Unexpected();
        Directory.CreateDirectory(Root);
        // What a program left that was ended while it unpacked. Never used, and another program's own folder is younger than this.
        foreach (var left in new DirectoryInfo(Root).GetDirectories("*.new").Where(item => item.CreationTimeUtc < DateTime.UtcNow.AddHours(-1)))
            try { left.Delete(true); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
        var made = Path.Combine(Root, Guid.NewGuid().ToString("N") + ".new");
        Directory.CreateDirectory(made);
        try
        {
            zip.Position = 0;
            using (var archive = new ZipArchive(zip, ZipArchiveMode.Read, leaveOpen: true))
            {
                Take(archive, LibraryEntry, File.LibrarySize, made);
                foreach (var name in Texts) Take(archive, name, LargestText, made);
            }
            using (var library = System.IO.File.OpenRead(Path.Combine(made, LibraryName)))
                if (library.Length != File.LibrarySize || Hash(library) != File.LibraryHash) throw Unexpected();
            ProjectShaderCheck.Unload();
            if (Directory.Exists(Folder)) Directory.Delete(Folder, true);
            Directory.Move(made, Folder);
        }
        finally
        {
            if (Directory.Exists(made)) Directory.Delete(made, true);
        }
    }

    /// <summary>Deletes the compiler. Fails with an IOException while another program uses it.</summary>
    public static void Remove()
    {
        ProjectShaderCheck.Unload();
        if (Directory.Exists(Folder)) Directory.Delete(Folder, true);
    }

    /// <summary>Loads the library when it is still the expected file; zero when there is none, or another one.</summary>
    internal static IntPtr Load()
    {
        var path = Path.Combine(Folder, LibraryName);
        if (!IsSupported || !System.IO.File.Exists(path)) return IntPtr.Zero;
        try
        {
            // Nobody can write to the file between the check and the load.
            using var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            return file.Length == File.LibrarySize && Hash(file) == File.LibraryHash && NativeLibrary.TryLoad(path, out var library) ? library : IntPtr.Zero;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return IntPtr.Zero; }
    }

    // Exactly one entry with exactly this name; the name in the folder is ours, never a path from the zip.
    private static void Take(ZipArchive archive, string name, long largest, string folder)
    {
        if (archive.Entries.Where(entry => entry.FullName == name).ToArray() is not [var entry] || entry.Length > largest) throw Unexpected();
        using var from = entry.Open();
        using var to = new FileStream(Path.Combine(folder, name[(name.LastIndexOf('\\') + 1)..]), FileMode.CreateNew);
        var buffer = new byte[1 << 16];
        for (int read; (read = from.Read(buffer)) > 0;)
        {
            if (to.Length + read > largest) throw Unexpected();
            to.Write(buffer, 0, read);
        }
    }

    private static string Hash(Stream stream) => Convert.ToHexStringLower(SHA256.HashData(stream));

    private static InvalidDataException Unexpected() => new("This is not the expected file, so it was not used and not kept.");
}
