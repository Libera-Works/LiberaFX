using System.Text;
using System.Text.RegularExpressions;

namespace LiberaFx.Shaders.Backends;

/// <summary>
/// What differs between shading languages: declarations, intrinsic spelling and
/// entry points. ModuleAssembler does everything else the same for every backend.
/// </summary>
internal abstract class ShaderDialect
{
    public abstract string ResourceName(ShaderModule module, ShaderResource resource);
    public abstract string ConstantName(ShaderModule module, ShaderConstant constant);
    public abstract string Load(ShaderModule module, ShaderResource resource, string index);
    public abstract string Store(ShaderModule module, ShaderResource resource, string coord, string value);
    public abstract string SampleLevel(ShaderModule module, ShaderResource resource, string uv, string lod);
    public abstract string SampleGrad(ShaderModule module, ShaderResource resource, string uv, string acrossX, string acrossY);
    public abstract string TextureSize(ShaderModule module, ShaderResource resource);
    public abstract string Splat4(string value);
    public abstract string Unroll { get; }
    public abstract string Loop { get; }
    public virtual string Prelude => "";
    public virtual string MapLanguage(string code) => code;
    public abstract string Transform(string matrix, string vector);
    public abstract string Count(ShaderModule module, ShaderResource resource);
    public abstract string AtomicAdd(ShaderModule module, ShaderResource resource, string index, string value);
    public abstract string AtomicCompareExchange(ShaderModule module, ShaderResource resource, string index, string compare, string value);
    public abstract string AtomicOr(ShaderModule module, ShaderResource resource, string index, string value);
    public abstract string AtomicMin(ShaderModule module, ShaderResource resource, string index, string value);
    public abstract string AtomicMax(ShaderModule module, ShaderResource resource, string index, string value);
    public abstract string Discard(ShaderStage stage);
    /// <summary>The whole text of one stage, without what only another stage may contain.</summary>
    public virtual string ForStage(string body, ShaderStage stage) => body;
    public abstract IReadOnlyList<ShaderBinding> Declare(ShaderModule module, StringBuilder output, bool includeWritable, ShaderUsage usage, ShaderKernel? kernel);
    // A buffer of rows (ShaderResource.Rows) is read and written through one function each; only they use the macros of its type.
    protected static string RowsLoad(string engine, string index) => $"LiberaLoad_{engine}({index})";
    protected static string RowsStore(string engine, string index, string value) => $"LiberaStore_{engine}({index},{value})";
    public string RowLoad(ShaderModule module, ShaderResource resource, string index, string row) => $"LiberaLoadRow_{ResourceName(module, resource)}({index},{row})";
    public string RowStore(ShaderModule module, ShaderResource resource, string index, string row, string value) => $"LiberaStoreRow_{ResourceName(module, resource)}({index},{row},{value})";
    protected void DeclareRows(ShaderModule module, StringBuilder output, bool includeWritable, ShaderUsage usage)
    {
        foreach (var resource in module.Resources.Where(item => item.Rows && (includeWritable || !item.IsWritable)))
        {
            var engine = ResourceName(module, resource);
            if (!resource.IsWritable || usage.ReadWritable.Contains(resource.Name))
                output.Append($"{resource.Type} LiberaLoad_{engine}(uint index) {{ uint layoutWord = {LayoutWord(module, resource)}; {resource.Type}_LOAD({engine}, index, layoutWord); }}\n");
            if (resource.IsWritable)
                output.Append($"void LiberaStore_{engine}(uint index, {resource.Type} value) {{ uint layoutWord = {LayoutWord(module, resource)}; {resource.Type}_STORE({engine}, index, value, layoutWord); }}\n");
            var at = $"{engine}[index * {resource.Type}_ROWS({LayoutWord(module, resource)}) + row]";
            var row = MapLanguage(resource.ElementType!);
            if (usage.RowsRead.Contains(resource.Name))
                output.Append($"{row} LiberaLoadRow_{engine}(uint index, uint row) {{ return {at}; }}\n");
            if (usage.RowsWritten.Contains(resource.Name))
                output.Append($"void LiberaStoreRow_{engine}(uint index, uint row, {row} value) {{ {at} = value; }}\n");
        }
    }
    public string LayoutWord(ShaderModule module, ShaderResource resource)
    {
        if (resource.LayoutParts is not { } at) return $"{resource.Type}_FULL_LAYOUT";
        if (module.Constants.SingleOrDefault(item => item.Name == at.Name) is { } constant)
        {
            var value = ConstantName(module, constant) + (at.Index is null ? "" : $"[{at.Index}]") + at.Lane;
            return constant.Type.StartsWith("float", StringComparison.Ordinal) ? $"uint({value})" : value;
        }
        var buffer = module.Resource(at.Name);
        var element = Load(module, buffer, at.Index + "u") + at.Lane;
        return buffer.Type!.StartsWith("float", StringComparison.Ordinal) ? $"uint({element})" : element;
    }
    /// <summary>What the engine's number of elements is divided by, for LIBERA_COUNT.</summary>
    protected string RowsDivisor(ShaderModule module, ShaderResource resource) => resource.Rows ? $" / {resource.Type}_ROWS({LayoutWord(module, resource)})" : "";
    public abstract string Entry(ShaderKernel kernel);
    public abstract string Varyings(ShaderPass pass);
    public abstract string RasterEntry(ShaderPass pass, ShaderStage stage);
}

/// <summary>Which stage a raster body is for. All emits both entry points into one file (HLSL).</summary>
internal enum ShaderStage { All, Vertex, Pixel }

/// <summary>What the expanded source used, so declarations can follow it.</summary>
internal sealed class ShaderUsage
{
    public HashSet<string> ReadWritable { get; } = new(StringComparer.Ordinal);
    // Buffers of rows with an access to one row of an element; only these get the function for it.
    public HashSet<string> RowsRead { get; } = new(StringComparer.Ordinal);
    public HashSet<string> RowsWritten { get; } = new(StringComparer.Ordinal);
    public HashSet<string> Counted { get; } = new(StringComparer.Ordinal);
    // Textures with LIBERA_TEXTURE_SIZE, for the HLSL helper.
    public HashSet<string> Measured { get; } = new(StringComparer.Ordinal);
    public HashSet<string> Atomic { get; } = new(StringComparer.Ordinal);
    // Resources that use LIBERA_ATOMIC_MIN/MAX; only these get the HLSL min/max helpers, so other outputs stay unchanged.
    public HashSet<string> AtomicMinMax { get; } = new(StringComparer.Ordinal);
}

internal static class ModuleAssembler
{
    public sealed record Assembled(string Body, IReadOnlyList<ShaderBinding> Bindings);

    /// <summary>
    /// The module source for one backend and profile, intrinsics expanded,
    /// without the backend's file header. Kernel entries are added for compute.
    /// </summary>
    public static Assembled Assemble(ShaderModule module, string profileName, string backendId, ShaderDialect dialect,
        string? onlyKernel = null, ShaderPass? onlyPass = null, ShaderStage stage = ShaderStage.All)
    {
        var raster = profileName == ShaderProfiles.Raster;
        var profile = module.Profiles[profileName];
        var options = profile.Backends.GetValueOrDefault(backendId) ?? new ShaderProfileBackend();
        var compute = profileName == ShaderProfiles.Compute;

        // Code after a LIBERA_KERNELS line (the kernels' *Main functions) exists only in compute output.
        var sourceText = options.Imports.Count == 0 ? module.SourceText
            : ShaderModule.Compose(module.SourceText, options.Imports.Select(item => (item, module.ImportTexts[item])), module.Id);
        var kernels = PortableSource.MatchCode(sourceText, new(@"^[ \t]*" + PortableSource.Kernels + @"[ \t]*\n", RegexOptions.Multiline));
        if (kernels.Success)
            sourceText = compute ? sourceText.Remove(kernels.Index, kernels.Length) : sourceText[..kernels.Index];
        var source = PortableSource.ReplaceCode(sourceText, new(@"^[ \t]*" + PortableSource.Insert + @"\((\w+)\)[ \t]*$", RegexOptions.Multiline), match =>
        {
            var name = match.Groups[1].Value;
            var file = options.Inserts.GetValueOrDefault(name) ?? profile.Inserts.GetValueOrDefault(name)
                ?? throw new InvalidDataException($"Shader module '{module.Id}' ({profileName}, {backendId}) has no insert '{name}'.");
            return module.Snippets[file].TrimEnd('\n');
        });

        var context = new Dictionary<string, string>
        {
            [PortableSource.ContextParams] = options.ContextParams ?? "",
            [PortableSource.ContextArgs] = options.ContextArgs ?? "",
            [PortableSource.Unroll] = dialect.Unroll,
            [PortableSource.Loop] = dialect.Loop,
            [PortableSource.Discard] = dialect.Discard(stage)
        };
        // "uint kind LIBERA_CONTEXT_PARAMS" becomes "uint kind, Context context" (or "uint kind").
        source = PortableSource.MapCode(source, code => Regex.Replace(code,
            @"[ \t]*\b(" + PortableSource.ContextParams + "|" + PortableSource.ContextArgs + @")\b", match => context[match.Groups[1].Value]));
        source = PortableSource.ReplaceIdentifiers(source, context);
        // Unroll/loop hints that became empty leave a leading space; keep lines tidy.
        source = Regex.Replace(source, @"(?m)^([ \t]*) (?=for\b)", "$1");

        var usage = new ShaderUsage();
        source = PortableSource.ExpandCalls(source, PortableSource.Load, arguments =>
        {
            Require(arguments.Count == 2, PortableSource.Load, module);
            // A backend template may stand for a resource the module does not declare (code imported for one backend).
            if (!compute && !module.Resources.Any(item => item.Name == arguments[0]) && options.Loads.TryGetValue(arguments[0], out var own))
                return PortableSource.Format(own, [arguments[1]]);
            var resource = module.Resource(arguments[0]);
            if (resource.IsWritable) usage.ReadWritable.Add(resource.Name);
            return !compute && options.Loads.TryGetValue(resource.Name, out var template)
                ? PortableSource.Format(template, [arguments[1]])
                : dialect.Load(module, resource, arguments[1]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.Store, arguments =>
        {
            Require(arguments.Count == 3, PortableSource.Store, module);
            return dialect.Store(module, module.Resource(arguments[0]), arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.LoadRow, arguments =>
        {
            var resource = Rows(PortableSource.LoadRow, arguments, 3, module);
            usage.RowsRead.Add(resource.Name);
            if (resource.IsWritable) usage.ReadWritable.Add(resource.Name);
            return dialect.RowLoad(module, resource, arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.StoreRow, arguments =>
        {
            var resource = Rows(PortableSource.StoreRow, arguments, 4, module);
            if (!resource.IsWritable) throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.StoreRow} needs an rwBuffer, not '{resource.Name}'.");
            usage.RowsWritten.Add(resource.Name);
            return dialect.RowStore(module, resource, arguments[1], arguments[2], arguments[3]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.Layout, arguments =>
            dialect.LayoutWord(module, Rows(PortableSource.Layout, arguments, 1, module)));
        source = PortableSource.ExpandCalls(source, PortableSource.SampleLevel, arguments =>
        {
            Require(arguments.Count == 3, PortableSource.SampleLevel, module);
            var resource = module.Resource(arguments[0]);
            return !compute && options.Samples.TryGetValue(resource.Name, out var template)
                ? PortableSource.Format(template, [arguments[1], arguments[2]])
                : dialect.SampleLevel(module, resource, arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.SampleGrad, arguments =>
        {
            Require(arguments.Count == 4, PortableSource.SampleGrad, module);
            var resource = module.Resource(arguments[0]);
            return !compute && options.Gradients.TryGetValue(resource.Name, out var template)
                ? PortableSource.Format(template, [arguments[1], arguments[2], arguments[3]])
                : dialect.SampleGrad(module, resource, arguments[1], arguments[2], arguments[3]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.TextureSize, arguments =>
        {
            Require(arguments.Count == 1, PortableSource.TextureSize, module);
            var resource = module.Resource(arguments[0]);
            if (resource.Kind is not ShaderResourceKind.Texture2D)
                throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.TextureSize} needs a texture2D, not '{resource.Name}'.");
            if (!compute && options.Sizes.TryGetValue(resource.Name, out var template)) return template;
            usage.Measured.Add(resource.Name);
            return dialect.TextureSize(module, resource);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.Count, arguments =>
        {
            Require(arguments.Count == 1, PortableSource.Count, module);
            var resource = module.Resource(arguments[0]);
            if (resource.Kind is not (ShaderResourceKind.Buffer or ShaderResourceKind.RwBuffer))
                throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.Count} needs a buffer, not '{resource.Name}'.");
            usage.Counted.Add(resource.Name);
            return dialect.Count(module, resource);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.AtomicAdd, arguments =>
        {
            Require(arguments.Count == 3, PortableSource.AtomicAdd, module);
            var resource = module.Resource(arguments[0]);
            if (!compute || resource.Kind != ShaderResourceKind.RwBuffer || resource.Type != "uint")
                throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.AtomicAdd} needs a uint rwBuffer in compute code, not '{resource.Name}'.");
            usage.ReadWritable.Add(resource.Name);
            usage.Atomic.Add(resource.Name);
            return dialect.AtomicAdd(module, resource, arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.AtomicCompareExchange, arguments =>
        {
            Require(arguments.Count == 4, PortableSource.AtomicCompareExchange, module);
            var resource = module.Resource(arguments[0]);
            if (!compute || resource.Kind != ShaderResourceKind.RwBuffer || resource.Type != "uint")
                throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.AtomicCompareExchange} needs a uint rwBuffer in compute code, not '{resource.Name}'.");
            usage.ReadWritable.Add(resource.Name);
            usage.Atomic.Add(resource.Name);
            return dialect.AtomicCompareExchange(module, resource, arguments[1], arguments[2], arguments[3]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.AtomicOr, arguments =>
        {
            Require(arguments.Count == 3, PortableSource.AtomicOr, module);
            var resource = module.Resource(arguments[0]);
            if (!compute || resource.Kind != ShaderResourceKind.RwBuffer || resource.Type != "uint")
                throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.AtomicOr} needs a uint rwBuffer in compute code, not '{resource.Name}'.");
            usage.ReadWritable.Add(resource.Name);
            usage.Atomic.Add(resource.Name);
            return dialect.AtomicOr(module, resource, arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.AtomicMin, arguments =>
        {
            Require(arguments.Count == 3, PortableSource.AtomicMin, module);
            var resource = module.Resource(arguments[0]);
            if (!compute || resource.Kind != ShaderResourceKind.RwBuffer || resource.Type != "uint")
                throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.AtomicMin} needs a uint rwBuffer in compute code, not '{resource.Name}'.");
            usage.ReadWritable.Add(resource.Name);
            usage.Atomic.Add(resource.Name);
            usage.AtomicMinMax.Add(resource.Name);
            return dialect.AtomicMin(module, resource, arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.AtomicMax, arguments =>
        {
            Require(arguments.Count == 3, PortableSource.AtomicMax, module);
            var resource = module.Resource(arguments[0]);
            if (!compute || resource.Kind != ShaderResourceKind.RwBuffer || resource.Type != "uint")
                throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.AtomicMax} needs a uint rwBuffer in compute code, not '{resource.Name}'.");
            usage.ReadWritable.Add(resource.Name);
            usage.Atomic.Add(resource.Name);
            usage.AtomicMinMax.Add(resource.Name);
            return dialect.AtomicMax(module, resource, arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.Transform, arguments =>
        {
            Require(arguments.Count == 2, PortableSource.Transform, module);
            var constant = module.Constants.SingleOrDefault(item => item.Name == arguments[0] && item.Type is "float4x4")
                ?? throw new InvalidDataException($"Shader module '{module.Id}': {PortableSource.Transform} needs a float4x4 constant, not '{arguments[0]}'.");
            var matrix = !compute && options.Constants.TryGetValue(constant.Name, out var template) ? template : dialect.ConstantName(module, constant);
            return dialect.Transform(matrix, arguments[1]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.Const, arguments =>
        {
            Require(arguments.Count == 1, PortableSource.Const, module);
            if (!compute && !module.Constants.Any(item => item.Name == arguments[0]) && options.Constants.TryGetValue(arguments[0], out var own))
                return own;
            var constant = module.Constants.SingleOrDefault(item => item.Name == arguments[0])
                ?? throw new InvalidDataException($"Shader module '{module.Id}' has no constant '{arguments[0]}'.");
            return !compute && options.Constants.TryGetValue(constant.Name, out var template)
                ? template : dialect.ConstantName(module, constant);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.Splat4, arguments =>
        {
            Require(arguments.Count == 1, PortableSource.Splat4, module);
            return dialect.Splat4(arguments[0]);
        });
        source = dialect.MapLanguage(source);

        var marker = PortableSource.MatchCode(source, new(@"^[ \t]*" + PortableSource.Declarations + @"[ \t]*\n", RegexOptions.Multiline));
        var head = marker.Success ? source[..marker.Index] : "";
        var tail = marker.Success ? source[(marker.Index + marker.Length)..] : source;

        // Order: helper prelude (the functions of a type use it, as those of a buffer of rows), types (head), declarations, the
        // backend's own declarations (Before), code.
        var body = new StringBuilder();
        var prelude = dialect.Prelude;
        if (prelude.Length != 0) body.Append(prelude.TrimEnd('\n')).Append('\n');
        body.Append(head);
        var bindings = options.DeclareResources
            ? dialect.Declare(module, body, includeWritable: compute, usage, module.Kernels.FirstOrDefault(item => item.Name == onlyKernel))
            : [];
        if (raster)
            // The source holds the functions of every pass, also when only one is written.
            foreach (var pass in module.Passes)
                body.Append(dialect.Varyings(pass));
        if (options.Before is { } before) body.Append(dialect.MapLanguage(module.Snippets[before]).TrimEnd('\n')).Append('\n');
        body.Append(tail.TrimEnd('\n')).Append('\n');
        if (compute)
            foreach (var kernel in module.Kernels.Where(item => onlyKernel is null || item.Name == onlyKernel))
                body.Append(dialect.Entry(kernel));
        if (raster)
            foreach (var pass in module.Passes.Where(item => onlyPass is null ? item.IsFor(backendId) : item == onlyPass))
                body.Append(dialect.RasterEntry(pass, stage));
        if (options.After is { } after) body.Append(dialect.MapLanguage(module.Snippets[after]).TrimEnd('\n')).Append('\n');
        return new(dialect.ForStage(body.ToString(), stage), bindings);
    }

    /// <summary>
    /// Adds the bindings of one more pass, stage or kernel of the same output. A name keeps the binding it
    /// first had; the same name bound differently by another part of the output is an error, because the
    /// engine binds each name once per file.
    /// </summary>
    public static void MergeBindings(ShaderModule module, List<ShaderBinding> merged, IReadOnlyList<ShaderBinding> part, string partName)
    {
        foreach (var binding in part)
        {
            var existing = merged.FirstOrDefault(item => item.Name == binding.Name);
            if (existing is null) merged.Add(binding);
            else if (existing != binding)
                throw new InvalidDataException($"Shader module '{module.Id}': '{binding.Name}' binds as {existing.EngineName} (slot {existing.Slot}) " +
                    $"elsewhere but as {binding.EngineName} (slot {binding.Slot}) in {partName}.");
        }
    }

    private static ShaderResource Rows(string intrinsic, IReadOnlyList<string> arguments, int count, ShaderModule module)
    {
        Require(arguments.Count == count, intrinsic, module);
        return module.Resource(arguments[0]) is { Rows: true } resource ? resource
            : throw new InvalidDataException($"Shader module '{module.Id}': {intrinsic} needs a buffer of rows, not '{arguments[0]}'.");
    }

    private static void Require(bool valid, string intrinsic, ShaderModule module)
    {
        if (!valid) throw new InvalidDataException($"Shader module '{module.Id}': wrong number of arguments to {intrinsic}.");
    }

    public static string GuardStart(string? guard) => guard is null ? "" : $"#ifndef {guard}\n#define {guard}\n";
    public static string GuardEnd(string? guard) => guard is null ? "" : "#endif\n";
}
