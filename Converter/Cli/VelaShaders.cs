using LiberaFx.Converter;
using LiberaFx.Converter.Gpu;
using LiberaFx.Shaders;
using LiberaFx.Shaders.Backends;

/// <summary>
/// <c>inspect --vela --shaders</c> (docs/design/foundation-2.md, P7): the simulation of a GPU Particle as a shader of its own, for each engine. For tests and for measuring;
/// no engine loads one.
/// </summary>
internal static class VelaShaders
{
    /// <summary>The module of the interpreter, with only the kernel that runs a program.</summary>
    public static ShaderModule Interpreter(string modules)
    {
        var shipped = ShaderModule.Load(Path.Combine(modules, "GpuParticle", "GpuParticle.shader.json"));
        return shipped with { Kernels = [shipped.Kernels.Single(kernel => kernel.Name == "Simulate")] };
    }

    public static string Emit(ShaderModule interpreter, string engine, GpuVela? program, Func<LiberaFx.Converter.Ir.IrNode, string>? node = null)
    {
        var module = program is null ? interpreter : interpreter with { SourceText = program.Compose(interpreter.SourceText, node) };
        return (engine == "godot" ? new GodotShaderBackend().Kernel(module, module.Kernels[0]).Text
            : BuiltInShaderBackends.CreateRegistry().Get(engine).Emit(module, ShaderProfiles.Compute, ShaderEmitContext.Current).Content).Replace("\r\n", "\n");
    }

    public static string Extension(string engine) => engine switch { "godot" => ".glsl", "unity" => ".compute", _ => ".usf" };

    public static void Write(string folder, string engine, IReadOnlyList<VelaProgram> programs)
    {
        Directory.CreateDirectory(folder);
        var interpreter = Interpreter(Path.Combine(AppContext.BaseDirectory, "Shaders"));
        File.WriteAllText(Path.Combine(folder, "interpreter" + Extension(engine)), Emit(interpreter, engine, null));
        foreach (var (program, index) in programs.Select((program, index) => (program, index)))
        {
            File.WriteAllBytes(Path.Combine(folder, $"{index}-{program.Kernel.Stage}.lgpk"), program.Kernel.SerializeLittleEndian());
            if (program.Vela.Missing.Count == 0) File.WriteAllText(Path.Combine(folder, $"{index}-{program.Kernel.Stage}{Extension(engine)}"), Emit(interpreter, engine, program.Vela, program.Node));
        }
    }
}
