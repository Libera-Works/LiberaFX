using System.Collections.Concurrent;
using System.Diagnostics;
using System.Text.RegularExpressions;
using LiberaFx.Converter;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Shaders;

namespace LiberaFx.Tests;

/// <summary>
/// The Spawn and the Update of a GPU Particle as Vela (docs/design/foundation-2.md, P7): one statement for each instruction, in its order, with its one node, for the programs of
/// every sample and for every operation with all its types; every shader compiles for the two engines that take HLSL. Godot's compiler and the values are in <see cref="VelaValueTests"/>.
/// </summary>
internal static partial class VelaTests
{
    private static readonly string[] Golden = ["GpuCurlTurbulence", "GpuFireworks"];

    public static void Run(bool write)
    {
        var samples = VelaPrograms.Samples();
        var readers = VelaPrograms.Readers();
        VelaParticle[] operations = [.. VelaPrograms.Operations(), .. readers.Fields, .. readers.PointSets, .. readers.Others];
        var particles = samples.SelectMany(sample => sample.Particles).ToArray();
        foreach (var particle in particles.Concat(operations))
            foreach (var (kernel, vela) in particle.Kernels) OneStatementForEachInstruction(particle, kernel, vela);
        AJoinedStatementIsFound(particles.First(item => item.UpdateVela?.Missing.Count == 0));

        // Every operation with a function in the catalogue is written, whatever its types are.
        var written = operations.SelectMany(item => item.Kernels).SelectMany(item => item.Kernel.Encoded.Program.Instructions).Concat(
            particles.SelectMany(item => item.Kernels).Where(item => item.Vela.Missing.Count == 0).SelectMany(item => item.Kernel.Encoded.Program.Instructions)).Select(item => item.Operation.Op).ToHashSet();
        foreach (var particle in operations)
            foreach (var (_, vela) in particle.Kernels) Require(vela.Missing.Count == 0, $"{particle.Name} is written: {string.Join(", ", vela.Missing)}");
        var catalogue = GpuBuiltInPack.Instructions.Where(item => item.Op != IrOp.None && !item.Is(IrFlags.Constant | IrFlags.Lane)).Select(item => item.Op).Distinct().ToArray();
        IrOp[] able = [.. catalogue.Where(op => GpuVelaCalls.Of(op).Length > 0)], unseen = [.. able.Where(op => !written.Contains(op))];
        Require(unseen.Length == 0, "A program with each operation is written; none has " + string.Join(", ", unseen));

        // What it cannot write is named, and gives no text: Render Graphs, and the operators of a project's pack, which are no operations of the catalogue.
        var not = catalogue.Except(able).Select(op => op.ToString()).ToHashSet();
        var names = particles.SelectMany(item => item.Kernels).SelectMany(item => item.Vela.Missing).Where(name => !not.Contains(name) && !name.Contains('/')).ToArray();
        Require(names.Length == 0, "Only an operation without a function is refused: " + string.Join(", ", names.Distinct()));
        var refused = new GpuVela(GpuRenderKernel.Compile(new KernelGraph { Id = "render", Stage = KernelStage.Render, Nodes = [new() { Id = "one", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] }], Writes = [new("w", "output:0", "one")] }, GpuParticleRecord.Fixed));
        try { refused.Text(); Require(false, "A program that cannot be written gives no text."); }
        catch (NotSupportedException error) { Require(refused.Missing.Contains("Render Graph") && error.Message.Contains("Render Graph", StringComparison.Ordinal), error.Message); }

        KindsOfFields();
        Texts(write);
        Coverage(samples, able.Length, catalogue.Length, not);
        Compile([.. operations.Concat(particles)]);
    }

    /// <summary>The account from a node to its instructions is in <see cref="IrOwnerTests"/>; this is the rest of the way, from an instruction to the text.</summary>
    private static void OneStatementForEachInstruction(VelaParticle particle, CompiledRegisterKernel kernel, GpuVela vela)
    {
        var instructions = kernel.Encoded.Program.Instructions;
        if (vela.Missing.Count > 0) return;
        Require(vela.Statements.Select(item => item.Instruction).SequenceEqual(instructions), $"{particle.Name}, {kernel.Stage}: the statements are the instructions, in their order.");
        var lines = vela.Text(node => "node " + node).Split('\n', StringSplitOptions.RemoveEmptyEntries);
        if (Fault(instructions, lines) is { } fault) Require(false, $"{particle.Name}, {kernel.Stage}: {fault}");
    }

    /// <summary>Reads the text as it stands: a line gives the value of its own instruction, reads the values that the instruction reads and no others, and has its node.</summary>
    private static string? Fault(IReadOnlyList<IrInstruction> instructions, IReadOnlyList<string> lines)
    {
        if (lines.Count != instructions.Count) return $"{lines.Count} lines for {instructions.Count} instructions";
        var names = new Dictionary<IrInstruction, string>();
        IrInstruction? search = null;
        for (var index = 0; index < lines.Count; ++index)
        {
            var (item, at) = (instructions[index], lines[index].IndexOf(" // ", StringComparison.Ordinal));
            var (code, node) = (lines[index][..at], lines[index][(at + 4)..]);
            if (code.Count(letter => letter == ';') != 1) return $"no single statement: {code}";
            if (node != string.Join(", also ", item.SharedBy.Prepend(item.Node).Select(owner => "node " + owner))) return $"'{node}' stands beside the instruction of {item.Node}";
            var gives = Declared().Match(code);
            if (gives.Success == item.Is(IrFlags.NoValue)) return $"a value too many or too few: {code}";
            if (gives.Success) names.Add(item, gives.Groups[1].Value);
            var reads = Value().Matches(gives.Success ? code[gives.Length..] : code).Select(match => match.Value).ToHashSet();
            if (item.Operation.Op == IrOp.WorldField) search = item;
            // #523: another output of a search takes what the last search found, and no value has a name for that.
            var follows = item.Is(IrFlags.Follows);
            if (follows && (search is null || item.Inputs.All(input => input.Value != search) || !code.Contains("found", StringComparison.Ordinal))) return $"it follows another search: {code}";
            if (!reads.SetEquals(item.Inputs.Where(input => !follows || input.Value != search).Select(input => names[input.Value]))) return $"it reads other values than its instruction: {code}";
        }
        return null;
    }

    // x * y + z in one statement, with the comment of the Add: what no writer may do.
    private static void AJoinedStatementIsFound(VelaParticle particle)
    {
        var instructions = particle.Update!.Encoded.Program.Instructions;
        var lines = particle.UpdateVela!.Text(node => "node " + node).Split('\n', StringSplitOptions.RemoveEmptyEntries).ToList();
        var reader = Enumerable.Range(0, lines.Count).First(index => instructions[index].Inputs.Any(input => !input.Value.Is(IrFlags.Constant)));
        var read = instructions[reader].Inputs.First(input => !input.Value.Is(IrFlags.Constant)).Value;
        var from = instructions.ToList().IndexOf(read);
        var (name, value) = (Declared().Match(lines[from]).Groups[1].Value, lines[from][Declared().Match(lines[from]).Length..lines[from].IndexOf(';')]);
        var joined = lines.ToList();
        joined[reader] = Regex.Replace(joined[reader], $@"\b{name}\b", $"({value})");
        Require(Fault(instructions, joined)?.Contains("reads other values", StringComparison.Ordinal) == true, "Two instructions in one statement are found.");
        joined.RemoveAt(from);
        Require(Fault(instructions, joined) is not null, "A statement that is gone is found.");
    }

    /// <summary>The converter names the kinds of field that a program meets; Core's data of the same effect must have exactly those. One too few would read as nothing.</summary>
    private static void KindsOfFields()
    {
        var (programs, seen) = (0, GpuFieldKinds.None);
        foreach (var particle in VelaPrograms.Samples(true, out _).SelectMany(sample => sample.Particles).Concat(VelaPrograms.MadeEffects().SelectMany(effect => effect.Particles)))
            foreach (var (kernel, vela) in particle.Kernels)
            {
                var rows = kernel.Encoded.Program.Instructions.Where(item => item.Operation.Op == IrOp.WorldField).Select(item => item.Aux).Distinct().ToArray();
                if (rows.Length == 0) { Require(vela.FieldKinds == GpuFieldKinds.None, $"{particle.Name} reads no field."); continue; }
                Require(particle.Fields is not null, $"{particle.Name} reads fields, and Core has none for it.");
                var real = rows.Aggregate(GpuFieldKinds.None, (kinds, row) => kinds | VelaFields.Kinds(particle.Fields!, row));
                Require(vela.FieldKinds == real, $"{particle.Name}, {kernel.Stage}: the converter says {vela.FieldKinds}, Core's data {real}.");
                (programs, seen) = (programs + 1, seen | real);
            }
        // Not known: the whole function. A shader that has another text for a kind is refused.
        var unknown = VelaPrograms.Readers().Fields[0].UpdateVela!;
        var source = Interpreter().SourceText;
        Require(unknown.FieldKinds == GpuFieldKinds.All && GpuFieldShader.With(source, GpuFieldKinds.All) == source, "Without a table every kind stays.");
        try { GpuFieldShader.With(source.Replace("else if (kind == 9u)", "else if (9u == kind)", StringComparison.Ordinal), GpuFieldKinds.All); Require(false, "Another text for a kind is found."); }
        catch (InvalidDataException) { }
        Console.WriteLine($"Vela: the kinds of field of {programs} programs are those of Core's data; together {seen}");
    }

    private static void Texts(bool write)
    {
        var folder = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "Vela");
        foreach (var sample in Golden)
        {
            var text = PyxisText.Vela(Task.Run(() => PyxisText.VelaOfFileAsync(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", sample + ".lfxproj"), "godot")).GetAwaiter().GetResult());
            var golden = Path.Combine(folder, sample + ".txt");
            if (write) { Directory.CreateDirectory(folder); File.WriteAllText(golden, text); continue; }
            Require(File.Exists(golden), $"{golden} is missing. Write it with --vela write.");
            var (now, was) = (text.Split('\n'), File.ReadAllText(golden).ReplaceLineEndings("\n").Split('\n'));
            var line = Enumerable.Range(0, Math.Max(now.Length, was.Length)).FirstOrDefault(index => now.ElementAtOrDefault(index) != was.ElementAtOrDefault(index), -1);
            Require(line < 0, $"{sample}, line {line + 1}: another text. When that is meant: --vela write.\n    was {was.ElementAtOrDefault(line)}\n    now {now.ElementAtOrDefault(line)}");
        }
    }

    private static void Coverage(IReadOnlyList<(string Sample, IReadOnlyList<VelaParticle> Particles)> samples, int able, int all, HashSet<string> not)
    {
        var with = samples.Where(item => item.Particles.Count > 0).ToArray();
        var particles = with.SelectMany(item => item.Particles).ToArray();
        var kernels = particles.SelectMany(item => item.Kernels).ToArray();
        var texts = kernels.Where(item => item.Vela.Missing.Count == 0).Select(item => item.Vela.Text()).ToArray();
        static bool Whole(VelaParticle particle) => particle.Kernels.All(item => item.Vela.Missing.Count == 0);
        Console.WriteLine($"Vela: {able} of {all} operations of the GPU; not yet {string.Join(", ", not.Order(StringComparer.Ordinal))}");
        Console.WriteLine($"Vela: {with.Length} of {samples.Count} samples have GPU Particles; {with.Count(item => item.Particles.All(Whole))} of them are written whole, {particles.Count(Whole)} of {particles.Length} particles, " +
            $"{texts.Length} of {kernels.Length} programs, {texts.Distinct().Count()} different ones");
        Console.WriteLine($"Vela: shaders for each sample with GPU Particles: {with.Average(item => item.Particles.Sum(particle => particle.Kernels.Count())):F1} on average, at most {with.Max(item => item.Particles.Sum(particle => particle.Kernels.Count()))}");
        foreach (var reason in kernels.SelectMany(item => item.Vela.Missing).GroupBy(name => name).OrderByDescending(group => group.Count())) Console.WriteLine($"Vela:   {reason.Count()} programs wait for {reason.Key}");
    }

    private static void Compile(VelaParticle[] particles)
    {
        var dxc = Compiler("dxc.exe");
        if (dxc is null) { TestEnvironment.Skip("tool:dxc", "DXC not found: the shaders of the programs are not compiled for HLSL."); return; }
        var interpreter = Interpreter();
        var folder = Directory.CreateTempSubdirectory("libera-vela-").FullName;
        try
        {
            var texts = particles.SelectMany(particle => particle.Kernels.Where(item => item.Vela.Missing.Count == 0).Select(item => (particle.Name, item.Vela))).DistinctBy(item => item.Vela.FieldKinds + item.Vela.Text()).ToArray();
            var (failures, watch) = (new ConcurrentBag<string>(), Stopwatch.StartNew());
            Parallel.ForEach(texts.SelectMany(item => new[] { "unity", "unreal" }.Select(engine => (item.Name, item.Vela, engine))).Select((item, index) => (item, index)),
                new ParallelOptions { MaxDegreeOfParallelism = Math.Max(1, Environment.ProcessorCount / 2) }, work =>
            {
                var path = Path.Combine(folder, $"{work.index}.hlsl");
                File.WriteAllText(path, Hlsl(VelaShaders.Emit(interpreter, work.item.engine, work.item.Vela)));
                var start = new ProcessStartInfo(dxc) { RedirectStandardError = true, RedirectStandardOutput = true };
                foreach (var argument in new[] { "-nologo", "-HV", "2021", "-T", "cs_6_0", "-E", "Simulate", "-Fo", path + ".cso", path }) start.ArgumentList.Add(argument);
                using var process = Process.Start(start)!;
                var output = process.StandardOutput.ReadToEndAsync();
                var error = process.StandardError.ReadToEnd() + output.Result;
                process.WaitForExit();
                if (process.ExitCode != 0) failures.Add($"{work.item.Name}, {work.item.engine}, {work.item.Vela.Stage}:\n{error}");
            });
            Require(failures.IsEmpty, $"{failures.Count} shaders do not compile:\n" + string.Join('\n', failures.Order(StringComparer.Ordinal).Take(3)));
            Console.WriteLine($"PASS Vela of the GPU's programs: DXC compiled {texts.Length * 2} shaders in {watch.Elapsed.TotalSeconds:F0} s");
        }
        finally { Directory.Delete(folder, recursive: true); }
    }

    public static ShaderModule Interpreter() => VelaShaders.Interpreter(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Core", "Shared", "Shaders"));

    /// <summary>What the engine's own compiler step adds or reads is not HLSL.</summary>
    private static string Hlsl(string text) => Regex.Replace(text, "(?m)^#pragma .*\n|^#include \"/Engine/Public/Platform.ush\"\n", "");

    private static string? Compiler(string name)
    {
        var kits = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Windows Kits", "10", "bin");
        return !Directory.Exists(kits) ? null : Directory.GetDirectories(kits, "10.*").OrderDescending(StringComparer.Ordinal).Select(version => Path.Combine(version, "x64", name)).FirstOrDefault(File.Exists);
    }

    [GeneratedRegex(@"^    \w+ (v\d+) = ")] private static partial Regex Declared();
    [GeneratedRegex(@"\bv\d+\b")] private static partial Regex Value();

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Vela: " + message);
    }
}
