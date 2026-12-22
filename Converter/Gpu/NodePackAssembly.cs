using System.Collections.Concurrent;
using System.Reflection;
using System.Reflection.Metadata;
using System.Reflection.PortableExecutable;
using System.Runtime.Loader;
using System.Security.Cryptography;
using IPack = LiberaFx.Nodes.IGpuNodePack; // the converter has an internal interface of the same name

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #325: the DLL of a node pack. Reading a pack only hashes it and looks at its references; none of its code runs. <see cref="Load"/> does
/// that, and only <see cref="ProjectNodePacks"/> calls it, for a content the user has trusted.
/// </summary>
/// <param name="Hash">SHA-256 of the whole file, 64 lower-case hex digits. Trust is given to this, never to a name or a path.</param>
public sealed record NodePackAssembly(string Name, string Path, string Hash)
{
    private const int MaximumBytes = 64 * 1024 * 1024;
    private static readonly AssemblyName Contract = typeof(IPack).Assembly.GetName();
    private static readonly HashSet<string> Platform = new([.. (AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") as string ?? "")
        .Split(System.IO.Path.PathSeparator).Select(System.IO.Path.GetFileNameWithoutExtension).OfType<string>()], StringComparer.OrdinalIgnoreCase);

    // By pack id: a process runs one content of a DLL. Code that has run cannot be taken back, so a new one needs a restart.
    private static readonly ConcurrentDictionary<string, Lazy<Loaded>> Used = new(StringComparer.Ordinal);
    private sealed record Loaded(string Hash, Type? Entry, string? Error);

    public static bool IsHash(string? text) => text is { Length: 64 } && text.All(char.IsAsciiHexDigitLower);

    /// <summary>Throws InvalidDataException when the DLL could not be used even with trust, so that nobody is asked about it.</summary>
    internal static NodePackAssembly Read(string packFile, string name)
    {
        if (System.IO.Path.GetFileName(name) != name || name.IndexOfAny(['/', '\\', ':']) >= 0 || !name.EndsWith(".dll", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"{packFile}: \"assembly\" must be the name of a .dll file in the pack's folder, not '{name}'.");
        var path = System.IO.Path.Combine(System.IO.Path.GetDirectoryName(packFile)!, name);
        if (!File.Exists(path)) throw new InvalidDataException($"{packFile}: the \"assembly\" '{name}' is not in the pack's folder.");
        var bytes = Bytes(path);
        CheckReferences(bytes, path);
        return new(name, path, HashOf(bytes));
    }

    private static string HashOf(byte[] bytes) => Convert.ToHexStringLower(SHA256.HashData(bytes));

    // Shared for writing: a build of the pack must not fail because the editor looks at the file. A half written file has another hash.
    private static byte[] Bytes(string path)
    {
        using var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        if (file.Length > MaximumBytes) throw new InvalidDataException($"{path}: larger than {MaximumBytes / 1024 / 1024} MB.");
        var bytes = new byte[file.Length];
        file.ReadExactly(bytes);
        return bytes;
    }

    // From the metadata: a pack has one DLL, so that the hash of that file covers all of its code.
    private static void CheckReferences(byte[] bytes, string path)
    {
        try
        {
            using var image = new PEReader(new MemoryStream(bytes, false));
            if (!image.HasMetadata) throw new InvalidDataException($"{path}: this is not a .NET assembly.");
            var metadata = image.GetMetadataReader();
            Version? built = null;
            foreach (var reference in metadata.AssemblyReferences.Select(metadata.GetAssemblyReference))
            {
                var name = metadata.GetString(reference.Name);
                if (name == Contract.Name) built = reference.Version;
                else if (!IsFramework(name))
                    throw new InvalidDataException($"{path}: it uses '{name}'. The DLL of a pack may use .NET and {Contract.Name} only.");
            }
            if (built is null) throw new InvalidDataException($"{path}: it does not use {Contract.Name}, so it is not the DLL of a node pack.");
            if (built.Major != Contract.Version!.Major || built.Minor > Contract.Version.Minor)
                throw new InvalidDataException($"{path}: it was built for {Contract.Name} {built.ToString(2)}; this version has {Contract.Version.ToString(2)}. Build the pack again.");
        }
        catch (BadImageFormatException ex) { throw new InvalidDataException($"{path}: this is not a .NET assembly ({ex.Message.TrimEnd('.')}).", ex); }
    }

    private static bool IsFramework(string name) => name is "netstandard" or "mscorlib" or "System" ||
        (name.StartsWith("System.", StringComparison.Ordinal) || name.StartsWith("Microsoft.Win32.", StringComparison.Ordinal)) && Platform.Contains(name);

    /// <summary>Runs the DLL's code. The caller has checked that the user trusts <see cref="Hash"/>.</summary>
    internal (NodePackCode? Code, string? Error) Load(NodePackFile pack)
    {
        var loaded = Used.GetOrAdd(pack.Id, _ => new(() => Start(pack.Id))).Value;
        if (loaded.Hash != Hash) return (null, $"another version of '{Name}' has already run in this process. Start the program again to use the new one");
        if (loaded.Entry is null) return (null, loaded.Error);
        // Each time: the pack's JSON may have other operators now, with the same DLL.
        try
        {
            var code = new NodePackCode(pack);
            ((IPack)Activator.CreateInstance(loaded.Entry)!).Register(code);
            code.Close();
            return (code, null);
        }
        catch (Exception ex) { return (null, Reason(ex)); }
    }

    // Whatever the pack's code throws is the pack's mistake, and must not take the editor down.
    private static string Reason(Exception ex) => (ex is TargetInvocationException { InnerException: { } inner } ? inner : ex).Message.TrimEnd('.');

    private Loaded Start(string pack)
    {
        try
        {
            // The very bytes that are hashed here are the ones that run: a file that is exchanged in between changes nothing.
            var bytes = Bytes(Path);
            if (HashOf(bytes) != Hash)
            {
                Used.TryRemove(pack, out _); // nothing has run
                return new(Hash, null, "the file has just changed");
            }
            var assembly = new Context(pack).LoadFromStream(new MemoryStream(bytes, false));
            var found = assembly.GetExportedTypes().Where(type => type is { IsClass: true, IsAbstract: false } && type.IsAssignableTo(typeof(IPack))).ToArray();
            if (found.Length != 1) throw new InvalidDataException($"it needs one public class that implements IGpuNodePack, and has {found.Length}");
            return new(Hash, found[0], null);
        }
        catch (Exception ex) { return new(Hash, null, Reason(ex)); }
    }

    /// <summary>The contract and .NET come from the program. Nothing else is looked for.</summary>
    private sealed class Context(string pack) : AssemblyLoadContext($"Node pack {pack}")
    {
        protected override Assembly? Load(AssemblyName name) =>
            name.Name == Contract.Name ? typeof(IPack).Assembly
                : IsFramework(name.Name ?? "") ? null
                : throw new FileNotFoundException($"The DLL of a node pack may use .NET and {Contract.Name} only, not '{name.Name}'.");
    }
}
