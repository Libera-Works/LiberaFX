using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Shaders;

/// <summary>
/// Resource kinds. Texture3D / RwTexture3D are general 3D textures (sampled with a float3 uvw, loaded and stored
/// with an int3 / uint3 texel), for any module, not only fluids.
/// </summary>
public enum ShaderResourceKind { Buffer, RwBuffer, Texture2D, RwTexture2D, Sampler, Texture3D, RwTexture3D }

public sealed record ShaderResource(string Name, ShaderResourceKind Kind, string? Type = null, string? Format = null,
    string? Sampler = null, string? BindingName = null)
{
    /// <summary>
    /// The resource stands for several: its name has a '#', which becomes 0, 1, 2 and so on. The value names how many, in
    /// <see cref="ShaderModule.CountsFile"/>. Entries of "samples", "gradients", "sizes" and "loads" with the same name are repeated with it.
    /// </summary>
    public string? Repeat { get; init; }
    /// <summary>
    /// A buffer of a struct that is made of 16-byte rows: the engine's buffer has uint4 elements, so buffers with different
    /// numbers of rows an element can share a shader. <see cref="Layout"/> says which rows an element has. The source gives the
    /// macros &lt;Type&gt;_ROWS(layout) (how many), &lt;Type&gt;_LOAD(rows, index, layout), the body of a function that returns an
    /// element, and &lt;Type&gt;_STORE(rows, index, value, layout) before LIBERA_DECLARATIONS; LIBERA_LOAD and LIBERA_STORE keep taking the struct.
    /// </summary>
    public bool Rows { get; init; }
    /// <summary>
    /// Where a shader finds the layout word of a <see cref="Rows"/> buffer: a constant ("Shape"), an element of a constant array or of a
    /// buffer that is read ("Header[3]"), one lane of either ("Header[3].y"), or "full" for the source's &lt;Type&gt;_FULL_LAYOUT.
    /// In a float it is a whole number, not its bits.
    /// </summary>
    public string? Layout { get; init; }
    /// <summary>The parts of <see cref="Layout"/>, or null when it is "full" or cannot be read.</summary>
    public (string Name, string? Index, string Lane)? LayoutParts =>
        Layout is { } layout && layout != FullLayout && System.Text.RegularExpressions.Regex.Match(layout, @"^(\w+)(?:\[(\d+)\])?(\.[xyzw])?$") is { Success: true } match
            ? (match.Groups[1].Value, match.Groups[2].Success ? match.Groups[2].Value : null, match.Groups[3].Value) : null;
    public const string FullLayout = "full";
    /// <summary>The type of the elements in the engine's buffer.</summary>
    public string? ElementType => Rows ? "uint4" : Type;
    public bool IsWritable => Kind is ShaderResourceKind.RwBuffer or ShaderResourceKind.RwTexture2D or ShaderResourceKind.RwTexture3D;
    public bool IsTexture => Kind is ShaderResourceKind.Texture2D or ShaderResourceKind.Texture3D;
    public bool IsImage => Kind is ShaderResourceKind.RwTexture2D or ShaderResourceKind.RwTexture3D;
    public bool Is3D => Kind is ShaderResourceKind.Texture3D or ShaderResourceKind.RwTexture3D;
}

public sealed record ShaderConstant(string Name, string Type, int ArrayLength = 0);

/// <summary>A compute entry point. Formats overrides an rwTexture2D's or rwTexture3D's format for this kernel (GLSL images declare it).</summary>
public sealed record ShaderKernel(string Name, int[] Threads, Dictionary<string, string>? Formats = null)
{
    public string FormatOf(ShaderResource resource) => Formats?.GetValueOrDefault(resource.Name) ?? resource.Format!;
}

/// <summary>A value passed from the vertex to the pixel stage. Integer types are always flat.</summary>
public sealed record ShaderVarying(string Name, string Type, bool Flat = false)
{
    public bool IsFlat => Flat || Type.StartsWith("uint", StringComparison.Ordinal) || Type.StartsWith("int", StringComparison.Ordinal);
}

/// <summary>
/// Fixed-function state of a raster pass (engines that describe it in the shader file use it; the others in their glue).
/// Blend "dynamic": the engine glue picks the blend per draw (Unity: the material properties _LiberaBlendOp,
/// _LiberaSrcBlend, _LiberaDstBlend, _LiberaSrcBlendAlpha and _LiberaDstBlendAlpha; additive by default).
/// DepthOutput: the pixel main's x is written as the fragment depth and no colour is written (needs DepthWrite).
/// DepthCompare: the pass writes colour, and its depth test takes "float &lt;Name&gt;PixelDepth(&lt;Name&gt;Varyings varyings)" as the depth of the pixel.
/// </summary>
public sealed record ShaderRasterState(string Blend = "alpha", string Cull = "off", bool DepthWrite = false, string DepthTest = "always",
    bool DepthOutput = false, bool DepthCompare = false);

/// <summary>
/// A vertex + pixel pass. The source defines
/// "&lt;Name&gt;Varyings &lt;Name&gt;VertexMain(uint vertexId)" and
/// "float4 &lt;Name&gt;PixelMain(&lt;Name&gt;Varyings input)"; backends declare the
/// &lt;Name&gt;Varyings struct (position first, then Varyings) and the entry points.
/// </summary>
public sealed record ShaderPass(string Name, List<ShaderVarying> Varyings, ShaderRasterState? State = null, List<string>? Backends = null)
{
    /// <summary>Whether a backend writes this pass; without "backends" every one does.</summary>
    public bool IsFor(string backend) => Backends is null || Backends.Contains(backend, StringComparer.Ordinal);
    public string VaryingsType => Name + "Varyings";
}

/// <summary>
/// How one backend uses a profile. Templates use {0}, {1} for intrinsic arguments.
/// Missing entries fall back to the backend's defaults (global resources).
/// </summary>
public sealed record ShaderProfileBackend
{
    public bool DeclareResources { get; init; } = true;
    public string? ContextParams { get; init; }
    public string? ContextArgs { get; init; }
    public string? Before { get; init; }
    public string? After { get; init; }
    public Dictionary<string, string> Inserts { get; init; } = [];
    public Dictionary<string, string> Loads { get; init; } = [];
    public Dictionary<string, string> Samples { get; init; } = [];
    public Dictionary<string, string> Gradients { get; init; } = [];
    public Dictionary<string, string> Sizes { get; init; } = [];
    public Dictionary<string, string> Constants { get; init; } = [];
    /// <summary>Shared .lsl files spliced into the source for this backend only (as the module's "imports").</summary>
    public List<string> Imports { get; init; } = [];
}

/// <summary>
/// Where a backend writes a profile, relative to its plugin root. ModulePath (compute): the source file with what
/// the engine's executor of work lists (#574) must know of the module: for Unreal the parameter struct, the shader classes and their tables, for
/// Unity the names, for Godot the text of each kernel. Without it none is written.
/// </summary>
public sealed record ShaderProfileOutput(string Path, string? Guard = null, string? CppNamespace = null, string? CppSymbol = null,
    string? ShaderName = null, string? ModulePath = null)
{
    /// <summary>Unity, compute only: a second file with the same text for the DXC compiler, which the plugin loads on Direct3D 12 (#577).</summary>
    public string? Direct3D12Path { get; init; }
}

public sealed record ShaderProfile
{
    // Inserts shared by every backend (LIBERA_INSERT(name) lines in the source).
    public Dictionary<string, string> Inserts { get; init; } = [];
    public Dictionary<string, ShaderProfileBackend> Backends { get; init; } = [];
    public Dictionary<string, ShaderProfileOutput> Outputs { get; init; } = [];
}

/// <summary>A portable shader module: a declaration (.shader.json) and its source (.lsl).</summary>
public sealed record ShaderModule
{
    public int SchemaVersion { get; init; } = 1;
    public required string Id { get; init; }
    public int Version { get; init; } = 1;
    /// <summary>The manifest gets the SHA-256 of each output: a project's own version of the shader is made from exactly one shipped text (#327).</summary>
    public bool Fingerprint { get; init; }
    public required string Prefix { get; init; }
    public required string Source { get; init; }
    /// <summary>
    /// Shared .lsl files (paths relative to the module folder, inside the shaders root) spliced
    /// into this module's source: their part before LIBERA_DECLARATIONS (types) goes before the
    /// declarations, the rest (functions) after them. They use this module's resources and constants.
    /// </summary>
    public List<string> Imports { get; init; } = [];
    public List<ShaderResource> Resources { get; init; } = [];
    public List<ShaderConstant> Constants { get; init; } = [];
    public List<ShaderKernel> Kernels { get; init; } = [];
    public List<ShaderPass> Passes { get; init; } = [];
    public Dictionary<string, ShaderProfile> Profiles { get; init; } = [];

    // Filled by Load: the module folder and its texts (source, snippets).
    [JsonIgnore] public string Directory { get; init; } = "";
    [JsonIgnore] public string SourceText { get; init; } = "";
    [JsonIgnore] public Dictionary<string, string> Snippets { get; init; } = [];
    // Backend imports (profile backends' "imports"), by their path as written.
    [JsonIgnore] public Dictionary<string, string> ImportTexts { get; init; } = [];

    /// <summary>The numbers a "repeat" names, in the shaders root. Tools/Write-LimitsHeader.py writes it.</summary>
    public const string CountsFile = "Counts.generated.json";

    public static readonly JsonSerializerOptions Json = new()
    {
        PropertyNameCaseInsensitive = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        Converters = { new JsonStringEnumConverter(JsonNamingPolicy.CamelCase) },
        ReadCommentHandling = JsonCommentHandling.Skip,
        AllowTrailingCommas = true
    };

    public static ShaderModule Load(string declarationPath)
    {
        var module = JsonSerializer.Deserialize<ShaderModule>(File.ReadAllText(declarationPath), Json)
            ?? throw new InvalidDataException($"{declarationPath}: empty shader module.");
        var directory = Path.GetDirectoryName(Path.GetFullPath(declarationPath))!;
        var repeated = Repeated(module, Path.Combine(Path.GetDirectoryName(directory)!, CountsFile), declarationPath);
        module = Expand(module, repeated);
        string Read(string relative, string? root = null)
        {
            var path = Path.GetFullPath(Path.Combine(directory, relative));
            if (!path.StartsWith((root ?? directory) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) // not a neighbour whose name begins the same
                throw new InvalidDataException($"{declarationPath}: '{relative}' leaves the {(root is null ? "module folder" : "shaders root")}.");
            return Each(File.ReadAllText(path).Replace("\r\n", "\n"), repeated);
        }
        var snippets = new Dictionary<string, string>(StringComparer.Ordinal);
        var shadersRoot = Path.GetDirectoryName(directory)!;
        var importTexts = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var profile in module.Profiles.Values)
        {
            foreach (var file in profile.Inserts.Values) snippets[file] = Read(file);
            foreach (var backend in profile.Backends.Values)
            {
                foreach (var file in backend.Inserts.Values) snippets[file] = Read(file);
                if (backend.Before is { } before) snippets[before] = Read(before);
                if (backend.After is { } after) snippets[after] = Read(after);
                foreach (var file in backend.Imports) importTexts[file] = Read(file, shadersRoot);
            }
        }
        var source = Compose(Read(module.Source), module.Imports.Select(item => (item, Read(item, shadersRoot))), declarationPath);
        module = module with { Directory = directory, SourceText = source, Snippets = snippets, ImportTexts = importTexts };
        module.Validate(declarationPath);
        return module;
    }

    private static Dictionary<string, int> Repeated(ShaderModule module, string countsPath, string declarationPath)
    {
        var result = new Dictionary<string, int>(StringComparer.Ordinal);
        foreach (var resource in module.Resources)
        {
            if (resource.Repeat is null != !resource.Name.Contains('#'))
                throw new InvalidDataException($"{declarationPath}: '{resource.Name}' needs both a '#' in its name and a \"repeat\", or neither.");
            if (resource.Repeat is not { } count) continue;
            var counts = File.Exists(countsPath) ? JsonSerializer.Deserialize<Dictionary<string, int>>(File.ReadAllText(countsPath), Json)! : [];
            if (counts.GetValueOrDefault(count) < 1) throw new InvalidDataException($"{declarationPath}: '{resource.Name}' is repeated '{count}' times, a number that {CountsFile} does not have.");
            result.Add(resource.Name, counts[count]);
        }
        return result;
    }

    private static ShaderModule Expand(ShaderModule module, Dictionary<string, int> repeated)
    {
        if (repeated.Count == 0) return module;
        Dictionary<string, string> Entries(Dictionary<string, string> entries) => entries.SelectMany(entry => repeated.TryGetValue(entry.Key, out var count)
            ? Enumerable.Range(0, count).Select(index => KeyValuePair.Create(At(entry.Key, index), At(entry.Value, index))) : [entry]).ToDictionary(StringComparer.Ordinal);
        return module with
        {
            Resources = [.. module.Resources.SelectMany(resource => repeated.TryGetValue(resource.Name, out var count)
                ? Enumerable.Range(0, count).Select(index => resource with { Name = At(resource.Name, index), Repeat = null }) : [resource])],
            Profiles = module.Profiles.ToDictionary(profile => profile.Key, profile => profile.Value with
            {
                Backends = profile.Value.Backends.ToDictionary(backend => backend.Key, backend => backend.Value with
                {
                    ContextParams = backend.Value.ContextParams is { } parameters ? Each(parameters, repeated) : null,
                    ContextArgs = backend.Value.ContextArgs is { } arguments ? Each(arguments, repeated) : null,
                    Samples = Entries(backend.Value.Samples), Gradients = Entries(backend.Value.Gradients), Sizes = Entries(backend.Value.Sizes), Loads = Entries(backend.Value.Loads)
                })
            })
        };
    }

    // A "##" of a macro stays.
    private static string At(string text, int index) => System.Text.RegularExpressions.Regex.Replace(text, "(?<!#)#(?!#)", index.ToString(System.Globalization.CultureInfo.InvariantCulture));

    // LIBERA_EACH(Name_#){text}: the text once for each of the repeated resource, with its number for '#'.
    private static string Each(string text, Dictionary<string, int> repeated) => !text.Contains(PortableSource.Each, StringComparison.Ordinal) ? text :
        PortableSource.ExpandEach(text, (name, body) => repeated.TryGetValue(name, out var count)
            ? string.Concat(Enumerable.Range(0, count).Select(index => At(body, index)))
            : throw new InvalidDataException($"{PortableSource.Each}: the module repeats no resource '{name}'."));

    private static (string Head, string Tail) SplitAtDeclarations(string source)
    {
        var marker = PortableSource.MatchCode(source, new(@"^[ \t]*" + PortableSource.Declarations + @"[ \t]*\n", System.Text.RegularExpressions.RegexOptions.Multiline));
        return marker.Success ? (source[..marker.Index], source[(marker.Index + marker.Length)..]) : ("", source);
    }

    /// <summary>Splices imports into a source: their types before the declarations, their functions after them.</summary>
    public static string Compose(string own, IEnumerable<(string Path, string Text)> imports, string declarationPath)
    {
        var parts = imports.ToArray();
        if (parts.Length == 0) return own;
        var heads = new System.Text.StringBuilder();
        var tails = new System.Text.StringBuilder();
        foreach (var (path, text) in parts)
        {
            if (PortableSource.BlankComments(text).Contains(PortableSource.Kernels, StringComparison.Ordinal))
                throw new InvalidDataException($"{declarationPath}: import '{path}' cannot hold kernels.");
            var (head, tail) = SplitAtDeclarations(text);
            // Guarded per import: one engine shader can include two generated libraries that import the same module
            // (an Unreal .usf including LiberaPixelMaterial.ush and LiberaParticleSprite.ush, both with LiberaMath).
            var guard = ImportGuard(path);
            if (head.Trim().Length != 0)
                heads.Append(GuardBlock(guard + "_TYPES", head.TrimEnd('\n')));
            tails.Append(GuardBlock(guard, tail.TrimEnd('\n'))).Append('\n');
        }
        var (ownHead, ownTail) = SplitAtDeclarations(own);
        return heads.ToString() + ownHead + PortableSource.Declarations + "\n" + tails + ownTail;
    }

    /// <summary>The include guard of an import, from its file name: ../GpuShared/LiberaMath.lsl is LIBERA_IMPORT_LIBERAMATH.</summary>
    public static string ImportGuard(string path) =>
        "LIBERA_IMPORT_" + System.Text.RegularExpressions.Regex.Replace(
            Path.GetFileNameWithoutExtension(path).ToUpperInvariant(), "[^A-Z0-9]", "_");

    private static string GuardBlock(string guard, string text) => $"#ifndef {guard}\n#define {guard}\n{text}\n#endif\n";

    /// <summary>Every *.shader.json below a folder, in a stable order.</summary>
    public static IReadOnlyList<ShaderModule> LoadAll(string root) =>
        System.IO.Directory.EnumerateFiles(root, "*.shader.json", SearchOption.AllDirectories)
            .OrderBy(path => path, StringComparer.Ordinal).Select(Load).ToArray();

    public ShaderResource Resource(string name) => Resources.SingleOrDefault(item => item.Name == name)
        ?? throw new InvalidDataException($"Shader module '{Id}' has no resource '{name}'.");

    private bool LayoutExists((string Name, string? Index, string Lane)? parts)
    {
        if (parts is not { } at) return false;
        var type = Constants.SingleOrDefault(item => item.Name == at.Name) is { } constant ? constant.ArrayLength > 0 == at.Index is not null ? constant.Type : null
            : Resources.SingleOrDefault(item => item.Name == at.Name) is { Kind: ShaderResourceKind.Buffer, Rows: false } buffer && at.Index is not null ? buffer.Type : null;
        return at.Lane.Length == 0 ? type is "uint" or "float" : type is "uint2" or "uint3" or "uint4" or "float2" or "float3" or "float4";
    }

    private void Validate(string path)
    {
        if (SchemaVersion != 1) throw new InvalidDataException($"{path}: schemaVersion must be 1.");
        static bool Identifier(string value) => value.Length > 0 && (char.IsAsciiLetter(value[0]) || value[0] == '_') &&
            value.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');
        if (!Identifier(Id.Replace('-', '_')) || !Identifier(Prefix)) throw new InvalidDataException($"{path}: id and prefix must be identifiers.");
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var name in Resources.Select(item => item.Name).Concat(Constants.Select(item => item.Name)))
            if (!Identifier(name) || !names.Add(name)) throw new InvalidDataException($"{path}: '{name}' is not a unique identifier.");
        foreach (var resource in Resources)
        {
            if (resource.Kind is ShaderResourceKind.Buffer or ShaderResourceKind.RwBuffer && string.IsNullOrEmpty(resource.Type))
                throw new InvalidDataException($"{path}: buffer '{resource.Name}' needs a type.");
            if (resource.Rows && resource.Kind is not (ShaderResourceKind.Buffer or ShaderResourceKind.RwBuffer))
                throw new InvalidDataException($"{path}: '{resource.Name}' has rows but is not a buffer.");
            if (resource.Rows != resource.Layout is not null)
                throw new InvalidDataException($"{path}: '{resource.Name}': a buffer of rows, and nothing else, has a layout.");
            if (resource.Layout is { } layout && layout != ShaderResource.FullLayout && !LayoutExists(resource.LayoutParts))
                throw new InvalidDataException($"{path}: '{resource.Name}' has the layout '{layout}': it is \"full\", or one uint or float of a constant or of a buffer that is read, as in \"Header[3].y\".");
            if (resource.IsImage && string.IsNullOrEmpty(resource.Format))
                throw new InvalidDataException($"{path}: '{resource.Name}' needs a format (rgba16f, rgba32f).");
            if (resource.Sampler is { } sampler && Resources.SingleOrDefault(item => item.Name == sampler)?.Kind != ShaderResourceKind.Sampler)
                throw new InvalidDataException($"{path}: '{resource.Name}' samples with unknown sampler '{sampler}'.");
        }
        foreach (var kernel in Kernels)
            if (!Identifier(kernel.Name) || kernel.Threads is not [> 0, > 0, > 0])
                throw new InvalidDataException($"{path}: kernel '{kernel.Name}' needs a name and three positive thread counts.");
            else if (kernel.Formats?.Keys.FirstOrDefault(name => Resources.SingleOrDefault(item => item.Name == name)?.IsImage != true) is { } unknown)
                throw new InvalidDataException($"{path}: kernel '{kernel.Name}' sets the format of '{unknown}', which is not an rwTexture2D or rwTexture3D.");
        foreach (var pass in Passes)
        {
            if (!Identifier(pass.Name) || pass.Varyings.Count == 0)
                throw new InvalidDataException($"{path}: pass '{pass.Name}' needs a name and at least one varying.");
            var varyings = new HashSet<string>(StringComparer.Ordinal) { "position" };
            foreach (var varying in pass.Varyings)
                if (!Identifier(varying.Name) || !varyings.Add(varying.Name) || !Identifier(varying.Type))
                    throw new InvalidDataException($"{path}: pass '{pass.Name}' varying '{varying.Name}' must be a unique identifier with a type.");
            if (pass.State is not { } state) continue;
            void Known(string name, string? value, params string[] words)
            {
                if (!words.Contains(value)) throw new InvalidDataException($"{path}: pass '{pass.Name}' has the {name} '{value}'. Write one of these: {string.Join(", ", words)}.");
            }
            Known("blend", state.Blend, "alpha", "additive", "premultiplied", "opaque", "dynamic");
            Known("cull", state.Cull, "off", "back", "front");
            Known("depthTest", state.DepthTest, "always", "lessEqual", "less", "greaterEqual");
            if (state.DepthOutput && !state.DepthWrite) throw new InvalidDataException($"{path}: pass '{pass.Name}' has depthOutput, which needs depthWrite: true.");
            if (state.DepthOutput && state.DepthCompare) throw new InvalidDataException($"{path}: pass '{pass.Name}' has depthOutput and depthCompare. Keep one of them.");
        }
        foreach (var profile in Profiles.Keys)
            if (profile is not (ShaderProfiles.Compute or ShaderProfiles.Material or ShaderProfiles.Raster))
                throw new InvalidDataException($"{path}: unknown profile '{profile}'.");
        if (Profiles.ContainsKey(ShaderProfiles.Raster) && Passes.Count == 0)
            throw new InvalidDataException($"{path}: the raster profile needs passes.");
        if (Profiles.ContainsKey(ShaderProfiles.Compute) && Kernels.Count == 0)
            throw new InvalidDataException($"{path}: the compute profile needs kernels.");
        // Backend snippets are engine code; the source, shared inserts and backend imports (.lsl) must be portable.
        var shared = Profiles.Values.SelectMany(profile => profile.Inserts.Values).Distinct();
        var errors = PortableSource.Check(SourceText, Source)
            .Concat(shared.SelectMany(file => PortableSource.Check(Snippets[file], file)))
            .Concat(ImportTexts.OrderBy(item => item.Key, StringComparer.Ordinal).SelectMany(item => PortableSource.Check(item.Value, item.Key)))
            .ToArray();
        if (errors.Length != 0) throw new InvalidDataException($"{path}: portable source rules:\n" + string.Join("\n", errors));
    }
}
