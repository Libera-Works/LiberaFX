using System.Buffers.Binary;
using System.Diagnostics;
using System.Globalization;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Cpu;
using LiberaFx.Shaders;

namespace LiberaFx.Tests;

/// <summary>
/// The shader written from a program against the interpreter, on the graphics card in the real Godot (docs/design/foundation-2.md, P7). Both begin each step with the same
/// particles, those that the interpreter made in the step before, so a difference is of one step only.
/// <c>--vela-godot &lt;godot&gt; &lt;file.glsl&gt;</c> compares another version of the interpreter in the same way.
/// <c>--vela-godot &lt;godot&gt; time</c> measures instead: 1,000, 100,000 and 1,000,000 particles, for a computer that does nothing else.
/// </summary>
internal static partial class VelaValueTests
{
    // Of the comparisons between the CPU and the GPU (docs/design/cpu-particle-speed.md); relative above 1.
    private const float Tolerance = 1e-5f;
    private const int Steps = 6;
    private const uint Capacity = 256;
    private static readonly string[] Timed = ["GpuCurlTurbulence", "GpuStandardModules", "GpuFireworks", "GpuFluidVelocity", "GpuPointSetBand"];

    private sealed record Case(string Name, CompiledRegisterKernel? Spawn, string? SpawnShader, CompiledRegisterKernel? Update, string? UpdateShader, uint Capacity, int Stride, byte[] First, int Steps, uint[]? Fields = null, string? SpawnBefore = null, string? UpdateBefore = null)
    {
        public bool Remembers => Spawn?.Remembers == true || Update?.Remembers == true;
    }

    public static void Run(string godot, string? mode)
    {
        // The text of another interpreter, of an earlier version: then it runs every program in the place of the programs' own shaders.
        var other = mode?.EndsWith(".glsl", StringComparison.Ordinal) == true ? File.ReadAllText(mode) : null;
        if (other is not null) mode = null;
        Require(mode is null or "time" or "time-check" or "kinds", "the mode is kinds, time, or time-check for a short run that only shows that the measuring works, or a .glsl file with another interpreter.");
        var project = Directory.CreateTempSubdirectory("libera-vela-godot-").FullName;
        try
        {
            var interpreter = VelaTests.Interpreter();
            var shaders = new Dictionary<string, string>(StringComparer.Ordinal);
            string? Shader(GpuVela? vela)
            {
                if (vela is null || other is null && vela.Missing.Count > 0) return null;
                var text = other ?? VelaShaders.Emit(interpreter, "godot", vela);
                if (!shaders.TryGetValue(text, out var file)) shaders.Add(text, file = $"p{shaders.Count}.glsl");
                return file;
            }
            var vm = VelaShaders.Emit(interpreter, "godot", null);
            File.WriteAllText(Path.Combine(project, "interpreter.glsl"), vm);
            var cases = new List<Case>();
            var samples = VelaPrograms.Samples(true, out var data);
            // The shaders that know the kinds of their fields against those with the whole function: every program that reads fields, and every row of every table with all its outputs.
            if (mode == "kinds")
            {
                static bool Reads(CompiledRegisterKernel? kernel) => kernel is not null && kernel.WorldFieldKinds != GpuFieldKinds.None;
                var made = VelaPrograms.MadeEffects();
                string? Before(CompiledRegisterKernel? kernel) => kernel is null ? null : Shader(new GpuVela(kernel) { FieldKinds = GpuFieldKinds.All });
                foreach (var particle in samples.SelectMany(sample => sample.Particles).Concat(made.SelectMany(effect => effect.Particles)).Where(particle => Reads(particle.Spawn) || Reads(particle.Update)))
                {
                    var stride = GpuParticleLayout.Bytes(particle.Kernels.First().Kernel.ParticleLayout);
                    cases.Add(new(particle.Name, particle.Spawn, Shader(particle.SpawnVela), particle.Update, Shader(particle.UpdateVela), Capacity, stride, new byte[Capacity * stride], Steps, particle.Fields, Before(particle.Spawn), Before(particle.Update)));
                }
                foreach (var (sample, words) in data.Concat(made.Select(effect => (effect.Name, effect.Fields))).Concat(Enumerable.Range(0, 3).Select(turn => ("the hand-made fields " + turn, VelaFields.HandMade(turn)))))
                    for (var row = 0u; row < VelaFields.Fields(words); ++row)
                        foreach (var particle in VelaPrograms.ReadersOf(row, VelaFields.Kinds(words, row)))
                        {
                            var stride = GpuParticleLayout.Bytes(particle.Update!.ParticleLayout);
                            cases.Add(new($"{particle.Name} of {sample}, {VelaFields.Kinds(words, row)}", null, null, particle.Update, Shader(particle.UpdateVela), 512, stride, Inputs(particle.Update, 512), 1, words, null, Before(particle.Update)));
                        }
            }
            else foreach (var particle in samples.SelectMany(sample => sample.Particles).Where(particle => mode is null || Timed.Any(name => particle.Name.StartsWith(name + "-", StringComparison.Ordinal))))
            {
                var (spawn, update) = (Shader(particle.SpawnVela), Shader(particle.UpdateVela));
                if (spawn is null && update is null || mode is not null && update is null) continue;
                var stride = GpuParticleLayout.Bytes(particle.Kernels.First().Kernel.ParticleLayout);
                cases.Add(new(particle.Name, particle.Spawn, spawn, particle.Update, update, Capacity, stride, new byte[Capacity * stride], Steps, particle.Fields));
            }
            // The inputs of the operations are in the particles from the start, so there is no Spawn and one step.
            foreach (var particle in mode is null ? VelaPrograms.Operations() : [])
                Made(particle, "", null);
            // Every program that reads fields or Point Sets, with the data of every sample that has them.
            if (mode is null)
            {
                var (ofFields, ofSets, others) = VelaPrograms.Readers();
                foreach (var particle in others) Made(particle, "", null);
                var all = data.Concat(WorldFieldTests.WithGpuData().Select(effect => (Sample: effect.Name, Fields: VelaFields.Of(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(effect.Graph)))
                    ?? throw new InvalidOperationException(effect.Name + " has no data.")))).ToList();
                all.AddRange([.. all.Where(item => VelaFields.PointSets(item.Fields) > 0).Select(item => (item.Sample + ", with own columns and bones", VelaFields.WithColumns(item.Fields)))]);
                all.AddRange(Enumerable.Range(0, 3).Select(turn => ("the hand-made fields " + turn, VelaFields.HandMade(turn))));
                foreach (var (sample, words) in all)
                    foreach (var particle in (VelaFields.Fields(words) > 0 ? ofFields : []).Concat(VelaFields.PointSets(words) > 0 ? ofSets : [])) Made(particle, " of " + sample, words);
                Console.WriteLine($"Vela on the card: the data of {all.Count} effects, {all.Count(item => VelaFields.Fields(item.Fields) > 0)} with fields and {all.Count(item => VelaFields.PointSets(item.Fields) > 0)} with Point Sets");
            }
            void Made(VelaParticle particle, string of, uint[]? fields)
            {
                var stride = GpuParticleLayout.Bytes(particle.Update!.ParticleLayout);
                cases.Add(particle.Spawned ? new(particle.Name + of, particle.Spawn, Shader(particle.SpawnVela), particle.Update, Shader(particle.UpdateVela), Capacity, stride, new byte[Capacity * stride], Steps, fields)
                    : new(particle.Name + of, null, null, particle.Update, Shader(particle.UpdateVela), 512, stride, Inputs(particle.Update, 512), 1, fields));
            }
            foreach (var (text, file) in shaders) File.WriteAllText(Path.Combine(project, file), text);

            // The names of the buffers and their places, from the text that the engine gets.
            var places = Place().Matches(vm).ToDictionary(match => match.Groups[2].Value + match.Groups[3].Value, match => int.Parse(match.Groups[1].Value, CultureInfo.InvariantCulture));
            var blocks = cases.Select(item => item.Fields).OfType<uint[]>().Distinct().ToList();
            for (var index = 0; index < blocks.Count; ++index) File.WriteAllBytes(Path.Combine(project, $"f{index}.fields"), System.Runtime.InteropServices.MemoryMarshal.AsBytes<uint>(blocks[index]).ToArray());
            var list = cases.Select((item, index) =>
            {
                File.WriteAllBytes(Path.Combine(project, $"c{index}.first"), item.First);
                if (item.Spawn is not null) File.WriteAllBytes(Path.Combine(project, $"c{index}.spawn"), Packet(item.Spawn, mode is null));
                if (item.Update is not null) File.WriteAllBytes(Path.Combine(project, $"c{index}.update"), Packet(item.Update, mode is null));
                return new
                {
                    fields = item.Fields is null ? -1 : blocks.IndexOf(item.Fields), remembers = item.Remembers, name = item.Name, capacity = item.Capacity, stride = item.Stride, steps = item.Steps, registers = Math.Max(item.Spawn?.RegisterWords ?? 1, item.Update?.RegisterWords ?? 1),
                    spawnBefore = item.SpawnBefore ?? "interpreter.glsl", updateBefore = item.UpdateBefore ?? "interpreter.glsl",
                    spawn = item.Spawn is null ? "none" : item.SpawnShader ?? "", update = item.Update is null ? "none" : item.UpdateShader ?? ""
                };
            }).ToArray();
            File.WriteAllText(Path.Combine(project, "cases.json"), JsonSerializer.Serialize(new { places, cases = list, mode = mode is null or "kinds" ? "values" : mode }));
            File.WriteAllText(Path.Combine(project, "project.godot"), "config_version=5\n\n[application]\nconfig/name=\"LiberaVela\"\n");
            File.WriteAllText(Path.Combine(project, "vela.gd"), Script);
            var log = Godot(godot, project, 600);
            Require(log.Contains("VELA_DONE", StringComparison.Ordinal) && !log.Contains("VELA_FAIL", StringComparison.Ordinal) && !log.Contains("SCRIPT ERROR", StringComparison.Ordinal), "Godot ran every program:\n" + Tail(log));
            foreach (Match line in Regex.Matches(log, @"VELA_INFO (.*)")) Console.WriteLine("Vela on the card: " + line.Groups[1].Value.TrimEnd());
            if (mode is null) Compare(project, cases);
            else if (mode == "kinds") SameBits(project, cases);
        }
        finally { Directory.Delete(project, recursive: true); }
    }

    private static void SameBits(string project, IReadOnlyList<Case> cases)
    {
        // Same text, but a driver joins a multiplication with an addition as it likes, and does so differently in a shorter shader. Seen on a Radeon RX 6700 XT (2027-01-01): 258 of 8,232,960
        // values, only with a hand-made fluid, by 1.2e-7. That is let through there and said; the data of an effect must have the same bits.
        const float rounding = 2e-7f;
        var (values, other, rounded, alive, given, faults) = (0L, 0L, 0L, 0L, new Dictionary<GpuFieldKinds, bool>(), new Dictionary<string, (int Count, float Largest)>());
        foreach (var (item, index) in cases.Select((item, index) => (item, index)))
        {
            var data = File.ReadAllBytes(Path.Combine(project, $"c{index}.out"));
            var (state, events) = ((int)item.Capacity * item.Stride, (int)item.Capacity * 2 * EventBytes);
            var kernels = new[] { item.Spawn, item.Update }.OfType<CompiledRegisterKernel>().ToArray();
            Require(data.Length == (state + events) * 2 * kernels.Length * item.Steps, $"{item.Name}: {data.Length} bytes came back.");
            for (var run = 0; run < kernels.Length * item.Steps; ++run)
            {
                ReadOnlySpan<byte> before = data.AsSpan(run * (state + events) * 2, state), now = data.AsSpan(run * (state + events) * 2 + state, state);
                alive += Alive(before, item);
                var types = Words(kernels[run % kernels.Length].Record);
                for (var word = 0; word < state / 4; ++word)
                {
                    uint a = BinaryPrimitives.ReadUInt32LittleEndian(before[(word * 4)..]), b = BinaryPrimitives.ReadUInt32LittleEndian(now[(word * 4)..]);
                    ++values;
                    var name = types[word % (item.Stride / 4)].Name;
                    if (item.Spawn is null && name.StartsWith("out", StringComparison.Ordinal)) given[item.Update!.WorldFieldKinds] = given.GetValueOrDefault(item.Update.WorldFieldKinds) || a != 0;
                    if (a == b) continue;
                    float x = BitConverter.UInt32BitsToSingle(a), y = BitConverter.UInt32BitsToSingle(b), far = Math.Abs(x - y) / Math.Max(1, Math.Abs(x));
                    if (item.Name.Contains("the hand-made fields", StringComparison.Ordinal) && far <= rounding) ++rounded;
                    else ++other;
                    var fault = faults.GetValueOrDefault($"{item.Name}, {name}");
                    faults[$"{item.Name}, {name}"] = (fault.Count + 1, Math.Max(fault.Largest, far));
                }
            }
        }
        var silent = given.Where(item => !item.Value).Select(item => item.Key).ToArray();
        Console.WriteLine($"Vela on the card: {given.Count} sets of kinds; only 0 with {string.Join("; ", silent)}{(silent.Length == 0 ? "none" : "")}");
        var list = string.Join('\n', faults.OrderByDescending(fault => fault.Value.Largest).Take(40).Select(fault => $"{fault.Key}: {fault.Value.Count}, at most {fault.Value.Largest:G3}"));
        if (list.Length > 0) Console.WriteLine("Other bits than with the whole function:\n" + list);
        Require(other == 0, $"{other} of {values} values have other bits than with the whole function.");
        Require(alive > 1000 && given.Values.Any(value => value), $"The programs ran with particles that live: {alive}.");
        Console.WriteLine($"PASS shaders that know the kinds of their fields: {cases.Count} GPU Particles, {values - rounded} of {values} values have the bits of the whole function, {rounded} of hand-made fields are one rounding off");
    }

    private static void Compare(string project, IReadOnlyList<Case> cases)
    {
        var (values, same, worst, worstPlace, faults, alive, cancelled, happened) = (0L, 0L, 0f, "", new List<string>(), 0, new List<string>(), 0L);
        // What each made-up program that reads something gave, over all data: a read that never gives anything would hide a fault.
        var given = new SortedDictionary<string, bool>(StringComparer.Ordinal);
        for (var index = 0; index < cases.Count; ++index)
        {
            var item = cases[index];
            var data = File.ReadAllBytes(Path.Combine(project, $"c{index}.out"));
            // The particles, then the events of the step: a copy of a particle for each slot, and one for its death.
            var state = (int)item.Capacity * item.Stride;
            var events = (int)item.Capacity * 2 * EventBytes;
            var kernels = new[] { (Kernel: item.Spawn, Shader: item.SpawnShader), (Kernel: item.Update, Shader: item.UpdateShader) }.Where(kernel => kernel.Kernel is not null).ToArray();
            Require(data.Length == (state + events) * 2 * kernels.Length * item.Steps, $"{item.Name}: {data.Length} bytes came back.");
            var at = 0;
            for (var step = 0; step < item.Steps; ++step)
                foreach (var (kernel, shader) in kernels)
                {
                    ReadOnlySpan<byte> vm = data.AsSpan(at, state), own = data.AsSpan(at + state, state);
                    ReadOnlySpan<byte> told = data.AsSpan(at + state * 2, events), ownTold = data.AsSpan(at + state * 2 + events, events);
                    at += (state + events) * 2;
                    alive += Alive(vm, item);
                    if (shader is null) continue;
                    for (var word = 0; word < events / 4; ++word)
                    {
                        uint a = BinaryPrimitives.ReadUInt32LittleEndian(told[(word * 4)..]), b = BinaryPrimitives.ReadUInt32LittleEndian(ownTold[(word * 4)..]);
                        if (a != 0) ++happened;
                        if (a == b) continue;
                        float x = BitConverter.UInt32BitsToSingle(a), y = BitConverter.UInt32BitsToSingle(b);
                        if (!(Math.Abs(x - y) <= Tolerance * Math.Max(1, Math.Abs(x)))) faults.Add($"{item.Name}, {kernel!.Stage}, step {step}, event {word / (EventBytes / 4)}, word {word % (EventBytes / 4)}: {x:R}, not {y:R}");
                    }
                    var types = Words(kernel!.Record);
                    for (var word = 0; word < state / 4; ++word)
                    {
                        uint a = BinaryPrimitives.ReadUInt32LittleEndian(vm[(word * 4)..]), b = BinaryPrimitives.ReadUInt32LittleEndian(own[(word * 4)..]);
                        ++values;
                        if (Reader().IsMatch(item.Name) && types[word % (item.Stride / 4)].Name is var name && name.StartsWith("out", StringComparison.Ordinal))
                        {
                            var read = $"{Regex.Replace(item.Name, " of .*", "")}, {name}";
                            given[read] = given.GetValueOrDefault(read) || a != 0;
                        }
                        if (a == b) { ++same; continue; }
                        var place = $"{item.Name}, {kernel.Stage}, step {step}, particle {word / (item.Stride / 4)}, {types[word % (item.Stride / 4)].Name}";
                        if (types[word % (item.Stride / 4)].Type is GpuType.Int or GpuType.UInt or GpuType.Bool) { faults.Add($"{place}: {a}, not {b}"); continue; }
                        float x = BitConverter.UInt32BitsToSingle(a), y = BitConverter.UInt32BitsToSingle(b), far = Math.Abs(x - y) / Math.Max(1, Math.Abs(x));
                        if (!(far <= Tolerance) && Math.Abs(x - y) <= Cancelled(item, word / (item.Stride / 4), word % (item.Stride / 4), vm)) { cancelled.Add($"{place}: {x:R}, not {y:R}"); continue; }
                        if (!(far <= worst)) (worst, worstPlace) = (far, place);
                        if (!(far <= Tolerance)) faults.Add($"{place}: {x:R}, not {y:R}");
                    }
                }
        }
        Require(faults.Count == 0, $"{faults.Count} of {values} values differ from the interpreter's:\n" + string.Join('\n', faults.Take(40)) +
            "\nby place:\n" + string.Join('\n', faults.GroupBy(fault => Regex.Replace(fault, @", step.*particle \d+|: .*", "")).Select(group => $"{group.Count()} {group.Key}").Take(40)));
        Require(cancelled.Count <= 10, "Too many values are only as near as the rounding of large inputs:\n" + string.Join('\n', cancelled.Take(40)));
        foreach (var value in cancelled) Console.WriteLine("Vela on the card: only as near as the rounding of its inputs: " + value);
        Require(happened > 1000, $"Events were recorded: {happened} words.");
        var silent = given.Where(item => !item.Value).Select(item => item.Key).ToArray();
        Console.WriteLine($"Vela on the card: {given.Count - silent.Length} of {given.Count} made-up reads gave something; only 0: {string.Join("; ", silent)}");
        // A place on a curve has no UV0, the second set no UV1; and "none" asks for an ID that no particle has.
        var unexpected = silent.Where(read => !Silent().IsMatch(read)).ToArray();
        Require(given.Count > 200 && unexpected.Length == 0, "These reads never gave anything: " + string.Join("; ", unexpected));
        Require(alive > 10000, $"The programs ran with particles that live: {alive}.");
        Console.WriteLine($"PASS values of Vela against the interpreter: {cases.Count} GPU Particles, {values} values, {same} with the same bits, and {happened} words of events; the largest difference {worst:G3} ({(worst > 0 ? worstPlace : "none")}), allowed {Tolerance:G3}");
    }

    private const int EventBytes = 64; // LiberaParticle_FULL_LAYOUT: four rows

    // With the bit that an Event Points set sets when it reads this system: header word 14. Not for the times: a million particles have no place for their events.
    private static byte[] Packet(CompiledRegisterKernel kernel, bool events)
    {
        var bytes = kernel.SerializeLittleEndian();
        if (events) bytes[14 * 4] |= 1;
        return bytes;
    }

    // The made-up inputs of the operations go up to 1000. Where two such numbers nearly cancel, the driver's choice which multiplication it joins with
    // the addition shows in the result: Lerp(380.006, -975.453, 0.2808846) is -0.7215177 or -0.7215299 in single precision. 0 for a sample.
    private static float Cancelled(Case item, int particle, int place, ReadOnlySpan<byte> now)
    {
        if (item.Name.StartsWith("SparkPortal-", StringComparison.Ordinal)) return OutwardFromTheRing(item, particle, place, now);
        if (item.SpawnShader is not null || item.Spawn is not null) return 0;
        var largest = 0f;
        foreach (var (word, type) in item.Update!.Record.Named.Values)
            for (var lane = 0; type is not (GpuType.Int or GpuType.UInt or GpuType.Bool) && lane < ParticleAbi.FloatComponentCount(type); ++lane)
                largest = Math.Max(largest, Math.Abs(BitConverter.ToSingle(item.First, particle * item.Stride + (word + lane) * 4)));
        return largest * 1e-7f;
    }

    /// <summary>
    /// SparkPortal holds a new spark on its ring ("held on its line"), and its Velocity there is a speed times Normalize(place on the ring - middle of the ring). Both places come from the emitter's matrix, so each
    /// has the rounding of a sum as large as itself: 0.9 * 1.75 + 1 is 2.5749998 when the product is rounded first and 2.575 when a driver joins the two. The made-up waves of the test make the ring as small as
    /// 0.7 mm, and then one such rounding (2.4e-7) turns the direction by 3e-4. So: one rounding of each place, over their distance, times the speed. Only for a Velocity that points along that line.
    /// </summary>
    private static float OutwardFromTheRing(Case item, int particle, int word, ReadOnlySpan<byte> now)
    {
        const int velocity = 8; // Row 2 of the particle (Editor/Assets/Gpu/Layout.json), which this sample stores.
        if (word is < velocity or >= velocity + 3 || item.Update?.Record.Named.TryGetValue("Line", out var line) != true) return 0;
        var at = particle * item.Stride;
        var row = MemoryMarshal.Cast<byte, float>(now.Slice(at, item.Stride));
        // (0, 1.75, 0) of the sample with the emitter's matrix of the test (constants, below).
        var middle = new Vector3(0.325f, 2.575f, -0.25f);
        var (outward, speed) = ((new Vector3(row[0], row[1], row[2]) - middle) / row[line.Word], new Vector3(row[velocity], row[velocity + 1], row[velocity + 2]));
        var (distance, length) = (outward.Length(), speed.Length());
        if (!(distance > 0 && length > 0) || !(Math.Abs(Vector3.Dot(outward, speed)) > 0.999f * distance * length)) return 0;
        var rounding = new Vector3(MathF.BitIncrement(middle.X) - middle.X, MathF.BitIncrement(middle.Y) - middle.Y, MathF.BitIncrement(-middle.Z) + middle.Z).Length();
        return length * 2 * rounding / distance;
    }

    [GeneratedRegex("none$|^set0-place[2-4].*outread3$|^set1-place0, outread4$")]
    private static partial Regex Silent();

    [GeneratedRegex("^(field|set|scene|by)")]
    private static partial Regex Reader();

    private static int Alive(ReadOnlySpan<byte> particles, Case item)
    {
        // A dead one is stored with a Lifetime of 0.
        var alive = 0;
        for (var index = 0; index < item.Capacity; ++index) if (BinaryPrimitives.ReadSingleLittleEndian(particles[(index * item.Stride + LifetimeWord * 4)..]) > 0) ++alive;
        return alive;
    }

    // Core/Shared/Shaders/GpuShared/GpuLayout.generated.lsl, LiberaParticleFromRows: these two rows are always there.
    private const int LifetimeWord = 4, SeedWord = 5;

    /// <summary>What each word of a particle holds.</summary>
    private static (string Name, GpuType Type)[] Words(GpuParticleRecord record)
    {
        var words = new (string Name, GpuType Type)[GpuParticleLayout.Bytes(record.Layout) / 4];
        Array.Fill(words, ("a fixed attribute", GpuType.Float));
        words[SeedWord] = ("Seed", GpuType.UInt);
        foreach (var (name, (word, type)) in record.Named)
            for (var lane = 0; lane < ParticleAbi.FloatComponentCount(type); ++lane) words[word + lane] = (name, type);
        return words;
    }

    /// <summary>Living particles whose named attributes have values of every kind: around 0, small, large and whole.</summary>
    private static byte[] Inputs(CompiledRegisterKernel kernel, int count)
    {
        var random = new Random(7);
        var stride = GpuParticleLayout.Bytes(kernel.ParticleLayout);
        var bytes = new byte[count * stride];
        void Bits(int particle, int word, uint value) => BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(particle * stride + word * 4, 4), value);
        void Float(int particle, int word, double value) => Bits(particle, word, BitConverter.SingleToUInt32Bits((float)value));
        double Any() => random.Next(8) switch { 0 => 0, 1 => random.Next(-4, 5), 2 => random.NextDouble() * 1e-3, 3 => (random.NextDouble() - 0.5) * 2000, 4 or 5 => random.NextDouble(), _ => (random.NextDouble() - 0.5) * 8 };
        var named = kernel.Record.Named.Values.Min(place => place.Word);
        for (var particle = 0; particle < count; ++particle)
        {
            for (var word = 0; word < named; ++word) Float(particle, word, 0.25 + random.NextDouble());
            foreach (var (name, (word, type)) in kernel.Record.Named)
                for (var lane = 0; lane < ParticleAbi.FloatComponentCount(type); ++lane)
                    if (type == GpuType.Bool) Bits(particle, word, (uint)random.Next(2));
                    else if (type is GpuType.Int or GpuType.UInt) Bits(particle, word, random.Next(6) switch { 0 => 0, 1 => 0x8000_0000, 2 => uint.MaxValue, 3 => (uint)random.Next(), _ => (uint)random.Next(12) });
                    else Float(particle, word + lane, Any());
            Float(particle, LifetimeWord, 100);
            Bits(particle, SeedWord, (uint)random.Next(1 << 24));
        }
        return bytes;
    }

    private static string Godot(string godot, string project, int seconds)
    {
        // Godot prints on two pipes; one keeps the order.
        var start = OperatingSystem.IsWindows() ? new ProcessStartInfo("cmd.exe", $"/s /c \"\"{godot}\" --path \"{project}\" --rendering-driver vulkan --script res://vela.gd 2>&1\"") : new ProcessStartInfo("/bin/sh");
        if (!OperatingSystem.IsWindows())
            foreach (var argument in new[] { "-c", "\"$0\" --path \"$1\" --rendering-driver vulkan --script res://vela.gd 2>&1", godot, project }) start.ArgumentList.Add(argument);
        start.RedirectStandardOutput = true;
        using var process = Process.Start(start)!;
        var log = process.StandardOutput.ReadToEndAsync();
        if (!process.WaitForExit(TimeSpan.FromSeconds(seconds))) { process.Kill(entireProcessTree: true); throw new TimeoutException("Godot did not finish:\n" + Tail(log.Result)); }
        return log.Result;
    }

    // From the first fault on; without one the end.
    private static string Tail(string log)
    {
        var at = Regex.Match(log, "VELA_FAIL|ERROR") is { Success: true } first ? first.Index : Math.Max(0, log.Length - 4000);
        return log[at..Math.Min(log.Length, at + 4000)];
    }

    [GeneratedRegex(@"layout\(set=0,binding=(\d+)[^)]*\) (?:\w+ )*?(?:buffer (\w+)Block|uniform sampler2D (\w+))")] private static partial Regex Place();

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Vela on the card: " + message);
    }

    private const string Script = """
extends SceneTree

var frames := 0
var rd: RenderingDevice
var places: Dictionary
var pipelines := {}
var compiled := [0, 0.0, 0.0]
var broken := false
var field_words := 0

func _process(_delta: float) -> bool:
    frames += 1
    if frames == 2:
        run()
    return frames > 3

# The first fault ends the run: nothing more goes to the card.
func fail(text: String) -> void:
    if not broken:
        print("VELA_FAIL ", text)
    broken = true
    quit(1)

# [shader, pipeline], made once for each text.
func program(file: String) -> Array:
    if broken:
        return []
    if pipelines.has(file):
        return pipelines[file]
    var source := RDShaderSource.new()
    source.source_compute = FileAccess.get_file_as_string("res://" + file)
    var began := Time.get_ticks_usec()
    var spirv := rd.shader_compile_spirv_from_source(source)
    if spirv.compile_error_compute != "":
        fail(file + "\n" + spirv.compile_error_compute.left(1500))
        pipelines[file] = []
        return []
    var middle := Time.get_ticks_usec()
    var shader := rd.shader_create_from_spirv(spirv)
    var pipeline := rd.compute_pipeline_create(shader)
    var end := Time.get_ticks_usec()
    if file == "interpreter.glsl":
        print("VELA_INFO the interpreter compiles in %.0f ms and %.0f ms in the driver" % [(middle - began) / 1000.0, (end - middle) / 1000.0])
    else:
        compiled = [compiled[0] + 1, compiled[1] + (middle - began) / 1000.0, compiled[2] + (end - middle) / 1000.0]
    pipelines[file] = [shader, pipeline]
    return pipelines[file]

func floats(values: Array) -> PackedByteArray:
    return PackedFloat32Array(values).to_byte_array()

func zeros(bytes: int) -> PackedByteArray:
    var made := PackedByteArray()
    made.resize(bytes)
    return made

# The 35 rows of a step: Scene Depth, Owner Discontinuity, Emitter Delta, and births that are spread along a way.
func mappings(births: int) -> PackedByteArray:
    var rows := []
    # Scene Depth: the way into the view of each of the 4 slots, and its projection: a picture of 16 x 16.
    for i in 4:
        rows += [0.8, 0.0, 0.6, 0.1,  0.0, 1.0, 0.0, -0.2,  -0.6, 0.0, 0.8, 5.0,  1.2, 1.2, 10.0, 1.0 / 16.0]
    rows += [1.0, 2.0, 3.5, 0.25,  0.5, -1.0, 2.0, 1.75]
    rows += [0.8, -0.6, 0.0, 0.1,  0.6, 0.8, 0.0, 0.2,  0.0, 0.0, 1.0, 0.3,  0.0, 0.0, 0.0, 1.0]
    rows += [1.0, 0.0, 0.0, 0.02,  0.0, 1.0, 0.0, -0.01,  0.0, 0.0, 1.0, 0.03,  0.0, 0.0, 0.0, 1.0,  0.02, -0.01, 0.03, 0.0]
    rows += [float(births) * 0.5, 0.25, 1.0 / maxf(births, 1.0), 0.3]
    rows += [1.0, 0.0, 0.0, 0.0,  0.0, 1.0, 0.0, 0.5,  0.0, 0.0, 1.0, 0.0]
    rows += [1.0, 0.0, 0.0, 0.2,  0.0, 1.0, 0.0, 0.7,  0.0, 0.0, 1.0, 0.1,  0.0, 1.0, 0.0, 0.0]
    return floats(rows)

func constants(capacity: int, start: int, births: int, step: int, born: int) -> PackedByteArray:
    var bytes := zeros(128)
    bytes.encode_u32(0, capacity)
    bytes.encode_u32(4, start)
    bytes.encode_u32(8, births)
    bytes.encode_float(12, 1.0 / 60.0)
    bytes.encode_float(16, 0.5 + step / 60.0)
    bytes.encode_u32(20, 1234)
    bytes.encode_u32(24, born)
    bytes.encode_u32(28, field_words)
    bytes.encode_u32(40, 4)
    var rows := [0.5, 1.0, -0.25, 0.0,  0.9, -0.1, 0.0, 0.5,  0.1, 0.9, 0.0, 1.0,  0.0, 0.0, 1.0, -0.25,  0.0, 0.0, 0.0, 1.0]
    for i in 20:
        bytes.encode_float(48 + i * 4, rows[i])
    return bytes

func set_of(shader: RID, buffers: Dictionary) -> RID:
    var uniforms: Array[RDUniform] = []
    for name: String in places:
        var uniform := RDUniform.new()
        uniform.binding = int(places[name])
        if name.begins_with("_FlowMap"):
            uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
            uniform.add_id(buffers["sampler"])
            uniform.add_id(buffers["texture"])
        else:
            uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
            uniform.add_id(buffers[name])
        uniforms.append(uniform)
    return rd.uniform_set_create(uniforms, shader, 0)

func shared(records: int) -> Dictionary:
    var format := RDTextureFormat.new()
    format.width = 16
    format.height = 16
    format.format = RenderingDevice.DATA_FORMAT_R32G32B32A32_SFLOAT
    format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
    # A slope with a step and some waves; depth times 10 is in effect units.
    var depth := []
    for i in 256:
        depth += [0.35 + 0.01 * (i % 16) + 0.02 * sin(i * 0.7) + (0.3 if i / 16 > 9 else 0.0), 0.0, 0.0, 0.0]
    return {"sampler": rd.sampler_create(RDSamplerState.new()), "texture": rd.texture_create(format, RDTextureView.new(), [floats(depth)]),
        "WorldFieldData": rd.storage_buffer_create(256, zeros(256)), "Events": rd.storage_buffer_create(records, zeros(records)),
        "Instances": rd.storage_buffer_create(256, zeros(256)), "SpawnState": rd.storage_buffer_create(64, zeros(64)),
        "FieldMappings": rd.storage_buffer_create(35 * 16, zeros(35 * 16))}

func dispatch(file: String, buffers: Dictionary, push: PackedByteArray, threads: int, times := 1) -> void:
    var made := program(file)
    if made.is_empty():
        return
    var uniforms := set_of(made[0], buffers)
    if not uniforms.is_valid():
        fail(file + " does not take the buffers")
        return
    rd.capture_timestamp("begin")
    var list := rd.compute_list_begin()
    rd.compute_list_bind_compute_pipeline(list, made[1])
    rd.compute_list_bind_uniform_set(list, uniforms, 0)
    rd.compute_list_set_push_constant(list, push, push.size())
    for i in times:
        rd.compute_list_dispatch(list, ceili(threads / 64.0), 1, 1)
        rd.compute_list_add_barrier(list)
    rd.compute_list_end()
    rd.capture_timestamp("end")
    rd.submit()
    rd.sync()
    rd.free_rid(uniforms)

func values(cases: Array) -> void:
    var buffers := shared(1 << 20)
    for index in cases.size():
        var item: Dictionary = cases[index]
        var capacity := int(item.capacity)
        var state := FileAccess.get_file_as_bytes("res://c%d.first" % index)
        var out := FileAccess.open("res://c%d.out" % index, FileAccess.WRITE)
        buffers["Registers"] = rd.storage_buffer_create(capacity * int(item.registers) * 4)
        buffers["Particles"] = rd.storage_buffer_create(state.size())
        var births := 40
        var empty: RID = buffers["WorldFieldData"]
        if item.fields >= 0:
            var block := FileAccess.get_file_as_bytes("res://f%d.fields" % int(item.fields))
            field_words = block.size() / 4
            buffers["WorldFieldData"] = rd.storage_buffer_create(block.size(), block)
        for step in int(item.steps):
            rd.buffer_update(buffers["FieldMappings"], 0, 35 * 16, mappings(births))
            var push := constants(capacity, (step * births) % capacity, births, step, step * births)
            for stage: String in ["spawn", "update"]:
                if item[stage] == "none":
                    continue
                var packet := FileAccess.get_file_as_bytes("res://c%d.%s" % [index, stage])
                buffers["Instructions"] = rd.storage_buffer_create(packet.size(), packet)
                var results := []
                var told := []
                for file: String in [item[stage + "Before"], item[stage]]:
                    if file == "":
                        results.append(state)
                        continue
                    rd.buffer_update(buffers["Particles"], 0, state.size(), state)
                    rd.buffer_clear(buffers["Events"], 0, 1 << 20)
                    if item.remembers:
                        var before := push.duplicate()
                        before.encode_u32(36, 1)
                        dispatch(file, buffers, before, capacity)
                    dispatch(file, buffers, push, capacity)
                    results.append(rd.buffer_get_data(buffers["Particles"]))
                    told.append(rd.buffer_get_data(buffers["Events"], 0, capacity * 2 * 64))
                if results.size() < 2 or told.size() < 2:
                    told.append(told[0])
                out.store_buffer(results[0])
                out.store_buffer(results[1])
                out.store_buffer(told[0])
                out.store_buffer(told[1])
                state = results[0]
                rd.free_rid(buffers["Instructions"])
        out.close()
        if item.fields >= 0:
            rd.free_rid(buffers["WorldFieldData"])
            buffers["WorldFieldData"] = empty
            field_words = 0
        rd.free_rid(buffers["Registers"])
        rd.free_rid(buffers["Particles"])
    print("VELA_INFO %d shaders of programs compile in %.1f ms each and %.1f ms in the driver" % [compiled[0], compiled[1] / maxf(compiled[0], 1), compiled[2] / maxf(compiled[0], 1)])

# The time of one Update on the card. The particles live on: their Lifetime is far away. The two take turns, and the middle one of the rounds counts.
func times(cases: Array, counts: Array, rounds: int) -> void:
    var buffers := shared(1 << 20)
    rd.buffer_update(buffers["FieldMappings"], 0, 35 * 16, mappings(0))
    var empty: RID = buffers["WorldFieldData"]
    var began := Time.get_ticks_msec()
    for index in cases.size():
        var item: Dictionary = cases[index]
        buffers["WorldFieldData"] = empty
        field_words = 0
        if item.fields >= 0:
            var block := FileAccess.get_file_as_bytes("res://f%d.fields" % int(item.fields))
            field_words = block.size() / 4
            buffers["WorldFieldData"] = rd.storage_buffer_create(block.size(), block)
        for count: int in counts:
            if Time.get_ticks_msec() - began > 420000:
                print("VELA_INFO %s, %d particles: left out, 7 minutes are over" % [item.name, count])
                continue
            var packets := {}
            for stage: String in ["spawn", "update"]:
                var packet := FileAccess.get_file_as_bytes("res://c%d.%s" % [index, stage])
                packets[stage] = rd.storage_buffer_create(packet.size(), packet)
            var bytes: int = count * int(item.stride)
            buffers["Registers"] = rd.storage_buffer_create(count * int(item.registers) * 4)
            buffers["Particles"] = rd.storage_buffer_create(bytes)
            rd.buffer_clear(buffers["Particles"], 0, bytes)
            buffers["Instructions"] = packets["spawn"]
            dispatch("interpreter.glsl", buffers, constants(count, 0, count, 0, 0), count)
            buffers["Instructions"] = packets["update"]
            var push := constants(count, 0, 0, 1, count)
            push.encode_float(12, 1e-6)
            var took := {"interpreter.glsl": [], item.update: []}
            # Enough work for the card to leave its low clock: 20 million particles, or 1000 dispatches.
            var repeat := clampi(20000000 / count, 1, 1000)
            for i in rounds:
                for file: String in took:
                    dispatch(file, buffers, push, count, repeat)
                    var last := rd.get_captured_timestamps_count() - 1
                    took[file].append((rd.get_captured_timestamp_gpu_time(last) - rd.get_captured_timestamp_gpu_time(last - 1)) / 1000000.0 / repeat)
            # Every particle must live, or the time is not that of so many.
            var living := 0
            for sample in 1000:
                var at: int = sample * count / 1000
                var particle := rd.buffer_get_data(buffers["Particles"], at * int(item.stride), int(item.stride))
                if particle.count(0) < particle.size():
                    living += 1
            var middle := []
            for file: String in took:
                # The first rounds wake the card up.
                took[file] = took[file].slice(rounds / 5)
                took[file].sort()
                middle.append(took[file][took[file].size() / 2])
            print("VELA_INFO %s, %d particles: interpreter %.4f ms, shader %.4f ms, %.2f times, %.1f %% of the particles live" % [item.name, count, middle[0], middle[1], middle[0] / maxf(middle[1], 0.000001), living / 10.0])
            for rid: RID in [buffers["Registers"], buffers["Particles"], packets["spawn"], packets["update"]]:
                rd.free_rid(rid)
        if item.fields >= 0:
            rd.free_rid(buffers["WorldFieldData"])
    print("VELA_INFO all of it took %.0f s" % ((Time.get_ticks_msec() - began) / 1000.0))

func run() -> void:
    rd = RenderingServer.create_local_rendering_device()
    if rd == null:
        fail("no rendering device")
        return
    var plan: Dictionary = JSON.parse_string(FileAccess.get_file_as_string("res://cases.json"))
    places = plan.places
    print("VELA_INFO ", rd.get_device_name())
    if plan.mode == "values":
        values(plan.cases)
    elif plan.mode == "time":
        times(plan.cases, [1000, 100000, 1000000], 40)
    else:
        times(plan.cases, [1000, 100000, 1000000], 5)
    print("VELA_DONE")
""";
}
