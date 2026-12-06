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
    public abstract string Splat4(string value);
    public abstract string Unroll { get; }
    public abstract string Loop { get; }
    public virtual string Prelude => "";
    public virtual string MapLanguage(string code) => code;
    public abstract IReadOnlyList<ShaderBinding> Declare(ShaderModule module, StringBuilder output, bool includeWritable, ISet<string> readWritable);
    public abstract string Entry(ShaderKernel kernel);
}

internal static class ModuleAssembler
{
    public sealed record Assembled(string Body, IReadOnlyList<ShaderBinding> Bindings);

    /// <summary>
    /// The module source for one backend and profile, intrinsics expanded,
    /// without the backend's file header. Kernel entries are added for compute.
    /// </summary>
    public static Assembled Assemble(ShaderModule module, string profileName, string backendId, ShaderDialect dialect,
        string? onlyKernel = null)
    {
        var profile = module.Profiles[profileName];
        var options = profile.Backends.GetValueOrDefault(backendId) ?? new ShaderProfileBackend();
        var compute = profileName == ShaderProfiles.Compute;

        // Code after a LIBRA_KERNELS line (the kernels' *Main functions) exists only in compute output.
        var sourceText = module.SourceText;
        var kernels = Regex.Match(sourceText, @"^[ \t]*" + PortableSource.Kernels + @"[ \t]*\n", RegexOptions.Multiline);
        if (kernels.Success)
            sourceText = compute ? sourceText.Remove(kernels.Index, kernels.Length) : sourceText[..kernels.Index];
        var source = Regex.Replace(sourceText, @"^[ \t]*" + PortableSource.Insert + @"\((\w+)\)[ \t]*$", match =>
        {
            var name = match.Groups[1].Value;
            var file = options.Inserts.GetValueOrDefault(name) ?? profile.Inserts.GetValueOrDefault(name)
                ?? throw new InvalidDataException($"Shader module '{module.Id}' ({profileName}, {backendId}) has no insert '{name}'.");
            return module.Snippets[file].TrimEnd('\n');
        }, RegexOptions.Multiline);

        var context = new Dictionary<string, string>
        {
            [PortableSource.ContextParams] = options.ContextParams ?? "",
            [PortableSource.ContextArgs] = options.ContextArgs ?? "",
            [PortableSource.Unroll] = dialect.Unroll,
            [PortableSource.Loop] = dialect.Loop
        };
        // "uint kind LIBRA_CONTEXT_PARAMS" becomes "uint kind, Context context" (or "uint kind").
        source = PortableSource.MapCode(source, code => Regex.Replace(code,
            @"[ \t]*\b(" + PortableSource.ContextParams + "|" + PortableSource.ContextArgs + @")\b", match => context[match.Groups[1].Value]));
        source = PortableSource.ReplaceIdentifiers(source, context);
        // Unroll/loop hints that became empty leave a leading space; keep lines tidy.
        source = Regex.Replace(source, @"(?m)^([ \t]*) (?=for\b)", "$1");

        var readWritable = new HashSet<string>(StringComparer.Ordinal);
        source = PortableSource.ExpandCalls(source, PortableSource.Load, arguments =>
        {
            Require(arguments.Count == 2, PortableSource.Load, module);
            var resource = module.Resource(arguments[0]);
            if (resource.IsWritable) readWritable.Add(resource.Name);
            return !compute && options.Loads.TryGetValue(resource.Name, out var template)
                ? PortableSource.Format(template, [arguments[1]])
                : dialect.Load(module, resource, arguments[1]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.Store, arguments =>
        {
            Require(arguments.Count == 3, PortableSource.Store, module);
            return dialect.Store(module, module.Resource(arguments[0]), arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.SampleLevel, arguments =>
        {
            Require(arguments.Count == 3, PortableSource.SampleLevel, module);
            var resource = module.Resource(arguments[0]);
            return !compute && options.Samples.TryGetValue(resource.Name, out var template)
                ? PortableSource.Format(template, [arguments[1], arguments[2]])
                : dialect.SampleLevel(module, resource, arguments[1], arguments[2]);
        });
        source = PortableSource.ExpandCalls(source, PortableSource.Const, arguments =>
        {
            Require(arguments.Count == 1, PortableSource.Const, module);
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

        var marker = Regex.Match(source, @"^[ \t]*" + PortableSource.Declarations + @"[ \t]*\n", RegexOptions.Multiline);
        var head = marker.Success ? source[..marker.Index] : "";
        var tail = marker.Success ? source[(marker.Index + marker.Length)..] : source;

        // Order: types (head), declarations, the backend's own declarations (Before), helper prelude, code.
        var body = new StringBuilder();
        body.Append(head);
        var bindings = options.DeclareResources
            ? dialect.Declare(module, body, includeWritable: compute, readWritable)
            : [];
        if (options.Before is { } before) body.Append(dialect.MapLanguage(module.Snippets[before]).TrimEnd('\n')).Append('\n');
        var prelude = dialect.Prelude;
        if (prelude.Length != 0) body.Append(prelude.TrimEnd('\n')).Append('\n');
        body.Append(tail.TrimEnd('\n')).Append('\n');
        if (compute)
            foreach (var kernel in module.Kernels.Where(item => onlyKernel is null || item.Name == onlyKernel))
                body.Append(dialect.Entry(kernel));
        if (options.After is { } after) body.Append(dialect.MapLanguage(module.Snippets[after]).TrimEnd('\n')).Append('\n');
        return new(body.ToString(), bindings);
    }

    private static void Require(bool valid, string intrinsic, ShaderModule module)
    {
        if (!valid) throw new InvalidDataException($"Shader module '{module.Id}': wrong number of arguments to {intrinsic}.");
    }

    public static string GuardStart(string? guard) => guard is null ? "" : $"#ifndef {guard}\n#define {guard}\n";
    public static string GuardEnd(string? guard) => guard is null ? "" : "#endif\n";
}
