namespace LiberaFx.Services.Bake;

/// <summary>
/// The files of one written sequence (#400): under temporary names until all are there, then in place together. What is not
/// committed leaves no trace.
/// </summary>
internal sealed class PictureSequenceFiles : IDisposable
{
    private readonly string _mark = "." + Guid.NewGuid().ToString("N") + ".tmp";
    private readonly string _name;
    private readonly string[] _files, _earlier;
    private readonly bool _madeFolder;
    private readonly List<string> _written = [];
    private bool _committed;

    public string Folder { get; }
    public string DescriptionFile => Path.Combine(Folder, _name + PictureSequenceDescription.FileSuffix);

    public PictureSequenceFiles(string folder, string name, string[] files, bool replace)
    {
        Folder = Path.GetFullPath(folder);
        _name = name;
        _files = files;
        _earlier = File.Exists(DescriptionFile) ? Earlier(replace) : [];
        foreach (var file in files)
            if (File.Exists(Path.Combine(Folder, file)) && !_earlier.Contains(file, StringComparer.OrdinalIgnoreCase))
                throw new IOException($"'{file}' is there already and does not belong to an earlier sequence '{name}'. Choose another name or folder.");
        _madeFolder = !Directory.Exists(Folder);
        Directory.CreateDirectory(Folder);
    }

    /// <summary>The name with everything that some system refuses in a file name replaced by '_'.</summary>
    public static string SafeName(string name)
    {
        var safe = string.Concat(name.Trim().Select(c => char.IsLetterOrDigit(c) || c is '-' or '_' ? c : '_'));
        return safe.Length == 0 ? "Pictures" : safe.Length > 80 ? safe[..80] : safe;
    }

    // Only names that this writer gives: a changed description must not make it touch other files.
    private string[] Earlier(bool replace)
    {
        if (!replace) throw new IOException($"'{Path.GetFileName(DescriptionFile)}' is there already. Replace it, or choose another name.");
        return PictureSequenceDescription.Read(File.ReadAllBytes(DescriptionFile)).Files.Where(file =>
            file is not null && file.StartsWith(_name + "_", StringComparison.OrdinalIgnoreCase) &&
            file.EndsWith(".png", StringComparison.OrdinalIgnoreCase) &&
            file[(_name.Length + 1)..^4].All(c => char.IsAsciiDigit(c) || c == 'x')).ToArray();
    }

    public void Add(string file, byte[] bytes)
    {
        var temporary = Path.Combine(Folder, file + _mark);
        _written.Add(temporary);
        File.WriteAllBytes(temporary, bytes);
    }

    public void Commit(PictureSequenceDescription description)
    {
        var descriptionName = Path.GetFileName(DescriptionFile);
        Add(descriptionName, description.Serialize());
        // The earlier files step aside first, so that a file that is held open stops everything before anything is lost.
        var aside = new List<string>();
        var placed = new List<string>();
        try
        {
            foreach (var file in _earlier.Append(descriptionName).Distinct(StringComparer.OrdinalIgnoreCase)
                         .Select(file => Path.Combine(Folder, file)).Where(File.Exists))
            {
                File.Move(file, file + ".old" + _mark);
                aside.Add(file);
            }
            foreach (var file in _files.Append(descriptionName).Select(file => Path.Combine(Folder, file)))
            {
                File.Move(file + _mark, file);
                placed.Add(file);
            }
        }
        catch
        {
            foreach (var file in placed) File.Move(file, file + _mark);
            foreach (var file in aside) File.Move(file + ".old" + _mark, file);
            throw;
        }
        _committed = true;
        foreach (var file in aside) Delete(file + ".old" + _mark);
    }

    public void Dispose()
    {
        foreach (var file in _written) Delete(file);
        if (!_committed && _madeFolder && !Directory.EnumerateFileSystemEntries(Folder).Any()) Directory.Delete(Folder);
    }

    private static void Delete(string file)
    {
        try { File.Delete(file); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } // a scanner may hold it; it is only a leftover
    }
}
